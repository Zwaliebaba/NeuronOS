// ObjectStoreCore/StoreAnswers.cpp
#include "pch.h"
#include "ObjectStoreCore/StoreAnswers.h"
#include "ObjectStoreCore/BackupReading.h"

#include "Encoding/Credentials.h"
#include "Encoding/EpochRecord.h"
#include "ObjectStoreCore/Choice.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{
namespace
{

using Encoding::BrokerToStoreAnswer;
using Encoding::RuntimeToStoreAnswer;
using Encoding::ServiceDetail;

struct OutcomeAndDetail
{
  PCode::Outcome outcome;
  std::uint32_t detail;
};

template <class Detail> [[nodiscard]] constexpr OutcomeAndDetail Say(PCode::Outcome _outcome, Detail _detail) noexcept
{
  return {.outcome = _outcome, .detail = static_cast<std::uint32_t>(_detail)};
}

[[nodiscard]] OutcomeAndDetail OutcomeOf(StoreFault _fault) noexcept
{
  using PCode::Outcome;
  switch (_fault)
  {
  case StoreFault::UnsupportedVersion:
    return Say(Outcome::UnsupportedVersion, ServiceDetail::None);
  case StoreFault::TooLarge:
    return Say(Outcome::Rejected, PCode::Detail::TooLarge);
  case StoreFault::TooMuchWaiting:
    return Say(Outcome::Busy, ServiceDetail::None);
  case StoreFault::NoRoom:
    return Say(Outcome::NotCommitted, ServiceDetail::NoRoom);
  case StoreFault::ObjectMissing:
  case StoreFault::FollowedMissing:
  case StoreFault::SubjectMissing:
    return Say(Outcome::Rejected, ServiceDetail::NotHere);
  case StoreFault::ManifestMissing:
    return Say(Outcome::Rejected, ServiceDetail::ManifestMissing);
  case StoreFault::ChunkMissing:
    return Say(Outcome::Rejected, ServiceDetail::ChunkMissing);
  case StoreFault::KeyEventMissing:
    return Say(Outcome::Rejected, ServiceDetail::TooFarBehind);
  case StoreFault::ChainMoved:
    return Say(Outcome::Rejected, ServiceDetail::ChainMoved);
  case StoreFault::HeadsMoved:
    return Say(Outcome::Conflict, ServiceDetail::HeadsMoved);
  case StoreFault::NotDecidedHere:
    return Say(Outcome::Rejected, ServiceDetail::NotDecidedHere);
  case StoreFault::IntentKnown:
    return Say(Outcome::Rejected, ServiceDetail::IntentKnown);
  case StoreFault::EpochMissing:
    return Say(Outcome::Rejected, ServiceDetail::EpochMissing);
  case StoreFault::IntentForgotten:
    return Say(Outcome::Rejected, ServiceDetail::IntentForgotten);
  case StoreFault::IntentNotEnded:
    return Say(Outcome::Rejected, ServiceDetail::IntentNotEnded);
  case StoreFault::Unreadable:
  case StoreFault::PieceOutOfPlace:
  case StoreFault::ManifestDiffers:
  case StoreFault::Unsigned:
  case StoreFault::RestedOn:
  case StoreFault::NoCacheStore:
  case StoreFault::CopyOutOfPlace:
  case StoreFault::NoOldVersions:
  case StoreFault::NoteOutOfPlace:
  case StoreFault::ChunkNamed:
    break;
  }
  return Say(Outcome::Rejected, PCode::Detail::BadValue);
}

template <class Answer> [[nodiscard]] Answer NotDone(const OutcomeAndDetail& _why) noexcept
{
  return {.outcome = _why.outcome, .detail = _why.detail, .results = std::nullopt};
}

template <class Answer, class Result> [[nodiscard]] Answer Done(Result _result) noexcept
{
  return {.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(_result)};
}

[[nodiscard]] std::vector<std::uint8_t> CopyOrEmpty(const std::vector<std::uint8_t>* _bytes) noexcept
{
  return _bytes == nullptr ? std::vector<std::uint8_t>{} : *_bytes;
}

/// Counts what goes in one answer of a list.
class Part
{
public:
  /// Whether this much more goes in, and counts it if so. The first always does.
  [[nodiscard]] bool Takes(std::size_t _bytes, std::size_t _countMax = Encoding::SERVICE_LIST_MAX) noexcept
  {
    if (m_count != 0 && (m_count == _countMax || _bytes > ANSWER_PART_BYTES_MAX || m_bytes > ANSWER_PART_BYTES_MAX - _bytes))
    {
      return false;
    }
    ++m_count;
    m_bytes += _bytes;
    return true;
  }

private:
  std::size_t m_count = 0;
  std::size_t m_bytes = 0;
};

// ── What both ask ──

template <class Answer>
[[nodiscard]] Answer Read(const StoreIndex& _index, Encoding::KeepingService _service, const Encoding::ReadKeptValue& _read) noexcept
{
  const std::vector<std::uint8_t>* value = _index.FindKeptValue(_service, _read.name);
  Encoding::KeptValueRead result;
  if (value != nullptr)
  {
    result.bytes = *value;
  }
  return Done<Answer>(std::move(result));
}

template <class Answer>
[[nodiscard]] Answer List(const StoreIndex& _index, Encoding::KeepingService _service, const Encoding::ListKeptValues& _list) noexcept
{
  const auto& values = _index.KeptValues(_service);
  Encoding::KeptValuesListed result;
  auto next = values.upper_bound(_list.after);
  for (; next != values.end() && result.names.size() != Encoding::SERVICE_LIST_MAX; ++next)
  {
    result.names.push_back(next->first);
  }
  result.isLast = next == values.end();
  return Done<Answer>(std::move(result));
}

// ── The broker ──

/// A commit as the broker's call says it, put as the store writes it down.
class CommitTranslation
{
public:
  void Take(Encoding::CommitChange& _entry) noexcept
  {
    if (_entry.inheritedHead)
    {
      inheritedHeads[Crypto::HashOf(Crypto::HashKind::Change, _entry.change)] = *_entry.inheritedHead;
    }
    Add(Encoding::ChangeEntry{std::move(_entry.change)});
    if (!_entry.manifest.empty())
    {
      manifests.push_back(std::move(_entry.manifest));
    }
  }
  void Take(Encoding::CommitKeyEvent& _entry) noexcept
  {
    Add(Encoding::KeyEventEntry{std::move(_entry.event)});
  }
  void Take(Encoding::CommitCredentials& _entry) noexcept
  {
    auto credentials = Encoding::ReadCredentials(_entry.credentials);
    if (!credentials)
    {
      isReadable = false;
      return;
    }
    for (Encoding::Credential& credential : credentials->items)
    {
      Add(Encoding::CredentialEntry{.kind = credential.kind, .credential = std::move(credential.item)});
      Add(Encoding::SignatureEntry{std::move(credential.signatures)});
    }
  }
  void Take(Encoding::CommitSignatures& _entry) noexcept
  {
    Add(Encoding::SignatureEntry{std::move(_entry.signatures)});
  }
  void Take(Encoding::CommitLink& _entry) noexcept
  {
    Add(Encoding::ChainLinkEntry{.device = _entry.device, .link = _entry.entry});
  }
  void Take(Encoding::CommitServedIntent& _entry) noexcept
  {
    Add(Encoding::ServedIntentEntry{std::move(_entry.served)});
  }
  void Take(Encoding::CommitKeptValue& _entry) noexcept
  {
    const bool isBrokers = _entry.owner == Encoding::KeptValueOwner::Broker;
    Add(Encoding::KeptValueEntry{.service = isBrokers ? Encoding::KeepingService::Broker : Encoding::KeepingService::Runtime,
                                 .name = _entry.value.name,
                                 .value = std::move(_entry.value.bytes)});
  }
  void Take(Encoding::ForgetKeptValue& _entry) noexcept
  {
    Add(Encoding::KeptValueEntry{.service = Encoding::KeepingService::Broker, .name = _entry.name, .value = std::nullopt});
  }
  void Take(Encoding::CommitKeyRecord& _entry) noexcept
  {
    // The record says where on this device's chain it stands, so the link is made from it and from nothing else.
    Encoding::ChainLinkEntry link;
    if (_entry.kind == Encoding::KeyRecordKind::Epoch)
    {
      const auto record = Encoding::ReadEpochRecord(_entry.record);
      if (!record)
      {
        isReadable = false;
        return;
      }
      link = {.device = record->head.signer.device,
              .link = {.number = record->head.place.number,
                       .kind = Encoding::LinkKind::EpochRecord,
                       .item = Encoding::NameOfItem(Encoding::ItemKind::EpochRecord, _entry.record),
                       .previous = record->head.place.previous}};
      keyRecords.emplace_back(Encoding::ItemKind::EpochRecord, std::move(_entry.record));
    }
    else
    {
      const auto grant = Encoding::ReadKeyGrant(_entry.record);
      if (!grant)
      {
        isReadable = false;
        return;
      }
      grantedEpochs.push_back(grant->head.epoch);
      link = {.device = grant->head.signer.device,
              .link = {.number = grant->head.place.number,
                       .kind = Encoding::LinkKind::KeyGrant,
                       .item = Encoding::NameOfItem(Encoding::ItemKind::KeyGrant, _entry.record),
                       .previous = grant->head.place.previous}};
      keyRecords.emplace_back(Encoding::ItemKind::KeyGrant, std::move(_entry.record));
    }
    Add(link);
  }
  void Take(Encoding::DropKeyEvents& _entry) noexcept
  {
    after = std::move(_entry.after);
    if (!_entry.names.empty())
    {
      Add(Encoding::DropKeyEventsEntry{std::move(_entry.names)});
    }
  }

