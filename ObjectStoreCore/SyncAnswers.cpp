// ObjectStoreCore/SyncAnswers.cpp
#include "pch.h"
#include "ObjectStoreCore/SyncAnswers.h"

#include "Encoding/Credentials.h"
#include "Encoding/Manifest.h"
#include "ObjectStoreCore/ChainShape.h"
#include "ObjectStoreCore/Choice.h"

#include <algorithm>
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
};

[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const Sync::FetchChanges& _request, Carried& _carried) noexcept
{
  Sync::ChangesFetched fetched;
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
  }
  return fetched;
}

/// The items a change leads to, looked up once for a request that asks for several of one manifest's chunks.
class NeededItems
{
public:
  NeededItems(const StoreIndex& _index, ItemReading& _reading) noexcept
    : m_index(_index),
      m_reading(_reading)
  {
  }

  /// Whether the manifests looked at are as much as one answer looks at, so that a chunk was not looked for.
  [[nodiscard]] bool IsFull() const noexcept
  {
    return m_isFull;
  }

  /// The item a piece is wanted of, if the change it names is here and does lead to it. None, too, while the manifest that
  /// says so has not been read.
  [[nodiscard]] const HeldItem* Find(const Sync::WantedPiece& _wanted, const HeldChange& _change) noexcept
  {
    switch (_wanted.kind)
    {
    case Sync::NeededKind::Manifest:
      return _change.manifest == _wanted.name ? m_index.FindItem(Encoding::ItemKind::Manifest, _wanted.name) : nullptr;
    case Sync::NeededKind::Chunk:
      return _change.manifest && ChunksOf(*_change.manifest).contains(_wanted.name)
               ? m_index.FindItem(Encoding::ItemKind::Chunk, _wanted.name)
               : nullptr;
    case Sync::NeededKind::Epoch:
      return _change.manifest && EpochsOf(*_change.manifest).contains(_wanted.name)
               ? m_index.FindItem(Encoding::ItemKind::EpochRecord, _wanted.name)
               : nullptr;
    case Sync::NeededKind::Component:
      break;
    }
    const HeldObject* object = _change.manifest ? nullptr : m_index.FindObject(_wanted.change);
    const bool isNamed = object != nullptr && object->creation.binding && object->creation.binding->component == _wanted.name;
    return isNamed ? m_index.FindItem(Encoding::ItemKind::Component, _wanted.name) : nullptr;
  }

private:
  [[nodiscard]] const std::set<Crypto::Hash256>& ChunksOf(const Crypto::Hash256& _manifest) noexcept
  {
    Read(_manifest);
    return m_chunks[_manifest];
  }

  [[nodiscard]] const std::set<Crypto::Hash256>& EpochsOf(const Crypto::Hash256& _manifest) noexcept
  {
    Read(_manifest);
    return m_epochs[_manifest];
  }

  void Read(const Crypto::Hash256& _manifest) noexcept
  {
    if (m_chunks.contains(_manifest))
    {
      return;
    }
    std::set<Crypto::Hash256>& chunks = m_chunks[_manifest];
    std::set<Crypto::Hash256>& epochs = m_epochs[_manifest];
    const HeldItem* held = m_index.FindItem(Encoding::ItemKind::Manifest, _manifest);
    if (held == nullptr)
    {
      return;
    }
    if (m_isFull || (m_manifestBytes != 0 && m_manifestBytes + held->itemBytes > ANSWER_MANIFEST_BYTES_MAX))
    {
      m_isFull = true;
      return;
    }
    m_manifestBytes += held->itemBytes;
    if (const std::vector<std::uint8_t>* bytes = m_reading.Find(Encoding::ItemKind::Manifest, _manifest, *held))
    {
      if (const auto manifest = Encoding::ReadManifest(*bytes))
      {
        for (const Encoding::ManifestChunk& chunk : manifest->chunks)
        {
          chunks.insert(chunk.address);
          epochs.insert(chunk.epoch);
        }
      }
    }
  }

  const StoreIndex& m_index;
  ItemReading& m_reading;
  std::uint64_t m_manifestBytes = 0;
  bool m_isFull = false;
  std::map<Crypto::Hash256, std::set<Crypto::Hash256>> m_chunks;
  std::map<Crypto::Hash256, std::set<Crypto::Hash256>> m_epochs;
};

[[nodiscard]] Sync::SyncAnswer Answer(const StoreIndex& _index, const Sync::FetchItems& _request, Carried& _carried,
                                      ItemReading& _reading) noexcept
{
  Sync::ItemsFetched fetched;
  Fill fill;
  NeededItems needed(_index, _reading);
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
    const HeldItem* item = mayBeSent ? needed.Find(wanted, *change) : nullptr;
    if (needed.IsFull())
    {
      break;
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

SyncServed AnswerSync(const StoreIndex& _index, const RecordPlaces& _places, const Sync::SyncRequest& _request,
                      const SharedObjects& _shared, ItemReading& _reading) noexcept
{
  Carried carried{.shared = _shared, .objects = {}, .described = {}};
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
  };
  SyncServed served{.objects = {}, .described = {}, .answer = WithChoice(_request, Handler{_index, _places, carried, _reading})};
  served.objects.assign(carried.objects.begin(), carried.objects.end());
  served.described.assign(carried.described.begin(), carried.described.end());
  return served;
}

} // namespace Neuron::ObjectStoreCore
