// Tests/BrokerCoreTests/StoreStandIn.h
//
// What the broker knows of an object store: it keeps what it is told in one step, refuses a commit whose number does not
// follow, and reads back what it holds. It outlives the machine that is switched off, and what it has taken is durable.
#pragma once

#include "Encoding/BackupReading.h"
#include "Encoding/AuditBatch.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/ServiceAnswer.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <algorithm>
#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCoreTests
{

class StoreStandIn
{
public:
  /// Holds what a fixture tool would have put there: this device's keys, the log, the certificates, the chains and the
  /// changes that created the objects.
  StoreStandIn(const Household& _household, std::size_t _self)
    : self(_household.devices[_self].name),
      events(_household.events)
  {
    for (std::size_t index = 0; index < DEVICE_COUNT; ++index)
    {
      chains[_household.devices[index].name] = _household.chains[index];
      credentials.push_back(_household.devices[index].certificate);
    }
    credentials.push_back(_household.released);
    creations.insert(_household.creations.begin(), _household.creations.end());
    brokerValues[Encoding::KEPT_DEVICE_KEYS] = *Encoding::WriteDeviceKeys(_household.KeysOf(_self));
  }

  [[nodiscard]] Encoding::BrokerToStoreAnswer Serve(const Encoding::BrokerToStore& _request)
  {
    return Serve(_request, std::make_index_sequence<std::variant_size_v<Encoding::BrokerToStore>>{});
  }

  [[nodiscard]] std::uint64_t Number() const
  {
    return chains.at(self).end.number;
  }

  /// Takes the record of an epoch, as sync brings one from another device.
  Hash256 TakeEpoch(const Bytes& _record)
  {
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::EpochRecord, _record);
    if (epochs.emplace(name, _record).second)
    {
      epochsOf[Encoding::ReadEpochRecord(_record)->head.object].push_back(name);
    }
    return name;
  }

  Hash256 self;
  std::vector<Encoding::SignedRecord> events;
  std::vector<Credential> credentials;
  std::map<Hash256, Household::Chain> chains;
  std::map<Hash256, Bytes> creations;
  std::map<Hash256, Bytes> brokerValues;
  std::map<Hash256, Bytes> runtimeValues;
  std::vector<Bytes> changes;
  std::vector<Bytes> manifests;
  std::map<Hash256, Bytes> chunks;               // that the broker sealed, by name
  std::map<Hash256, std::vector<Bytes>> writes;  // of each object, as they came; a test adds what other devices wrote
  std::map<Hash256, Hash256> statedHeads;        // by object, as the broker stated them
  std::optional<Crypto::Hash256> statedSelf;     // as the broker stated it last
  std::vector<Encoding::DeviceHeir> statedHeirs; // and these
  std::vector<Hash256> inheritedHeads;           // of each write that came with one
  std::map<Hash256, std::uint64_t> heldThrough;  // by device: how far its items are held, where that is not all of them
  /// By device: how far they are held where versions without content count, and the later versions that rests on.
  std::map<Hash256, std::pair<std::uint64_t, std::vector<Bytes>>> heldWithLater;
  std::vector<Encoding::ServedIntent> served;
  std::map<Hash256, Bytes> epochs;                     // the records, by name
  std::map<Hash256, std::vector<Hash256>> epochsOf;    // of each object, in the order they came
  std::map<std::pair<Hash256, Hash256>, Bytes> grants; // by epoch and key group
  std::size_t grantsToldCount = 0;                     // how often the broker said that it opened one
  bool refusesGrants = false;                          // says that it is busy, as while it is written anew
  std::vector<Encoding::DropKeyEvents> drops;          // as the broker asked for them, taken or not
  std::size_t commitCount = 0;
  /// What a storage node's store answers, in a test that has one (ADR-082).
  std::function<Encoding::BrokerToStoreAnswer(const Encoding::ServeNode&)> serveNode;
  /// What the store answers a device's backup that asks what it holds. Without it the store holds nothing to back up.
  std::function<Encoding::BackupAnswer(const Encoding::BackupQuestion&)> readForBackup;
  std::size_t backupQuestionCount = 0;
  /// What the next commit that takes a number is answered instead of being taken.
  std::optional<Encoding::BrokerToStoreAnswer> refusal;
  /// The next commit that keeps the broker's value of this name is not taken.
  std::optional<Hash256> refusedKeptValue;
  /// It takes no credentials, as a store without room.
  bool isFullOfCredentials = false;
  /// It keeps nothing of where the audit log stands, as a store without room.
  bool keepsNoAuditMark = false;
  std::optional<Encoding::BrokerToStoreAnswer> refusalOfKeyEvents; // of the next commit that holds a key event
  /// What another device's store asked is answered so.
  Encoding::SyncServed syncAnswer;
  std::vector<Encoding::ServeSync> syncsServed;
  bool isSlowToServe = false;  // what another device's store asked is answered only once this is false again
  bool isSlowToCommit = false; // and so is a commit
  /// The event at this place is dropped once the key events were read from for the first time after this was set.
  std::optional<std::size_t> droppedAfterFirstRead;
  mutable std::size_t keyEventReadCount = 0;
  bool isBroken = false; // a commit was not one that the real store takes

private:
  using StoreAnswer = Encoding::BrokerToStoreAnswer;
  static constexpr std::size_t PAGE = 2; // small, so that every list takes several

  // std::visit may throw, and the simulated process that asks may not.
  template <std::size_t... Kinds>
  [[nodiscard]] StoreAnswer Serve(const Encoding::BrokerToStore& _request, std::index_sequence<Kinds...> /*_kinds*/)
  {
    StoreAnswer answer;
    const auto serve = [this, &answer](const auto* _asked)
    {
      if (_asked != nullptr)
      {
        answer = this->Answer(*_asked);
      }
    };
    (serve(std::get_if<Kinds>(&_request)), ...);
    return answer;
  }

  template <class Result> [[nodiscard]] static StoreAnswer Done(Result _result)
  {
    return {.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(_result)};
  }
  [[nodiscard]] static Hash256 NameOf(const Encoding::SignedRecord& _event)
  {
    return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
  }
  [[nodiscard]] static StoreAnswer Rejected(Encoding::ServiceDetail _detail)
  {
    return {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(_detail), .results = {}};
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::CommitEntries& _commit)
  {
    std::optional<std::pair<Encoding::ChainPlace, Encoding::LinkedItem>> link;
    std::optional<Bytes> signatures;
    std::map<Hash256, Bytes> signaturesOver; // each by what it signs, as the real store keeps them
    for (const Encoding::CommitEntry& entry : _commit.entries)
    {
      if (const auto* record = std::get_if<Encoding::CommitSignatures>(&entry))
      {
        if (const auto read = Encoding::ReadSignatureRecord(record->signatures))
        {
          signaturesOver[read->subject] = record->signatures;
        }
      }
    }
    for (const Encoding::CommitEntry& entry : _commit.entries)
    {
      if (const auto* change = std::get_if<Encoding::CommitChange>(&entry))
      {
        link = std::pair{
          Encoding::ReadChange(change->change)->place,
          Encoding::LinkedItem{.kind = Encoding::LinkKind::Change, .name = Crypto::HashOf(Crypto::HashKind::Change, change->change)}};
      }
      else if (const auto* sent = std::get_if<Encoding::CommitLink>(&entry))
      {
        isBroken = isBroken || sent->device != self;
        link = std::pair{Encoding::ChainPlace{.number = sent->entry.number, .previous = sent->entry.previous},
                         Encoding::LinkedItem{.kind = sent->entry.kind, .name = sent->entry.item}};
      }
      else if (const auto* signedLink = std::get_if<Encoding::CommitSignatures>(&entry))
      {
        signatures = signedLink->signatures;
      }
      else if (const auto* event = std::get_if<Encoding::CommitKeyEvent>(&entry))
      {
        // A suspension is an item of its signer's chain, at the place it states. No other key event is.
        const auto read = Encoding::ReadKeyEvent(event->event);
        isBroken = isBroken || !read;
        if (const auto* suspension = read ? std::get_if<Encoding::SuspendDevice>(&read->body) : nullptr)
        {
          isBroken = isBroken || suspension->signer.device != self;
          link = std::pair{suspension->place, Encoding::LinkedItem{.kind = Encoding::LinkKind::KeyEvent,
                                                                   .name = Crypto::HashOf(Crypto::HashKind::KeyEvent, event->event)}};
        }
      }
      else if (const auto* key = std::get_if<Encoding::CommitKeyRecord>(&entry))
      {
        if (key->kind == Encoding::KeyRecordKind::Epoch)
        {
          const auto record = Encoding::ReadEpochRecord(key->record);
          isBroken = isBroken || !record || record->head.signer.device != self;
          link = std::pair{record ? record->head.place : Encoding::ChainPlace{},
                           Encoding::LinkedItem{.kind = Encoding::LinkKind::EpochRecord,
                                                .name = Crypto::HashOf(Crypto::HashKind::EpochRecord, key->record)}};
        }
        else
        {
          const auto grant = Encoding::ReadKeyGrant(key->record);
          isBroken = isBroken || !grant || grant->head.signer.device != self || !epochs.contains(grant->head.epoch);
          link = std::pair{
            grant ? grant->head.place : Encoding::ChainPlace{},
            Encoding::LinkedItem{.kind = Encoding::LinkKind::KeyGrant, .name = Crypto::HashOf(Crypto::HashKind::KeyGrant, key->record)}};
        }
      }
    }
    if (const auto* drop = std::get_if<Encoding::DropKeyEvents>(&_commit.entries.front()))
    {
      // As the real store does: nothing goes before what made it spent is here.
      drops.push_back(*drop);
      isBroken = isBroken || _commit.entries.size() != 1;
      const auto holds = [this](const Hash256& _name)
      { return std::ranges::any_of(events, [&_name](const Encoding::SignedRecord& _event) { return NameOf(_event) == _name; }); };
      if (!std::ranges::all_of(drop->after, holds))
      {
        return Rejected(Encoding::ServiceDetail::NotHere);
      }
      std::erase_if(events,
                    [drop](const Encoding::SignedRecord& _event) { return std::ranges::binary_search(drop->names, NameOf(_event)); });
      ++commitCount;
      return Done(Encoding::EntriesCommitted{});
    }
    if (keepsNoAuditMark && std::ranges::any_of(_commit.entries,
                                                [](const Encoding::CommitEntry& _entry)
                                                {
                                                  const auto* value = std::get_if<Encoding::CommitKeptValue>(&_entry);
                                                  return value != nullptr && value->value.name == Encoding::KEPT_AUDIT_MARK;
                                                }))
    {
      return {
        .outcome = PCode::Outcome::NotCommitted, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::NoRoom), .results = {}};
    }
    const bool keepsRefused = refusedKeptValue && std::ranges::any_of(_commit.entries,
                                                                      [this](const Encoding::CommitEntry& _entry)
                                                                      {
                                                                        const auto* kept = std::get_if<Encoding::CommitKeptValue>(&_entry);
                                                                        return kept != nullptr && kept->value.name == *refusedKeptValue;
                                                                      });
    if (keepsRefused)
    {
      refusedKeptValue.reset();
      return {.outcome = PCode::Outcome::NotCommitted, .detail = 0, .results = {}};
    }
    if (isFullOfCredentials && std::holds_alternative<Encoding::CommitCredentials>(_commit.entries.front()))
    {
      return {
        .outcome = PCode::Outcome::NotCommitted, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::NoRoom), .results = {}};
    }
    Household::Chain& chain = chains.at(self);
    if (auto refused = link ? std::exchange(refusal, std::nullopt) : std::nullopt; refused)
    {
      return std::move(*refused);
    }
    for (const Encoding::CommitEntry& entry : _commit.entries)
    {
      const auto* change = std::get_if<Encoding::CommitChange>(&entry);
      if (auto refused = change != nullptr ? RefusalOf(*change) : std::nullopt; refused)
      {
        return std::move(*refused);
      }
    }
    const bool holdsKeyEvent = std::ranges::any_of(_commit.entries, [](const Encoding::CommitEntry& _entry)
                                                   { return std::holds_alternative<Encoding::CommitKeyEvent>(_entry); });
    if (auto refused = holdsKeyEvent ? std::exchange(refusalOfKeyEvents, std::nullopt) : std::nullopt; refused)
    {
      return std::move(*refused);
    }
    if (link && (link->first.number != chain.end.number + 1 || link->first.previous != chain.end.hash))
    {
      isBroken = true;
      return Rejected(Encoding::ServiceDetail::ChainMoved);
    }
    if (link)
    {
      chain.items.push_back(link->second);
      chain.end = {.number = link->first.number, .hash = Encoding::LinkOf(self, link->first, link->second.kind, link->second.name)};
      const auto read = signatures ? Encoding::ReadSignatureRecord(*signatures) : std::unexpected(Encoding::EncodingFault::Truncated);
      isBroken = isBroken || !read || read->subject != chain.end.hash;
      chain.signatures = signatures.value_or(Bytes{});
    }
    for (const Encoding::CommitEntry& entry : _commit.entries)
    {
      Keep(entry);
      if (const auto* event = std::get_if<Encoding::CommitKeyEvent>(&entry))
      {
        // As the real store does: no key event without signatures beside it.
        isBroken = isBroken || !signatures;
        if (std::ranges::none_of(events, [event](const Encoding::SignedRecord& _held) { return _held.record == event->event; }))
        {
          const auto own = signaturesOver.find(Crypto::HashOf(Crypto::HashKind::KeyEvent, event->event));
          events.push_back(
            {.record = event->event, .signatures = own != signaturesOver.end() ? own->second : signatures.value_or(Bytes{})});
        }
      }
    }
    ++commitCount;
    return Done(Encoding::EntriesCommitted{});
  }

  void Keep(const Encoding::CommitEntry& _entry)
  {
    if (const auto* change = std::get_if<Encoding::CommitChange>(&_entry))
    {
      changes.push_back(change->change);
      manifests.push_back(change->manifest);
      const auto read = Encoding::ReadChange(change->change);
      if (const auto* write = read ? std::get_if<Encoding::WriteObject>(&read->body) : nullptr)
      {
        writes[write->object].push_back(change->change);
      }
      if (read && std::holds_alternative<Encoding::CreateObject>(read->body))
      {
        creations[Crypto::HashOf(Crypto::HashKind::Change, change->change)] = change->change;
      }
      if (change->inheritedHead)
      {
        inheritedHeads.push_back(*change->inheritedHead);
      }
    }
    else if (const auto* intent = std::get_if<Encoding::CommitServedIntent>(&_entry))
    {
      served.push_back(intent->served);
    }
    else if (const auto* value = std::get_if<Encoding::CommitKeptValue>(&_entry))
    {
      auto& values = value->owner == Encoding::KeptValueOwner::Broker ? brokerValues : runtimeValues;
      values[value->value.name] = value->value.bytes;
      // A machine that has become a device: from now on this is that device's store.
      const auto keys = value->value.name == Encoding::KEPT_DEVICE_KEYS ? Encoding::ReadDeviceKeys(value->value.bytes)
                                                                        : std::unexpected(Encoding::EncodingFault::Truncated);
      if (keys && keys->device != self)
      {
        self = keys->device;
        chains.try_emplace(self);
      }
    }
    else if (const auto* forgotten = std::get_if<Encoding::ForgetKeptValue>(&_entry))
    {
      brokerValues.erase(forgotten->name);
    }
    else if (const auto* key = std::get_if<Encoding::CommitKeyRecord>(&_entry))
    {
      if (key->kind == Encoding::KeyRecordKind::Epoch)
      {
        static_cast<void>(TakeEpoch(key->record));
      }
      else if (const auto grant = Encoding::ReadKeyGrant(key->record))
      {
        grants[{grant->head.epoch, grant->reader.keyGroup}] = key->record;
      }
    }
    else if (const auto* added = std::get_if<Encoding::CommitCredentials>(&_entry))
    {
      const auto read = Encoding::ReadCredentials(added->credentials);
      isBroken = isBroken || !read;
      if (read)
      {
        credentials.insert(credentials.end(), read->items.begin(), read->items.end());
      }
    }
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadKeyEvents& _asked) const
  {
    // A spent event that was dropped is gone from then on, and what came after it has moved up.
    const bool isDropped = droppedAfterFirstRead && keyEventReadCount > 0 && *droppedAfterFirstRead < events.size();
    ++keyEventReadCount;
    const std::size_t count = events.size() - (isDropped ? 1 : 0);
    Encoding::KeyEventsRead page;
    for (std::size_t index = _asked.start; index < count && page.events.size() < PAGE; ++index)
    {
      page.events.push_back(events[isDropped && index >= *droppedAfterFirstRead ? index + 1 : index]);
    }
    page.isLast = _asked.start + page.events.size() >= count;
    return Done(std::move(page));
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadStoredCredentials& _asked) const
  {
    std::vector<Credential> items;
    std::uint64_t next = _asked.start;
    for (; next < credentials.size() && items.size() < PAGE; ++next)
    {
      items.push_back(credentials[next]);
    }
    return Done(Encoding::StoredCredentialsRead{.credentials = *Encoding::WriteCredentials(Household::Together(std::move(items))),
                                                .next = next,
                                                .isLast = next >= credentials.size()});
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadChain& _asked) const
  {
    // A device that this store holds nothing of has an empty chain here.
    static const Household::Chain NOTHING;
    const auto held = chains.find(_asked.device);
    const Household::Chain& chain = held != chains.end() ? held->second : NOTHING;
    Encoding::ChainRead page;
    const std::span<const Encoding::LinkedItem> items(chain.items);
    page.stretch.start = *Encoding::FollowChain(_asked.device, {}, items.first(_asked.after));
    const auto rest = items.subspan(_asked.after);
    const auto taken = rest.first(std::min(PAGE, rest.size()));
    page.stretch.items.assign(taken.begin(), taken.end());
    page.isLast = taken.size() == rest.size();
    if (!chain.signatures.empty())
    {
      page.signatures = Only(chain.signatures);
    }
    return Done(std::move(page));
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadKeptValue& _asked) const
  {
    const auto value = brokerValues.find(_asked.name);
    Encoding::KeptValueRead read;
    if (value != brokerValues.end())
    {
      read.bytes = value->second;
    }
    return Done(std::move(read));
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ListKeptValues&)
  {
    isBroken = true; // the broker knows its values by name
    return Rejected(Encoding::ServiceDetail::NotHere);
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ServeSync& _asked)
  {
    syncsServed.push_back(_asked);
    return Done(syncAnswer);
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::KeepKeyGrant& _asked)
  {
    const auto grant = Encoding::ReadKeyGrant(_asked.grant);
    if (!grant || !epochs.contains(grant->head.epoch))
    {
      isBroken = true; // the broker keeps a grant it has opened, of an epoch it has read here
      return Rejected(Encoding::ServiceDetail::NotHere);
    }
    ++grantsToldCount;
    if (refusesGrants)
    {
      return {.outcome = PCode::Outcome::Busy, .detail = 0, .results = std::nullopt};
    }
    grants[{grant->head.epoch, grant->reader.keyGroup}] = _asked.grant;
    return Done(Encoding::KeyGrantKept{});
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::KeepLogChunk& _asked)
  {
    chunks[Crypto::HashOf(Crypto::HashKind::Chunk, _asked.chunk)] = _asked.chunk;
    return Done(Encoding::LogChunkKept{});
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ListEpochs& _asked) const
  {
    Encoding::EpochsListed listed{.epochs = {}, .isLast = true};
    if (const auto held = epochsOf.find(_asked.object); held != epochsOf.end())
    {
      listed.epochs.assign(held->second.rbegin(), held->second.rend());
      listed.epochs.erase(listed.epochs.begin(),
                          listed.epochs.begin() + static_cast<std::ptrdiff_t>(std::min<std::uint64_t>(_asked.start, listed.epochs.size())));
    }
    return Done(std::move(listed));
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ListEpochsWithoutGrant& _asked) const
  {
    // Two at a time, so that a test with three epochs sees more than one part.
    Encoding::EpochsWithoutGrantListed listed{.epochs = {}, .through = _asked.after, .isLast = true};
    for (auto next = epochs.upper_bound(_asked.after); next != epochs.end(); ++next)
    {
      if (listed.epochs.size() == 2)
      {
        listed.isLast = false;
        break;
      }
      const auto record = Encoding::ReadEpochRecord(next->second);
      // It holds one grant for a group, the last. One that another device signed does not count for the asker.
      const auto held = grants.find({next->first, _asked.keyGroup});
      const auto grant = held != grants.end() ? Encoding::ReadKeyGrant(held->second) : std::unexpected(Encoding::EncodingFault::Truncated);
      if (record && !(grant && grant->head.signer.device == _asked.signedBy))
      {
        listed.epochs.push_back({.object = record->head.object, .epoch = next->first});
      }
      listed.through = next->first;
    }
    return Done(std::move(listed));
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadEpoch& _asked) const
  {
    const auto record = epochs.find(_asked.epoch);
    if (record == epochs.end())
    {
      return Rejected(Encoding::ServiceDetail::NotHere);
    }
    const auto grant = grants.find({_asked.epoch, _asked.keyGroup});
    return Done(Encoding::EpochRead{.record = record->second, .grant = grant == grants.end() ? Bytes{} : grant->second});
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadWrites& _asked) const
  {
    const auto held = writes.find(_asked.object);
    if (held == writes.end() && !creations.contains(_asked.object))
    {
      return Rejected(Encoding::ServiceDetail::NotHere);
    }
    Encoding::WritesRead read;
    read.count = held == writes.end() ? 0 : held->second.size();
    std::size_t next = static_cast<std::size_t>(std::min<std::uint64_t>(_asked.start, read.count));
    for (; next != read.count && read.changes.size() != PAGE; ++next)
    {
      read.changes.push_back(held->second[next]);
    }
    read.isLast = next == read.count;
    return Done(std::move(read));
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadHeldThrough& _asked) const
  {
    Encoding::HeldThroughRead read;
    const auto chain = chains.find(_asked.device);
    const auto limit = heldThrough.find(_asked.device);
    std::uint64_t last = chain == chains.end() ? 0 : std::min<std::uint64_t>(_asked.upTo, chain->second.items.size());
    last = limit == heldThrough.end() ? last : std::min(last, limit->second);
    Hash256 previous{};
    for (std::uint64_t number = 1; number <= last; ++number)
    {
      const Encoding::LinkedItem& item = chain->second.items[number - 1];
      previous = Encoding::LinkOf(_asked.device, {.number = number, .previous = previous}, item.kind, item.name);
      read.through = {.number = number, .hash = previous};
    }
    // With versions without content: the second place, and the later versions it rests on.
    read.throughWithLater = read.through;
    if (const auto more = heldWithLater.find(_asked.device); more != heldWithLater.end())
    {
      for (std::uint64_t number = last + 1; number <= std::min<std::uint64_t>(more->second.first, chain->second.items.size()); ++number)
      {
        const Encoding::LinkedItem& item = chain->second.items[number - 1];
        previous = Encoding::LinkOf(_asked.device, {.number = number, .previous = previous}, item.kind, item.name);
        read.throughWithLater = {.number = number, .hash = previous};
      }
      read.later = more->second.second;
    }
    return Done(read);
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::StateOrderHead& _asked)
  {
    statedHeads[_asked.object] = _asked.head;
    return Done(Encoding::OrderHeadStated{});
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ServeNode& _asked)
  {
    // A test that plays a storage node says what its store answers.
    return serveNode ? serveNode(_asked)
                     : StoreAnswer{
                         .outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(PCode::Detail::BadValue), .results = {}};
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadForBackup& _asked)
  {
    const auto question = Encoding::ReadBackupQuestion(_asked.question);
    if (!question)
    {
      return Rejected(Encoding::ServiceDetail::None);
    }
    ++backupQuestionCount;
    Encoding::BackupPart nothing;
    nothing.next.section = Encoding::BackupSection::End;
    nothing.isLast = true;
    auto answer = Encoding::WriteBackupAnswer(readForBackup ? readForBackup(*question) : Encoding::BackupAnswer{nothing});
    return answer ? Done(Encoding::BackupRead{std::move(*answer)}) : Rejected(Encoding::ServiceDetail::None);
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::StateHeirs& _asked)
  {
    statedSelf = _asked.self;
    statedHeirs = _asked.heirs;
    return Done(Encoding::HeirsStated{});
  }

  /// What the real store refuses of a write to an object that another device was to decide (ADR-077).
  [[nodiscard]] std::optional<StoreAnswer> RefusalOf(const Encoding::CommitChange& _entry) const
  {
    const auto change = Encoding::ReadChange(_entry.change);
    const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
    const auto creation = write != nullptr ? creations.find(write->object) : creations.end();
    const auto created =
      creation != creations.end() ? Encoding::ReadChange(creation->second) : std::unexpected(Encoding::EncodingFault::Truncated);
    const auto* object = created ? std::get_if<Encoding::CreateObject>(&created->body) : nullptr;
    const auto* decided = object != nullptr ? std::get_if<Encoding::DecidedByOneDevice>(&object->mode) : nullptr;
    if (decided == nullptr || decided->device == self)
    {
      return std::nullopt;
    }
    if (!_entry.inheritedHead)
    {
      return Rejected(Encoding::ServiceDetail::NotDecidedHere);
    }
    if (write->follows != std::vector{*_entry.inheritedHead})
    {
      return StoreAnswer{.outcome = PCode::Outcome::Conflict,
                         .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::HeadsMoved),
                         .results = Encoding::EntriesCommitted{}};
    }
    return std::nullopt;
  }

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadCreation& _asked) const
  {
    const auto creation = creations.find(_asked.object);
    return creation == creations.end() ? Rejected(Encoding::ServiceDetail::NotHere) : Done(Encoding::CreationRead{creation->second});
  }
};

} // namespace Neuron::BrokerCoreTests