  Encoding::StoreCommit commit;
  std::vector<std::vector<std::uint8_t>> manifests;
  std::vector<Crypto::Hash256> after; // what has to be here first
  std::vector<KeyRecord> keyRecords;
  std::vector<Crypto::Hash256> grantedEpochs; // whose records have to be here first
  InheritedHeads inheritedHeads;
  bool isReadable = true;

private:
  template <class Entry> void Add(Entry _entry) noexcept
  {
    commit.entries.emplace_back(std::move(_entry));
  }
};

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, Encoding::CommitEntries& _request) noexcept
{
  CommitTranslation translation;
  for (Encoding::CommitEntry& entry : _request.entries)
  {
    WithChoice(entry, [&translation](auto& _entry) { translation.Take(_entry); });
  }
  if (!translation.isReadable)
  {
    return NotDone<BrokerToStoreAnswer>(OutcomeOf(StoreFault::Unreadable));
  }
  if (!std::ranges::all_of(translation.after, [&_storage](const Crypto::Hash256& _name) { return _storage.Index().HoldsRecord(_name); }))
  {
    return NotDone<BrokerToStoreAnswer>(OutcomeOf(StoreFault::SubjectMissing));
  }
  if (!std::ranges::all_of(translation.grantedEpochs,
                           [&_storage](const Crypto::Hash256& _epoch) { return _storage.Index().FindEpochObject(_epoch) != nullptr; }))
  {
    return NotDone<BrokerToStoreAnswer>(OutcomeOf(StoreFault::SubjectMissing));
  }
  auto committed = _storage.Commit(translation.commit, std::move(translation.manifests), CommitOrigin::Own,
                                   std::move(translation.keyRecords), translation.inheritedHeads);
  if (!committed)
  {
    auto answer = NotDone<BrokerToStoreAnswer>(OutcomeOf(committed.error().fault));
    if (committed.error().present != Encoding::CommitRefusal{})
    {
      answer.results = Encoding::EntriesCommitted{std::move(committed.error().present)};
    }
    return answer;
  }
  return Done<BrokerToStoreAnswer>(Encoding::EntriesCommitted{});
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadKeyEvents& _request) noexcept
{
  const std::vector<HeldKeyEvent>& events = _storage.Index().KeyEvents();
  Encoding::KeyEventsRead result;
  Part part;
  std::size_t next = static_cast<std::size_t>(std::min<std::uint64_t>(_request.start, events.size()));
  for (; next != events.size(); ++next)
  {
    Encoding::SignedRecord event{.record = events[next].bytes,
                                 .signatures = CopyOrEmpty(_storage.Index().FindSignatures(events[next].subject))};
    if (!part.Takes(event.record.size() + event.signatures.size()))
    {
      break;
    }
    result.events.push_back(std::move(event));
  }
  result.isLast = next == events.size();
  return Done<BrokerToStoreAnswer>(std::move(result));
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadStoredCredentials& _request) noexcept
{
  const std::vector<HeldCredential>& held = _storage.Index().CredentialsHeld();
  Encoding::Credentials credentials;
  Part part;
  std::size_t next = static_cast<std::size_t>(std::min<std::uint64_t>(_request.start, held.size()));
  for (; next != held.size(); ++next)
  {
    Encoding::Credential credential{
      .kind = held[next].kind, .item = held[next].bytes, .signatures = CopyOrEmpty(_storage.Index().FindSignatures(held[next].name))};
    if (!part.Takes(credential.item.size() + credential.signatures.size(), Encoding::CREDENTIALS_MAX))
    {
      break;
    }
    credentials.items.push_back(std::move(credential));
  }
  std::ranges::sort(credentials.items, {}, [](const Encoding::Credential& _credential) { return Encoding::NameOf(_credential); });
  auto bytes = Encoding::WriteCredentials(credentials);
  if (!bytes)
  {
    return NotDone<BrokerToStoreAnswer>(Say(PCode::Outcome::Rejected, PCode::Detail::ResultTooLarge));
  }
  return Done<BrokerToStoreAnswer>(
    Encoding::StoredCredentialsRead{.credentials = std::move(*bytes), .next = next, .isLast = next == held.size()});
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadChain& _request) noexcept
{
  Encoding::ChainRead result;
  result.isLast = true;
  if (const HeldChain* chain = _storage.Index().FindChain(_request.device))
  {
    const std::uint64_t held = chain->line.size();
    const std::uint64_t start = std::min(_request.after, held);
    const std::uint64_t end = std::min(held, start + Encoding::SERVICE_LIST_MAX);
    // An entry names the link before it, and nothing follows the last one yet.
    result.stretch.start = start == held ? chain->end : Encoding::ItemLink{.number = start, .hash = chain->line[start].previous};
    for (std::uint64_t index = start; index < end; ++index)
    {
      result.stretch.items.push_back({.kind = chain->line[index].kind, .name = chain->line[index].item});
    }
    result.isLast = end == held;
    for (const auto& [keyGroup, latest] : chain->latestSigned)
    {
      const std::vector<std::uint8_t>* signatures = _storage.Index().FindSignatures(latest.hash);
      // Once each, with the part that has the link they are over, or with the first if that is asked for no more.
      const bool isDue = latest.number <= end && (latest.number > start || _request.after >= held);
      if (isDue && signatures != nullptr && !std::ranges::contains(result.signatures, *signatures))
      {
        result.signatures.push_back(*signatures);
      }
    }
  }
  return Done<BrokerToStoreAnswer>(std::move(result));
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadKeptValue& _request) noexcept
{
  return Read<BrokerToStoreAnswer>(_storage.Index(), Encoding::KeepingService::Broker, _request);
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ListKeptValues& _request) noexcept
{
  return List<BrokerToStoreAnswer>(_storage.Index(), Encoding::KeepingService::Broker, _request);
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadCreation& _request) noexcept
{
  const HeldChange* creation = _storage.Index().FindChange(_request.object);
  if (_storage.Index().FindObject(_request.object) == nullptr || creation == nullptr)
  {
    return NotDone<BrokerToStoreAnswer>(Say(PCode::Outcome::Rejected, ServiceDetail::NotHere));
  }
  return Done<BrokerToStoreAnswer>(Encoding::CreationRead{creation->bytes});
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadWrites& _request) noexcept
{
  const HeldObject* object = _storage.Index().FindObject(_request.object);
  if (object == nullptr)
  {
    return NotDone<BrokerToStoreAnswer>(Say(PCode::Outcome::Rejected, ServiceDetail::NotHere));
  }
  Encoding::WritesRead result;
  result.count = object->writes.size();
  Part part;
  std::size_t next = static_cast<std::size_t>(std::min<std::uint64_t>(_request.start, object->writes.size()));
  for (; next != object->writes.size(); ++next)
  {
    const HeldChange* change = _storage.Index().FindChange(object->writes[next]);
    if (change == nullptr)
    {
      continue; // a write is held for as long as its object names it
    }
    if (!part.Takes(change->bytes.size()))
    {
      break;
    }
    result.changes.push_back(change->bytes);
  }
  result.isLast = next == object->writes.size();
  return Done<BrokerToStoreAnswer>(std::move(result));
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::StateOrderHead& _request) noexcept
{
  _storage.StateOrderHead(_request.object, _request.head);
  return Done<BrokerToStoreAnswer>(Encoding::OrderHeadStated{});
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadForBackup& _request,
                                            ItemReading& _reading) noexcept
{
  const auto question = Encoding::ReadBackupQuestion(_request.question);
  if (!question)
  {
    return NotDone<BrokerToStoreAnswer>(question.error() == Encoding::EncodingFault::UnsupportedVersion
                                          ? Say(PCode::Outcome::UnsupportedVersion, ServiceDetail::None)
                                          : Say(PCode::Outcome::Rejected, PCode::Detail::BadValue));
  }
  auto answer = Encoding::WriteBackupAnswer(AnswerForBackup(_storage.Index(), *question, _reading));
  return answer ? Done<BrokerToStoreAnswer>(Encoding::BackupRead{std::move(*answer)})
                : NotDone<BrokerToStoreAnswer>(Say(PCode::Outcome::Rejected, PCode::Detail::ResultTooLarge));
}

