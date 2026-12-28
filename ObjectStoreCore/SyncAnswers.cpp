// ObjectStoreCore/SyncAnswers.cpp
#include "pch.h"
#include "ObjectStoreCore/SyncAnswers.h"

#include "Encoding/Credentials.h"
#include "Encoding/Manifest.h"
#include "ObjectStoreCore/ChainShape.h"
#include "ObjectStoreCore/Choice.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>

namespace Neuron::ObjectStoreCore
{
namespace
{

/// How much an answer holds so far.
class Fill
{
public:
  [[nodiscard]] bool IsFull() const noexcept
  {
    return m_bytes >= Sync::ANSWER_FILL_BYTES;
  }
  [[nodiscard]] std::size_t Room() const noexcept
  {
    return Sync::ANSWER_FILL_BYTES - std::min(m_bytes, Sync::ANSWER_FILL_BYTES);
  }
  void Add(std::size_t _bytes) noexcept
  {
    m_bytes += _bytes;
  }

private:
  std::size_t m_bytes = 0;
};

[[nodiscard]] Sync::RecordKind KindOf(Encoding::CredentialKind _kind) noexcept
{
  switch (_kind)
  {
  case Encoding::CredentialKind::Token:
    return Sync::RecordKind::Token;
  case Encoding::CredentialKind::HostingDecision:
    return Sync::RecordKind::HostingDecision;
  case Encoding::CredentialKind::Approval:
    return Sync::RecordKind::Approval;
  case Encoding::CredentialKind::Withdrawal:
    return Sync::RecordKind::Withdrawal;
  case Encoding::CredentialKind::AgentDelegation:
    return Sync::RecordKind::AgentDelegation;
  case Encoding::CredentialKind::TaskRegions:
    return Sync::RecordKind::TaskRegions;
  case Encoding::CredentialKind::WorkingKeyCertificate:
    break;
  }
  return Sync::RecordKind::WorkingKeyCertificate;
}

[[nodiscard]] std::vector<std::uint8_t> CopyOrEmpty(const std::vector<std::uint8_t>* _bytes) noexcept
{
  return _bytes == nullptr ? std::vector<std::uint8_t>{} : *_bytes;
}

[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const Sync::ListRecords& _request) noexcept
{
  const bool isOfKeyEvents = _request.list == Sync::RecordList::KeyEvents;
  const std::size_t count = isOfKeyEvents ? _index.KeyEvents().size() : _index.CredentialsHeld().size();
  const auto nameAt = [&_index, isOfKeyEvents](std::size_t _place) -> const Crypto::Hash256&
  { return isOfKeyEvents ? _index.KeyEvents()[_place].name : _index.CredentialsHeld()[_place].name; };

  // The asker goes on where it was only if this list still has, before that place, the record it saw there.
  std::size_t start = 0;
  if (_request.start != 0 && _request.start <= count && _request.before)
  {
    const auto asked = static_cast<std::size_t>(_request.start);
    start = nameAt(asked - 1) == *_request.before ? asked : 0;
  }
  Sync::RecordsListed listed{.start = start, .names = {}, .isLast = false};
  std::size_t next = start;
  for (; next != count && listed.names.size() != Sync::LISTED_NAMES_MAX; ++next)
  {
    listed.names.push_back(nameAt(next));
  }
  listed.isLast = next == count;
  return listed;
}

[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const RecordPlaces& _places, const Sync::FetchRecords& _request) noexcept
{
  Sync::RecordsFetched fetched;
  Fill fill;
  for (const Crypto::Hash256& name : _request.names)
  {
    if (fill.IsFull() || fetched.records.size() == Sync::FETCHED_RECORDS_MAX)
    {
      break;
    }
    Sync::FetchedRecord record;
    if (_request.list == Sync::RecordList::KeyEvents)
    {
      const std::size_t* place = _places.FindKeyEvent(name);
      if (place == nullptr)
      {
        continue;
      }
      const HeldKeyEvent& event = _index.KeyEvents()[*place];
      record = {.kind = Sync::RecordKind::KeyEvent, .record = event.bytes, .signatures = CopyOrEmpty(_index.FindSignatures(event.subject))};
    }
    else
    {
      const std::size_t* place = _places.FindCredential(name);
      if (place == nullptr)
      {
        continue;
      }
      const HeldCredential& credential = _index.CredentialsHeld()[*place];
      record = {.kind = KindOf(credential.kind), .record = credential.bytes, .signatures = CopyOrEmpty(_index.FindSignatures(name))};
    }
    if (record.record.empty() || record.record.size() > Sync::RECORD_BYTES_MAX)
    {
      continue; // nothing a message has room for: it stays here
    }
    fill.Add(record.record.size() + record.signatures.size());
    fetched.records.push_back(std::move(record));
  }
  return fetched;
}

/// Whether the asker is given the item behind a link: a change that may be sent to it, or a key event. The rest is
/// brought by other lists or by nothing.
[[nodiscard]] bool IsGiven(const StoreIndex& _index, const Encoding::ChainEntry& _entry, const SharedObjects& _shared) noexcept
{
  if (_entry.kind == Encoding::LinkKind::Change)
  {
    const HeldChange* change = _index.FindChange(_entry.item);
    return change != nullptr && _shared.MayBeSent(_entry.item, *change);
  }
  return _entry.kind == Encoding::LinkKind::KeyEvent && _index.HoldsRecord(_entry.item);
}

/// What of one way through a chain the asker lacks, as far as a stretch goes and ends at a link whose signature is
/// here. Nothing if the asker has it all, or if no signature is in reach.
[[nodiscard]] std::optional<Sync::Stretch> StretchAlong(const StoreIndex& _index, const Crypto::Hash256& _device, ChainPath _path,
                                                        const Sync::ChainStatement* _stated, const SharedObjects& _shared) noexcept
{
  std::uint64_t agreed = 0;
  if (_stated != nullptr)
  {
    const std::vector<Sync::RecordDigest> digests = ItemDigests(_index, _path, _shared);
    agreed = std::max(AgreedNumber(_device, _path, digests, _stated->line), AgreedNumber(_device, _path, digests, _stated->tips));
    // What the asker has been through in this round is not offered again, whatever of it the two hold differently.
    const std::uint64_t from = _stated->from.number;
    if (from > agreed && from <= _path.size() && LinkAt(_device, _path, static_cast<std::size_t>(from - 1)) == _stated->from)
    {
      agreed = from;
    }
  }
  const auto first = static_cast<std::size_t>(agreed);
  std::size_t end = std::min(_path.size(), first + Sync::STRETCH_ITEMS_MAX);
  const std::vector<std::uint8_t>* signatures = nullptr;
  for (; end > first; --end)
  {
    signatures = _index.FindSignatures(LinkAt(_device, _path, end - 1).hash);
    if (signatures != nullptr && !signatures->empty())
    {
      break;
    }
  }
  if (end == first || signatures == nullptr)
  {
    return std::nullopt;
  }
  Sync::Stretch stretch{.device = _device,
                        .start = first == 0 ? Encoding::ItemLink{} : LinkAt(_device, _path, first - 1),
                        .items = {},
                        .signatures = *signatures};
  for (std::size_t place = first; place != end; ++place)
  {
    stretch.items.push_back({.name = _path[place].item, .kind = _path[place].kind, .isGiven = IsGiven(_index, _path[place], _shared)});
  }
  return stretch;
}

[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const Sync::CompareChains& _request, const SharedObjects& _shared) noexcept
{
  Sync::ChainsCompared compared{.stretches = {}, .isLast = true};
  Fill fill;
  const auto add = [&compared, &fill](std::optional<Sync::Stretch> _stretch)
  {
    if (!_stretch)
    {
      return;
    }
    if (fill.IsFull() || compared.stretches.size() == Sync::STRETCHES_MAX)
    {
      compared.isLast = false;
      return;
    }
    fill.Add(_stretch->signatures.size() + _stretch->items.size() * (Crypto::HASH256_BYTES + 1));
    compared.stretches.push_back(std::move(*_stretch));
  };
  for (const auto& [device, chain] : _index.Chains())
  {
    const auto stated = std::ranges::lower_bound(_request.chains, device, {}, &Sync::ChainStatement::device);
    const Sync::ChainStatement* statement = stated != _request.chains.end() && stated->device == device ? &*stated : nullptr;
    add(StretchAlong(_index, device, chain.line, statement, _shared));
    for (const std::vector<Encoding::ChainEntry>& branch : SideBranches(device, chain, Sync::STATED_TIPS_MAX))
    {
      add(StretchAlong(_index, device, branch, statement, _shared));
    }
  }
  return compared;
}

/// The objects an answer carries something of, for the identity broker's egress check.
struct Carried
{
  const SharedObjects& shared;
  std::set<Crypto::Hash256> objects;   // changes or items
  std::set<Crypto::Hash256> described; // the creation and nothing else
  /// The period after which old versions go here, by which this device says that a version stood long (ADR-130).
  std::uint64_t periodDays = 0;
  /// Which device this store is of, where it knows.
  std::optional<Crypto::Hash256> self;
};

/// Which versions stood long here, worked out once for each object that an answer speaks of (ADR-130).
class StoodLongHere
{
public:
  StoodLongHere(const StoreIndex& _index, std::uint64_t _periodDays) noexcept
    : m_index(_index),
      m_periodDays(_periodDays)
  {
  }

