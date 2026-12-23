// Tests/BrokerCoreTests/StoreStandIn.h
//
// What the broker knows of an object store: it keeps what it is told in one step, refuses a commit whose number does not
// follow, and reads back what it holds. It outlives the machine that is switched off, and what it has taken is durable.
#pragma once

#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/Change.h"
#include "Encoding/Credentials.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/ServiceAnswer.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <algorithm>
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
  std::vector<Encoding::ServedIntent> served;
  std::map<Hash256, Bytes> epochs;                     // the records, by name
  std::map<Hash256, std::vector<Hash256>> epochsOf;    // of each object, in the order they came
  std::map<std::pair<Hash256, Hash256>, Bytes> grants; // by epoch and key group
  std::vector<Encoding::DropKeyEvents> drops;          // as the broker asked for them, taken or not
  std::size_t commitCount = 0;
  /// What the next commit that takes a number is answered instead of being taken.
  std::optional<Encoding::BrokerToStoreAnswer> refusal;
  /// It takes no credentials, as a store without room.
  bool isFullOfCredentials = false;
  std::optional<Encoding::BrokerToStoreAnswer> refusalOfKeyEvents; // of the next commit that holds a key event
  /// What another device's store asked is answered so.
  Encoding::SyncServed syncAnswer;
  std::vector<Encoding::ServeSync> syncsServed;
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
    std::optional<std::pair<Encoding::ChainPlace, Hash256>> link;
    std::optional<Bytes> signatures;
    for (const Encoding::CommitEntry& entry : _commit.entries)
    {
      if (const auto* change = std::get_if<Encoding::CommitChange>(&entry))
      {
        link = {Encoding::ReadChange(change->change)->place, Crypto::HashOf(Crypto::HashKind::Change, change->change)};
      }
      else if (const auto* sent = std::get_if<Encoding::CommitLink>(&entry))
      {
        isBroken = isBroken || sent->device != self;
        link = {{.number = sent->entry.number, .previous = sent->entry.previous}, sent->entry.item};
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
          link = {suspension->place, Crypto::HashOf(Crypto::HashKind::KeyEvent, event->event)};
        }
      }
      else if (const auto* key = std::get_if<Encoding::CommitKeyRecord>(&entry))
      {
        if (key->kind == Encoding::KeyRecordKind::Epoch)
        {
          const auto record = Encoding::ReadEpochRecord(key->record);
          isBroken = isBroken || !record || record->head.signer.device != self;
          link = {record ? record->head.place : Encoding::ChainPlace{}, Crypto::HashOf(Crypto::HashKind::EpochRecord, key->record)};
        }
        else
        {
          const auto grant = Encoding::ReadKeyGrant(key->record);
          isBroken = isBroken || !grant || grant->head.signer.device != self || !epochs.contains(grant->head.epoch);
          link = {grant ? grant->head.place : Encoding::ChainPlace{}, Crypto::HashOf(Crypto::HashKind::KeyGrant, key->record)};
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
      chain.end = {.number = link->first.number, .hash = Encoding::LinkOf(self, link->first, link->second)};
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
          events.push_back({.record = event->event, .signatures = signatures.value_or(Bytes{})});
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
    }
    else if (const auto* intent = std::get_if<Encoding::CommitServedIntent>(&_entry))
    {
      served.push_back(intent->served);
    }
    else if (const auto* value = std::get_if<Encoding::CommitKeptValue>(&_entry))
    {
      auto& values = value->owner == Encoding::KeptValueOwner::Broker ? brokerValues : runtimeValues;
      values[value->value.name] = value->value.bytes;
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
    Encoding::KeyEventsRead page;
    for (std::size_t index = _asked.start; index < events.size() && page.events.size() < PAGE; ++index)
    {
      page.events.push_back(events[index]);
    }
    page.isLast = _asked.start + page.events.size() >= events.size();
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
    const auto held = chains.find(_asked.device);
    const Household::Chain chain = held == chains.end() ? Household::Chain{} : held->second; // one that signed nothing
    Encoding::ChainRead page;
    const std::span<const Hash256> items(chain.items);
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
    grants[{grant->head.epoch, grant->reader.keyGroup}] = _asked.grant;
    return Done(Encoding::KeyGrantKept{});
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

  [[nodiscard]] StoreAnswer Answer(const Encoding::ReadCreation& _asked) const
  {
    const auto creation = creations.find(_asked.object);
    return creation == creations.end() ? Rejected(Encoding::ServiceDetail::NotHere) : Done(Encoding::CreationRead{creation->second});
  }
};

} // namespace Neuron::BrokerCoreTests