/// A node's store answers these (ObjectStoreCore/NodeKeeper.h), and the object store hands them to it before they come
/// here.
[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& /*_storage*/, const Encoding::ServeNode& /*_request*/) noexcept
{
  return NotDone<BrokerToStoreAnswer>(Say(PCode::Outcome::Rejected, PCode::Detail::BadValue));
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::StateHeirs& _request) noexcept
{
  _storage.StateHeirs(_request.heirs);
  return Done<BrokerToStoreAnswer>(Encoding::HeirsStated{});
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadHeldThrough& _request) noexcept
{
  const StoreIndex& index = _storage.Index();
  Encoding::HeldThroughRead result;
  const HeldChain* chain = index.FindChain(_request.device);
  if (chain == nullptr)
  {
    return Done<BrokerToStoreAnswer>(result);
  }
  // A version that is here without its content (ADR-130) is not held as an heir needs it. It counts all the same where
  // a later version of its object on this chain is whole here: that one is then what the heir goes on from. So the
  // last whole version of each object on the chain is found first.
  // One that is no part of its object's order stands in no heir's way, with content or without.
  const auto isWithoutContent = [&index](const Crypto::Hash256& _change)
  {
    const HeldChange* change = index.FindChange(_change);
    const HeldObject* object = change == nullptr || !index.LacksContent(_change) ? nullptr : index.FindObject(change->object);
    return object != nullptr && index.CountsForTheOrder(object->creation, change->device, change->number);
  };
  std::map<Crypto::Hash256, std::pair<std::uint64_t, Crypto::Hash256>> lastWhole; // by object: the number and the change
  for (const Encoding::ChainEntry& entry : chain->line)
  {
    const HeldChange* change =
      entry.kind == Encoding::LinkKind::Change && entry.number <= _request.upTo ? index.FindChange(entry.item) : nullptr;
    const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
    if (manifest != nullptr && !isWithoutContent(entry.item) &&
        std::ranges::all_of(manifest->chunks, [&index](const Crypto::Hash256& _chunk)
                            { return index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; }))
    {
      lastWhole[change->object] = {entry.number, entry.item};
    }
  }
  bool isFirstOpen = true;
  std::set<Crypto::Hash256> later;
  for (const Encoding::ChainEntry& entry : chain->line)
  {
    // Only a change stands in an object's order, so only a change that is lacking here could come later and stand
    // before what the heir writes. Every other kind is passed over: a call or a backup manifest no other store
    // keeps, a key grant sync does not carry. The kind is in the link, so a change can't be here as another kind
    // (ADR-129).
    const HeldChange* change = entry.kind == Encoding::LinkKind::Change ? index.FindChange(entry.item) : nullptr;
    const bool isLacking = entry.kind == Encoding::LinkKind::Change && change == nullptr;
    if (isLacking || entry.number > _request.upTo)
    {
      break;
    }
    if (isWithoutContent(entry.item))
    {
      isFirstOpen = false;
      const auto whole = lastWhole.find(change->object);
      if (whole == lastWhole.end() || whole->second.first <= entry.number ||
          (!later.contains(whole->second.second) && later.size() == Encoding::HELD_LATER_VERSIONS_MAX))
      {
        break;
      }
      later.insert(whole->second.second);
    }
    const Encoding::ItemLink link{.number = entry.number, .hash = LinkOf(_request.device, entry)};
    result.throughWithLater = link;
    if (isFirstOpen)
    {
      result.through = link;
    }
  }
  for (const Crypto::Hash256& name : later)
  {
    result.later.push_back(index.FindChange(name)->bytes);
  }
  return Done<BrokerToStoreAnswer>(result);
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, Encoding::KeepKeyGrant& _request) noexcept
{
  const auto grant = Encoding::ReadKeyGrant(_request.grant);
  if (!grant)
  {
    return NotDone<BrokerToStoreAnswer>(OutcomeOf(StoreFault::Unreadable));
  }
  if (_storage.Index().FindEpochObject(grant->head.epoch) == nullptr)
  {
    return NotDone<BrokerToStoreAnswer>(OutcomeOf(StoreFault::SubjectMissing));
  }
  const auto name = _storage.KeepItem(Encoding::ItemKind::KeyGrant, std::move(_request.grant));
  if (!name)
  {
    return NotDone<BrokerToStoreAnswer>(OutcomeOf(name.error().fault));
  }
  _storage.NoteOpenedGrant(*name, grant->head.epoch, grant->reader.keyGroup);
  return Done<BrokerToStoreAnswer>(Encoding::KeyGrantKept{});
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, Encoding::KeepLogChunk& _request) noexcept
{
  const auto name = _storage.KeepItem(Encoding::ItemKind::Chunk, std::move(_request.chunk));
  return name ? Done<BrokerToStoreAnswer>(Encoding::LogChunkKept{}) : NotDone<BrokerToStoreAnswer>(OutcomeOf(name.error().fault));
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ListEpochs& _request) noexcept
{
  Encoding::EpochsListed result;
  result.isLast = true;
  if (const std::vector<Crypto::Hash256>* epochs = _storage.Index().EpochsOf(_request.object))
  {
    // The one that came last first: it is the likeliest to be one that may still be written under.
    const std::size_t passed = static_cast<std::size_t>(std::min<std::uint64_t>(_request.start, epochs->size()));
    const std::size_t count = std::min(epochs->size() - passed, Encoding::SERVICE_LIST_MAX);
    result.epochs.assign(epochs->rbegin() + static_cast<std::ptrdiff_t>(passed),
                         epochs->rbegin() + static_cast<std::ptrdiff_t>(passed + count));
    result.isLast = passed + count == epochs->size();
  }
  return Done<BrokerToStoreAnswer>(std::move(result));
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ListEpochsWithoutGrant& _request) noexcept
{
  // A bounded look for one answer, so that a store with many epochs that all have their grant answers in time.
  constexpr std::size_t LOOKED_AT_MAX = 16 * Encoding::SERVICE_LIST_MAX;
  const StoreIndex& index = _storage.Index();
  const auto& all = index.EpochObjects();
  Encoding::EpochsWithoutGrantListed result;
  result.through = _request.after;
  auto next = all.upper_bound(_request.after);
  for (std::size_t lookedAt = 0; next != all.end() && lookedAt < LOOKED_AT_MAX && result.epochs.size() < Encoding::SERVICE_LIST_MAX;
       ++next, ++lookedAt)
  {
    if (index.FindGrantBy(next->first, _request.keyGroup, _request.signedBy) == nullptr)
    {
      result.epochs.push_back({.object = next->second, .epoch = next->first});
    }
    result.through = next->first;
  }
  result.isLast = next == all.end();
  return Done<BrokerToStoreAnswer>(std::move(result));
}