  [[nodiscard]] bool Has(const Crypto::Hash256& _object, const Crypto::Hash256& _version)
  {
    auto found = m_byObject.find(_object);
    if (found == m_byObject.end())
    {
      const HeldObject* object = m_index.FindObject(_object);
      found =
        m_byObject.emplace(_object, object == nullptr ? std::set<Crypto::Hash256>{} : m_index.StoodLongHere(*object, m_periodDays)).first;
    }
    return found->second.contains(_version);
  }

private:
  const StoreIndex& m_index;
  std::uint64_t m_periodDays;
  std::map<Crypto::Hash256, std::set<Crypto::Hash256>> m_byObject;
};

[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const Sync::FetchChanges& _request, Carried& _carried) noexcept
{
  Sync::ChangesFetched fetched;
  std::set<Crypto::Hash256> stoodLong;
  StoodLongHere stoodHere(_index, _carried.periodDays);
  Fill fill;
  for (const Crypto::Hash256& name : _request.names)
  {
    const HeldChange* change = _index.FindChange(name);
    if (change == nullptr || !_carried.shared.MayBeSent(name, *change))
    {
      continue;
    }
    if (fill.IsFull() || fetched.changes.size() == Sync::FETCHED_CHANGES_MAX)
    {
      break;
    }
    fill.Add(change->bytes.size());
    fetched.changes.push_back(change->bytes);
    (_carried.shared.IsOnlyDescribed(change->object) ? _carried.described : _carried.objects).insert(change->object);
    // The version this one came after, where it was the value here for the period: the asker may hold its content
    // already and never ask for it, and would count only the days it saw itself (ADR-130).
    const auto read = _carried.shared.IsOnlyDescribed(change->object) ? std::unexpected(Encoding::EncodingFault::Truncated)
                                                                      : Encoding::ReadChange(change->bytes);
    const auto* write = read ? std::get_if<Encoding::WriteObject>(&read->body) : nullptr;
    for (std::size_t place = 0; write != nullptr && place != write->follows.size(); ++place)
    {
      if (stoodLong.size() < fetched.changes.size() && stoodHere.Has(change->object, write->follows[place]))
      {
        stoodLong.insert(write->follows[place]);
      }
    }
  }
  // Never more than there are changes, whatever came off the list at its end.
  while (stoodLong.size() > fetched.changes.size())
  {
    stoodLong.erase(std::prev(stoodLong.end()));
  }
  fetched.stoodLong.assign(stoodLong.begin(), stoodLong.end());
  return fetched;
}

/// The item a piece is wanted of, if the change it names does lead to it and it is here.
[[nodiscard]] const HeldItem* FindNeeded(const StoreIndex& _index, const Sync::WantedPiece& _wanted, const HeldChange& _change) noexcept
{
  bool isNamed = false;
  const HeldManifest* manifest = _change.manifest ? _index.FindManifest(*_change.manifest) : nullptr;
  switch (_wanted.kind)
  {
  case Sync::NeededKind::Manifest:
    isNamed = _change.manifest == _wanted.name;
    break;
  case Sync::NeededKind::Chunk:
    isNamed = manifest != nullptr && std::ranges::binary_search(manifest->chunks, _wanted.name);
    break;
  case Sync::NeededKind::Epoch:
    isNamed = manifest != nullptr && std::ranges::binary_search(manifest->epochs, _wanted.name);
    break;
  case Sync::NeededKind::Component:
  {
    const HeldObject* object = _change.manifest ? nullptr : _index.FindObject(_wanted.change);
    isNamed = object != nullptr && object->creation.binding && object->creation.binding->component == _wanted.name;
    break;
  }
  }
  return isNamed ? _index.FindItem(ItemKindOf(_wanted.kind), _wanted.name) : nullptr;
}

/// The later version that stands for one whose content was given up here: the object's one head, which is here with
/// every chunk it names. Nothing if the version was not given up, if it does not name the chunk that is asked for, or if
/// there is no such head to name.
[[nodiscard]] std::optional<Crypto::Hash256> StandsForGivenUp(const StoreIndex& _index, const Sync::WantedPiece& _wanted,
                                                              const HeldChange& _change) noexcept
{
  const Crypto::Hash256& version = _wanted.change;
  const HeldVersionNotes* noted = _index.FindVersionNotes(version);
  const HeldManifest* named = _change.manifest ? _index.FindManifest(*_change.manifest) : nullptr;
  const bool isGivenUp = noted != nullptr && noted->content == VersionContent::GivenUp && named != nullptr &&
                         std::ranges::binary_search(named->chunks, _wanted.name);
  const HeldObject* object = isGivenUp ? _index.FindObject(_change.object) : nullptr;
  if (object == nullptr || object->heads.size() != 1 || *object->heads.begin() == version)
  {
    return std::nullopt;
  }
  const HeldChange* head = _index.FindChange(*object->heads.begin());
  const HeldManifest* manifest = head == nullptr || !head->manifest ? nullptr : _index.FindManifest(*head->manifest);
  const bool isWhole =
    manifest != nullptr && std::ranges::all_of(manifest->chunks, [&_index](const Crypto::Hash256& _chunk)
                                               { return _index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
  return isWhole ? std::optional(*object->heads.begin()) : std::nullopt;
}

[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const Sync::FetchItems& _request, Carried& _carried,
                                      ItemReading& _reading) noexcept
{
  Sync::ItemsFetched fetched;
  std::set<Crypto::Hash256> stoodLong;
  StoodLongHere stoodHere(_index, _carried.periodDays);
  std::map<Crypto::Hash256, Crypto::Hash256> givenUp;
  Fill fill;
  for (const Sync::WantedPiece& wanted : _request.wanted)
  {
    if (fill.IsFull())
    {
      break;
    }
    // Of an object that is only described, the creation goes and not the component it names.
    const HeldChange* change = _index.FindChange(wanted.change);
    const bool mayBeSent =
      change != nullptr && _carried.shared.MayBeSent(wanted.change, *change) && !_carried.shared.IsOnlyDescribed(change->object);
    const HeldItem* item = mayBeSent ? FindNeeded(_index, wanted, *change) : nullptr;
    if (item == nullptr && mayBeSent && wanted.kind == Sync::NeededKind::Chunk)
    {
      // A chunk that will never come from here, so the asker does not wait for it (ADR-130).
      if (const auto later = StandsForGivenUp(_index, wanted, *change))
      {
        givenUp.try_emplace(wanted.change, *later);
        _carried.objects.insert(change->object);
      }
    }
    if (item == nullptr || wanted.offsetBytes >= item->itemBytes)
    {
      continue;
    }
    const std::size_t pieceBytes =
      std::min<std::size_t>({item->itemBytes - wanted.offsetBytes, Sync::PIECE_BYTES_MAX, std::max<std::size_t>(fill.Room(), 1)});
    const std::vector<std::uint8_t>* bytes =
      _reading.FindPart(ItemKindOf(wanted.kind), wanted.name, *item, wanted.offsetBytes, static_cast<std::uint32_t>(pieceBytes));
    fetched.pieces.push_back({.change = wanted.change,
                              .kind = wanted.kind,
                              .name = wanted.name,
                              .itemBytes = item->itemBytes,
                              .offsetBytes = wanted.offsetBytes,
                              .bytes = CopyOrEmpty(bytes)});
    fill.Add(pieceBytes);
    _carried.objects.insert(change->object);
    if (stoodHere.Has(change->object, wanted.change))
    {
      stoodLong.insert(wanted.change);
    }
  }
  fetched.stoodLong.assign(stoodLong.begin(), stoodLong.end());
  for (const auto& [change, later] : givenUp)
  {
    fetched.givenUp.push_back({.change = change, .standsFor = later});
  }
  return fetched;
}

} // namespace

Encoding::ItemKind ItemKindOf(Sync::NeededKind _kind) noexcept
{
  switch (_kind)
  {
  case Sync::NeededKind::Manifest:
    return Encoding::ItemKind::Manifest;
  case Sync::NeededKind::Component:
    return Encoding::ItemKind::Component;
  case Sync::NeededKind::Epoch:
    return Encoding::ItemKind::EpochRecord;
  case Sync::NeededKind::Chunk:
    break;
  }
  return Encoding::ItemKind::Chunk;
}

void RecordPlaces::CatchUp(const StoreIndex& _index) noexcept
{
  if (m_keyEventDropCount != _index.KeyEventDropCount())
  {
    m_keyEventDropCount = _index.KeyEventDropCount();
    m_keyEvents.clear();
    m_keyEventCount = 0;
    m_keyEventDigest = {};
  }
  for (const std::vector<HeldKeyEvent>& events = _index.KeyEvents(); m_keyEventCount != events.size(); ++m_keyEventCount)
  {
    m_keyEvents.try_emplace(events[m_keyEventCount].name, m_keyEventCount);
    Sync::AddToDigest(m_keyEventDigest, events[m_keyEventCount].name);
  }
  for (const std::vector<HeldCredential>& held = _index.CredentialsHeld(); m_credentialCount != held.size(); ++m_credentialCount)
  {
    m_credentials.try_emplace(held[m_credentialCount].name, m_credentialCount);
    Sync::AddToDigest(m_credentialDigest, held[m_credentialCount].name);
  }
}

const std::size_t* RecordPlaces::FindKeyEvent(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_keyEvents.find(_name);
  return found == m_keyEvents.end() ? nullptr : &found->second;
}

const std::size_t* RecordPlaces::FindCredential(const Crypto::Hash256& _name) const noexcept
{
  const auto found = m_credentials.find(_name);
  return found == m_credentials.end() ? nullptr : &found->second;
}

const Sync::RecordDigest& RecordPlaces::KeyEventDigest() const noexcept
{
  return m_keyEventDigest;
}

const Sync::RecordDigest& RecordPlaces::CredentialDigest() const noexcept
{
  return m_credentialDigest;
}

/// What the device that decides an object says of versions of it (ADR-130). It answers only by days that were noted
/// when the store took a write from this device's own broker (HeldVersionNotes::writtenDay). A day that a look noted,
/// or one for a write that came by sync, is later than the day it happened: also for this device's own writes, where
/// it came back from a backup or was set up anew. It says nothing of a version that it keeps for having stood long,
/// which the head it first found is. Everything else is not known, also where this store is not the decider's, or
/// does not know whose it is.
///
/// A version that has no such day was the value no earlier than the day of the nearest write before it, and no later
/// than the earliest day of a write after it. Where less than the period lies between those two it did not stand
/// long. That holds only along writes that are all this device's own, and never says that one stood long.
[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const Sync::AskStood& _request, Carried& _carried) noexcept
{
  Sync::StoodAnswered answered;
  answered.answers.assign(_request.versions.size(), Sync::Stood::NotKnown);
  const HeldObject* object = _index.FindObject(_request.object);
  const auto* decided = object == nullptr ? nullptr : std::get_if<Encoding::DecidedByOneDevice>(&object->creation.mode);
  if (decided == nullptr || !_carried.self || decided->device != *_carried.self || !object->creation.isEachVersionWhole ||
      _index.IsCacheStore() || _carried.shared.IsOnlyDescribed(_request.object))
  {
    return answered;
  }
  // A day and the place in this device's chain of the write it was noted for. The chain says which of two writes this
  // device signed first, whatever order they came here in.
  struct Written
  {
    std::uint64_t day = 0;
    std::uint64_t number = 0;
  };
  struct Days
  {
    bool isOwn = false;
    bool isKept = false;           // noted as having stood long here
    std::uint64_t number = 0;      // its place in this device's chain
    std::optional<Written> since;  // the day it was written on
    std::optional<Written> before; // that of the nearest write before it, along this device's own writes
  };
  // Down the writes: what came before each.
  std::vector<Days> days(object->writes.size());
  std::optional<Written> before;
  for (std::size_t place = 0; place != object->writes.size(); ++place)
  {
    const HeldChange* change = _index.FindChange(object->writes[place]);
    const HeldVersionNotes* noted = _index.FindVersionNotes(object->writes[place]);
    Days& here = days[place];
    here.isOwn = change != nullptr && change->device == *_carried.self;
    here.isKept = noted != nullptr && noted->hasStoodLong;
    here.number = change == nullptr ? 0 : change->number;
    if (here.isOwn && noted != nullptr && noted->writtenDay)
    {
      here.since = Written{.day = *noted->writtenDay, .number = here.number};
    }
    here.before = before;
    before = !here.isOwn ? std::nullopt : here.since ? here.since : before;
  }
  // And up from the last one, with the earliest day on which a later write of this device's own was written. A write
  // of another device ends the stretch: nothing below it is answered by a day from above it.
  std::optional<Written> later;
  for (std::size_t place = object->writes.size(); place != 0; --place)
  {
    const Crypto::Hash256& write = object->writes[place - 1];
    const Days& here = days[place - 1];
    const auto asked = std::ranges::lower_bound(_request.versions, write);
    const HeldChange* change = _index.FindChange(write);
    if (asked != _request.versions.end() && *asked == write && here.isOwn && !object->heads.contains(write) && change != nullptr &&
        _carried.shared.MayBeSent(write, *change))
    {
      // It was signed after the write its first day is taken from and before the one that was the value on the later
      // day, so it was the value between those two days and on no other.
      const std::optional<Written> from = here.since ? here.since : here.before;
      const bool isBetween = from && later && from->number <= here.number && here.number < later->number && later->day >= from->day;
      Sync::Stood& answer = answered.answers[static_cast<std::size_t>(asked - _request.versions.begin())];
      if (here.isKept)
      {
        answer = Sync::Stood::Long;
      }
      else if (isBetween && later->day - from->day < _carried.periodDays)
      {
        answer = Sync::Stood::NotLong;
      }
      _carried.objects.insert(_request.object);
    }
    if (!here.isOwn)
    {
      later.reset();
    }
    else if (here.since && (!later || here.since->day <= later->day))
    {
      later = here.since;
    }
  }
  return answered;
}

SyncServed AnswerSync(const StoreIndex& _index, const RecordPlaces& _places, const Sync::SyncRequest& _request,
                      const SharedObjects& _shared, ItemReading& _reading, std::uint64_t _periodDays,
                      const std::optional<Crypto::Hash256>& _self) noexcept
{
  Carried carried{.shared = _shared, .objects = {}, .described = {}, .periodDays = _periodDays, .self = _self};
  struct Handler
  {
    const StoreIndex& index;
    const RecordPlaces& places;
    Carried& carried;
    ItemReading& reading;

    [[nodiscard]] Sync::SyncAnswer operator()(const Sync::ListRecords& _one) const noexcept
    {
      return Answer(index, _one);
    }
    [[nodiscard]] Sync::SyncAnswer operator()(const Sync::FetchRecords& _one) const noexcept
    {
      return Answer(index, places, _one);
    }
    [[nodiscard]] Sync::SyncAnswer operator()(const Sync::CompareChains& _one) const noexcept
    {
      return Answer(index, _one, carried.shared);
    }
    [[nodiscard]] Sync::SyncAnswer operator()(const Sync::FetchChanges& _one) const noexcept
    {
      return Answer(index, _one, carried);
    }
    [[nodiscard]] Sync::SyncAnswer operator()(const Sync::FetchItems& _one) const noexcept
    {
      return Answer(index, _one, carried, reading);
    }
    [[nodiscard]] Sync::SyncAnswer operator()(const Sync::AskStood& _one) const noexcept
    {
      return Answer(index, _one, carried);
    }
  };
  SyncServed served{.objects = {}, .described = {}, .answer = WithChoice(_request, Handler{_index, _places, carried, _reading})};
  served.objects.assign(carried.objects.begin(), carried.objects.end());
  served.described.assign(carried.described.begin(), carried.described.end());
  return served;
}

} // namespace Neuron::ObjectStoreCore