[[nodiscard]] BrokerToStoreAnswer ForBroker(ObjectStorage& _storage, const Encoding::ReadEpoch& _request, ItemReading& _reading) noexcept
{
  const StoreIndex& index = _storage.Index();
  const HeldItem* held = index.FindItem(Encoding::ItemKind::EpochRecord, _request.epoch);
  if (held == nullptr)
  {
    return NotDone<BrokerToStoreAnswer>(Say(PCode::Outcome::Rejected, ServiceDetail::NotHere));
  }
  Encoding::EpochRead result{.record = CopyOrEmpty(_reading.Find(Encoding::ItemKind::EpochRecord, _request.epoch, *held)), .grant = {}};
  // One that opens before any other: a grant that came later from another device, and may open nothing, never stands in
  // front of the one a device made for itself, nor of one that its broker has opened (ADR-137, finding 46).
  const Crypto::Hash256* opens = _storage.FindGrantThatOpens(_request.epoch, _request.keyGroup, _request.signedBy);
  if (const Crypto::Hash256* grant = opens != nullptr ? opens : index.FindGrant(_request.epoch, _request.keyGroup))
  {
    if (const HeldItem* heldGrant = index.FindItem(Encoding::ItemKind::KeyGrant, *grant))
    {
      result.grant = CopyOrEmpty(_reading.Find(Encoding::ItemKind::KeyGrant, *grant, *heldGrant));
    }
  }
  return Done<BrokerToStoreAnswer>(std::move(result));
}

// ── The runtime ──

[[nodiscard]] Encoding::ItemKind KindOf(Encoding::StoredItemKind _kind) noexcept
{
  switch (_kind)
  {
  case Encoding::StoredItemKind::Manifest:
    return Encoding::ItemKind::Manifest;
  case Encoding::StoredItemKind::Component:
    return Encoding::ItemKind::Component;
  case Encoding::StoredItemKind::Chunk:
    break;
  }
  return Encoding::ItemKind::Chunk;
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ReadObject& _request) noexcept
{
  const HeldObject* object = _storage.Index().FindObject(_request.object);
  const HeldChange* creation = _storage.Index().FindChange(_request.object);
  if (object == nullptr || creation == nullptr)
  {
    return NotDone<RuntimeToStoreAnswer>(Say(PCode::Outcome::NotAvailableOffline, ServiceDetail::NotHere));
  }
  return Done<RuntimeToStoreAnswer>(
    Encoding::ObjectRead{.creation = creation->bytes, .heads = _storage.HeadsFor(_request.object), .changeCount = object->writes.size()});
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ReadChanges& _request,
                                              ItemReading& _reading) noexcept
{
  const StoreIndex& index = _storage.Index();
  const HeldObject* object = index.FindObject(_request.object);
  if (object == nullptr)
  {
    return NotDone<RuntimeToStoreAnswer>(Say(PCode::Outcome::NotAvailableOffline, ServiceDetail::NotHere));
  }
  Encoding::ChangesRead result;
  Part part;
  std::size_t next = static_cast<std::size_t>(std::min<std::uint64_t>(_request.start, object->writes.size()));
  for (; next != object->writes.size(); ++next)
  {
    // A write is only here with its manifest (ObjectStoreCore/CommitJudge.h).
    const HeldChange* change = index.FindChange(object->writes[next]);
    const Crypto::Hash256* name = change == nullptr || !change->manifest ? nullptr : &*change->manifest;
    const HeldItem* manifest = name == nullptr ? nullptr : index.FindItem(Encoding::ItemKind::Manifest, *name);
    if (manifest == nullptr || !part.Takes(change->bytes.size() + manifest->itemBytes))
    {
      break;
    }
    // All of them are asked for in one pass, since the index says how large they are.
    result.versions.push_back(
      {.change = change->bytes, .manifest = CopyOrEmpty(_reading.Find(Encoding::ItemKind::Manifest, *name, *manifest))});
  }
  result.isLast = next == object->writes.size();
  return Done<RuntimeToStoreAnswer>(std::move(result));
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ReadItem& _request, ItemReading& _reading) noexcept
{
  const Encoding::ItemKind kind = KindOf(_request.kind);
  const HeldItem* item = _storage.Index().FindItem(kind, _request.name);
  if (item == nullptr)
  {
    // Content this device gave up is said to be so. The others were asked first, as for any item that is not here.
    const bool isGivenUp = kind == Encoding::ItemKind::Chunk && _storage.Index().IsGivenUpChunk(_request.name);
    return NotDone<RuntimeToStoreAnswer>(
      Say(PCode::Outcome::NotAvailableOffline, isGivenUp ? ServiceDetail::NotKept : ServiceDetail::NotHere));
  }
  return Done<RuntimeToStoreAnswer>(Encoding::ItemRead{CopyOrEmpty(_reading.Find(kind, _request.name, *item))});
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, Encoding::KeepChunk& _request) noexcept
{
  const auto name = _storage.KeepItem(Encoding::ItemKind::Chunk, std::move(_request.chunk));
  return name ? Done<RuntimeToStoreAnswer>(Encoding::ChunkKept{*name}) : NotDone<RuntimeToStoreAnswer>(OutcomeOf(name.error().fault));
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, Encoding::CommitKeptValues& _request) noexcept
{
  Encoding::StoreCommit commit;
  for (Encoding::KeptValue& value : _request.set)
  {
    commit.entries.emplace_back(
      Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime, .name = value.name, .value = std::move(value.bytes)});
  }
  for (const Crypto::Hash256& name : _request.forget)
  {
    commit.entries.emplace_back(
      Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime, .name = name, .value = std::nullopt});
  }
  const auto committed = _storage.Commit(commit, {}, CommitOrigin::Own);
  return committed ? Done<RuntimeToStoreAnswer>(Encoding::KeptValuesCommitted{})
                   : NotDone<RuntimeToStoreAnswer>(OutcomeOf(committed.error().fault));
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ReadServedIntent& _request) noexcept
{
  Encoding::ServedIntentRead result;
  if (const Encoding::ServedIntent* served = _storage.Index().FindIntent(_request.intent))
  {
    result.served = *served;
  }
  return Done<RuntimeToStoreAnswer>(std::move(result));
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ReadKeptValue& _request) noexcept
{
  return Read<RuntimeToStoreAnswer>(_storage.Index(), Encoding::KeepingService::Runtime, _request);
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ListKeptValues& _request) noexcept
{
  return List<RuntimeToStoreAnswer>(_storage.Index(), Encoding::KeepingService::Runtime, _request);
}

/// The second by which an intent has ended: its end rounded up, as the judge of a forgetting takes it.
[[nodiscard]] std::uint64_t EndSecondsOf(std::uint64_t _endsAtNanoseconds) noexcept
{
  constexpr std::uint64_t NANOSECONDS_IN_A_SECOND = 1'000'000'000;
  return _endsAtNanoseconds / NANOSECONDS_IN_A_SECOND + (_endsAtNanoseconds % NANOSECONDS_IN_A_SECOND == 0 ? 0 : 1);
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ListServedIntents& _request) noexcept
{
  const auto& intents = _storage.Index().Intents();
  Encoding::ServedIntentsListed result{
    .forgottenThroughSeconds = _storage.Index().ForgottenThroughSeconds(), .intents = {}, .isLast = false};
  auto next = _request.after ? intents.upper_bound(*_request.after) : intents.begin();
  for (; next != intents.end() && result.intents.size() != Encoding::SERVICE_LIST_MAX; ++next)
  {
    // Ended by a second means that the whole of its end lies in it or before: the end is rounded up, as the mark is.
    if (EndSecondsOf(next->second.endsAtNanoseconds) <= _request.endedBySeconds)
    {
      result.intents.push_back({.intent = next->first, .endsAtNanoseconds = next->second.endsAtNanoseconds});
    }
  }
  result.isLast = next == intents.end();
  return Done<RuntimeToStoreAnswer>(std::move(result));
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, Encoding::ForgetIntents& _request) noexcept
{
  const auto committed = _storage.Commit(
    Encoding::StoreCommit{.entries = {Encoding::ForgetIntentsEntry{.forgottenThroughSeconds = _request.forgottenThroughSeconds,
                                                                   .intents = std::move(_request.intents),
                                                                   .values = std::move(_request.values)}}},
    {}, CommitOrigin::Own);
  return committed ? Done<RuntimeToStoreAnswer>(Encoding::IntentsForgotten{_storage.Index().ForgottenThroughSeconds()})
                   : NotDone<RuntimeToStoreAnswer>(OutcomeOf(committed.error().fault));
}

[[nodiscard]] RuntimeToStoreAnswer ForRuntime(ObjectStorage& _storage, const Encoding::ListObjects& _request) noexcept
{
  const auto& objects = _storage.Index().Objects();
  Encoding::ObjectsListed result;
  auto next = _request.after ? objects.upper_bound(*_request.after) : objects.begin();
  for (; next != objects.end() && result.objects.size() != Encoding::SERVICE_LIST_MAX; ++next)
  {
    if (next->second.creation.objectType == _request.objectType)
    {
      result.objects.push_back(next->first);
    }
  }
  result.isLast = next == objects.end();
  return Done<RuntimeToStoreAnswer>(std::move(result));
}

} // namespace

bool IsHere(const StoreIndex& _index, const Encoding::ReadItem& _wanted) noexcept
{
  return _index.FindItem(KindOf(_wanted.kind), _wanted.name) != nullptr;
}

BrokerToStoreAnswer AnswerBroker(ObjectStorage& _storage, StoreSync& _sync, Encoding::BrokerToStore& _request, ItemReading& _reading,
                                 std::uint64_t _nowNanoseconds) noexcept
{
  // What the other devices are to hear of. A kept value or a served intent is this device's alone.
  bool isForOthers = false;
  std::vector<Crypto::Hash256> written; // the writes among what the broker commits
  if (const auto* commit = std::get_if<Encoding::CommitEntries>(&_request))
  {
    for (const Encoding::CommitEntry& entry : commit->entries)
    {
      const auto* change = std::get_if<Encoding::CommitChange>(&entry);
      if (change != nullptr && !change->manifest.empty())
      {
        written.push_back(Crypto::HashOf(Crypto::HashKind::Change, change->change));
      }
    }
    isForOthers = std::ranges::any_of(commit->entries,
                                      [](const Encoding::CommitEntry& _entry) noexcept
                                      {
                                        return !std::holds_alternative<Encoding::CommitServedIntent>(_entry) &&
                                               !std::holds_alternative<Encoding::CommitKeptValue>(_entry) &&
                                               !std::holds_alternative<Encoding::ForgetKeptValue>(_entry);
                                      });
  }
  if (const auto* stated = std::get_if<Encoding::StateOrderHead>(&_request))
  {
    // The broker names the object's value: what was given up of it and above it is asked for again (ADR-130).
    _sync.Aging().NoteValue(stated->object, stated->head);
  }
  BrokerToStoreAnswer answer = WithChoice(_request,
                                          [&](auto& _one)
                                          {
                                            if constexpr (std::is_same_v<std::decay_t<decltype(_one)>, Encoding::ServeSync>)
                                            {
                                              return _sync.Serve(_one, _reading, _nowNanoseconds);
                                            }
                                            else if constexpr (std::is_same_v<std::decay_t<decltype(_one)>, Encoding::ReadEpoch> ||
                                                               std::is_same_v<std::decay_t<decltype(_one)>, Encoding::ReadForBackup>)
                                            {
                                              return ForBroker(_storage, _one, _reading);
                                            }
                                            else
                                            {
                                              if constexpr (std::is_same_v<std::decay_t<decltype(_one)>, Encoding::StateHeirs>)
                                              {
                                                _sync.NoteSelf(_one.self);
                                              }
                                              return ForBroker(_storage, _one);
                                            }
                                          });
  if (!written.empty() && answer.outcome == PCode::Outcome::Done)
  {
    // A version this device wrote is its object's value from today, and no later look has to find that out (ADR-130).
    _sync.Aging().NoteWritten(written);
  }
  if (isForOthers && answer.outcome == PCode::Outcome::Done)
  {
    _sync.NoteOwnCommit(_nowNanoseconds);
  }
  return answer;
}

RuntimeToStoreAnswer AnswerRuntime(ObjectStorage& _storage, StoreSync& _sync, Encoding::RuntimeToStore& _request, ItemReading& _reading,
                                   std::uint64_t _nowNanoseconds) noexcept
{
  if (const auto* read = std::get_if<Encoding::ReadItem>(&_request))
  {
    _sync.Keeping().NoteUse(read->object, _nowNanoseconds);
  }
  else if (const auto* keep = std::get_if<Encoding::KeepChunk>(&_request))
  {
    _sync.Keeping().NoteUse(keep->object, _nowNanoseconds);
  }
  return WithChoice(_request,
                    [&](auto& _one)
                    {
                      if constexpr (std::is_same_v<std::decay_t<decltype(_one)>, Encoding::ReadSyncState>)
                      {
                        return _sync.ReadState(_one);
                      }
                      else if constexpr (std::is_same_v<std::decay_t<decltype(_one)>, Encoding::StatePinned>)
                      {
                        _sync.Keeping().State(std::move(_one));
                        return Done<RuntimeToStoreAnswer>(Encoding::PinnedStated{});
                      }
                      else if constexpr (std::is_same_v<std::decay_t<decltype(_one)>, Encoding::ReadOfflineState>)
                      {
                        auto state = _sync.Keeping().StateOf(_one.task);
                        return state ? Done<RuntimeToStoreAnswer>(std::move(*state))
                                     : NotDone<RuntimeToStoreAnswer>(Say(PCode::Outcome::Rejected, ServiceDetail::NotHere));
                      }
                      else if constexpr (std::is_same_v<std::decay_t<decltype(_one)>, Encoding::ReadChanges> ||
                                         std::is_same_v<std::decay_t<decltype(_one)>, Encoding::ReadItem>)
                      {
                        return ForRuntime(_storage, _one, _reading);
                      }
                      else
                      {
                        return ForRuntime(_storage, _one);
                      }
                    });
}

} // namespace Neuron::ObjectStoreCore
