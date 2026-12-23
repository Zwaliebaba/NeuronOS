// Tests/RulesTests/LogWorld.h
//
// What the tests of the rules build their logs from: made-up hashes, one function per kind of key event, and a
// household of three devices. A hash here is a small number written into 32 bytes, so that a test can say which of
// two is the lower.
//
// A test says what an event's signer had seen, and the world writes the event's lists from that the way a device
// would (ADR-033): what its authority rests on, what else it had seen, and for a removal, a lift or an acceptance
// which of the suspensions it had seen it keeps or reaches.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/Admission.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLists.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::RulesTests
{

/// A made-up hash. Of two, the one made from the lower number is the lower. Zero is kept for "none".
[[nodiscard]] inline Crypto::Hash256 Id(std::uint32_t _number) noexcept
{
  Crypto::Hash256 id{};
  id[0] = static_cast<std::uint8_t>((_number >> 16u) & 0xFFu);
  id[1] = static_cast<std::uint8_t>((_number >> 8u) & 0xFFu);
  id[2] = static_cast<std::uint8_t>(_number & 0xFFu);
  return id;
}

/// The hash of the item numbered `_number` on the chain of the device with this tag. A branch other than 0 is a fork.
[[nodiscard]] inline Crypto::Hash256 ItemHash(std::uint32_t _deviceTag, std::uint64_t _number, std::uint32_t _branch = 0) noexcept
{
  return Id(0x100000u + _deviceTag * 0x1000u + _branch * 0x100u + static_cast<std::uint32_t>(_number));
}

[[nodiscard]] inline Rules::ChainLink LinkAt(std::uint32_t _deviceTag, std::uint64_t _number, std::uint32_t _branch = 0) noexcept
{
  if (_number == 0)
  {
    return Rules::ChainLink{};
  }
  return Rules::ChainLink{_number, ItemHash(_deviceTag, _number, _branch)};
}

/// A chain of `_count` items with no fork.
[[nodiscard]] inline std::vector<Rules::ChainItem> ChainOf(std::uint32_t _deviceTag, std::uint64_t _count)
{
  std::vector<Rules::ChainItem> chain;
  for (std::uint64_t number = 1; number <= _count; ++number)
  {
    chain.push_back(
      Rules::ChainItem{number, ItemHash(_deviceTag, number), number == 1 ? Crypto::Hash256{} : ItemHash(_deviceTag, number - 1)});
  }
  return chain;
}

/// Adds a second branch to a chain: items `_fromNumber` to `_toNumber`, which leave the first branch below `_fromNumber`.
inline void AddBranch(std::vector<Rules::ChainItem>& _chain, std::uint32_t _deviceTag, std::uint64_t _fromNumber, std::uint64_t _toNumber)
{
  for (std::uint64_t number = _fromNumber; number <= _toNumber; ++number)
  {
    Crypto::Hash256 previous{};
    if (number > 1)
    {
      previous = number == _fromNumber ? ItemHash(_deviceTag, number - 1) : ItemHash(_deviceTag, number - 1, 1);
    }
    _chain.push_back(Rules::ChainItem{number, ItemHash(_deviceTag, number, 1), previous});
  }
}

/// An event and its lists, which the event itself only points at.
struct Draft
{
  Rules::KeyEvent event;
  std::vector<Crypto::Hash256> restsOn;
  std::vector<Crypto::Hash256> hadSeen;
  std::vector<Crypto::Hash256> keeps;
  std::vector<Rules::SuspensionReach> reaches;
  /// The earlier drafts its signer had seen, by place, for the events that had seen this one and all it had seen.
  std::vector<std::size_t> sees;
};

[[nodiscard]] inline Rules::KeyEvent MakeEvent(const Crypto::Hash256& _id, Rules::KeyEventKind _kind,
                                               const Crypto::Hash256& _signer) noexcept
{
  Rules::KeyEvent event;
  event.id = _id;
  event.kind = _kind;
  event.signer = _signer;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeInception(const Crypto::Hash256& _id, const Crypto::Hash256& _firstKey,
                                                   const Crypto::Hash256& _secondKey, const Crypto::Hash256& _commitment) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::Inception, Crypto::Hash256{});
  event.rootKeys = {_firstKey, _secondKey};
  event.fallbackCommitment = _commitment;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeAddDevice(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey, Rules::DeviceRole _role,
                                                   bool _isInteractive) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::AddDevice, _rootKey);
  event.role = _role;
  event.isInteractive = _isInteractive;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeSuspend(const Crypto::Hash256& _id, const Crypto::Hash256& _byDevice,
                                                 const Crypto::Hash256& _device, const Rules::ChainLink& _cut) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::Suspend, _byDevice);
  event.subject = _device;
  event.link = _cut;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeLift(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey, const Crypto::Hash256& _device,
                                              Rules::LiftAccepts _accepts, const Rules::ChainLink& _upTo = {}) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::Lift, _rootKey);
  event.subject = _device;
  event.accepts = _accepts;
  event.link = _upTo;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeRemove(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey, const Crypto::Hash256& _device,
                                                const Rules::ChainLink& _cut) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::Remove, _rootKey);
  event.subject = _device;
  event.link = _cut;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeRemoveWithHeir(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey,
                                                        const Crypto::Hash256& _device, const Rules::ChainLink& _cut,
                                                        const Crypto::Hash256& _heir, const Rules::ChainLink& _start) noexcept
{
  Rules::KeyEvent event = MakeRemove(_id, _rootKey, _device, _cut);
  event.namesHeir = true;
  event.heir = _heir;
  event.heirStart = _start;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeNameHeir(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey,
                                                  const Crypto::Hash256& _device, const Crypto::Hash256& _heir,
                                                  const Rules::ChainLink& _start) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::NameHeir, _rootKey);
  event.subject = _device;
  event.namesHeir = true;
  event.heir = _heir;
  event.heirStart = _start;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeReplaceRootKey(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey,
                                                        const Crypto::Hash256& _removedKey, const Crypto::Hash256& _addedKey) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::ReplaceRootKey, _rootKey);
  event.subject = _removedKey;
  event.addedKey = _addedKey;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeSwitch(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey,
                                                const Crypto::Hash256& _fallbackKey, const Crypto::Hash256& _firstKey,
                                                const Crypto::Hash256& _secondKey, const Crypto::Hash256& _commitment) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::Switch, _rootKey);
  event.fallbackKey = _fallbackKey;
  event.rootKeys = {_firstKey, _secondKey};
  event.fallbackCommitment = _commitment;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeAcceptHeld(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey,
                                                    const Crypto::Hash256& _device, const Rules::ChainLink& _upTo) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::AcceptHeld, _rootKey);
  event.subject = _device;
  event.link = _upTo;
  return event;
}

[[nodiscard]] inline Rules::KeyEvent MakeLowerTimeFloor(const Crypto::Hash256& _id, const Crypto::Hash256& _rootKey,
                                                        std::uint64_t _timeSeconds) noexcept
{
  Rules::KeyEvent event = MakeEvent(_id, Rules::KeyEventKind::LowerTimeFloor, _rootKey);
  event.timeSeconds = _timeSeconds;
  return event;
}

// The household every test starts from. The root keys, the fallback key and three devices, named by the events that
// added them: a laptop that is a home device, a phone that is a cache device, and a node, which is headless.
inline const Crypto::Hash256 FIRST_KEY = Id(1);
inline const Crypto::Hash256 SECOND_KEY = Id(2);
inline const Crypto::Hash256 THIRD_KEY = Id(3);
inline const Crypto::Hash256 FOURTH_KEY = Id(4);
inline const Crypto::Hash256 FIFTH_KEY = Id(5);
inline const Crypto::Hash256 FALLBACK_KEY = Id(8);
inline const Crypto::Hash256 NEXT_FALLBACK_KEY = Id(9);
inline const Crypto::Hash256 INCEPTION = Id(10);
inline const Crypto::Hash256 LAPTOP = Id(11);
inline const Crypto::Hash256 PHONE = Id(12);
inline const Crypto::Hash256 NODE = Id(13);
inline constexpr std::uint32_t LAPTOP_TAG = 1;
inline constexpr std::uint32_t PHONE_TAG = 2;
inline constexpr std::uint32_t NODE_TAG = 3;

/// A log under construction.
struct World
{
  std::vector<Draft> drafts;
  /// A device rests an event on what made its key a root key as the device judges what it has seen. With this set,
  /// an event rests on every event that says it made the key one, void or not, which only a made-up event does.
  bool restsOnEveryMaker = false;

  /// Adds an event whose signer had seen `_seen` and everything those had seen, and gives back its id. A hash in
  /// `_seen` that names no event here is passed on as a name of something that is not held.
  Crypto::Hash256 Add(const Rules::KeyEvent& _event, const std::vector<Crypto::Hash256>& _seen)
  {
    std::vector<std::uint8_t> isSeen(drafts.size(), 0);
    std::vector<Crypto::Hash256> unknown;
    for (const Crypto::Hash256& id : _seen)
    {
      const std::size_t place = PlaceOf(id);
      if (place == drafts.size())
      {
        unknown.push_back(id);
      }
      else
      {
        isSeen[place] = 1;
      }
    }
    // The drafts are in the order they were added, so going down once closes the set.
    for (std::size_t place = drafts.size(); place-- > 0;)
    {
      if (isSeen[place] != 0)
      {
        for (const std::size_t below : drafts[place].sees)
        {
          isSeen[below] = 1;
        }
      }
    }
    return AddSeeing(_event, isSeen, unknown);
  }

  /// Adds an event whose signer names exactly `_names` and nothing those had seen: what ADR-033 lets a signer do.
  Crypto::Hash256 AddNaming(const Rules::KeyEvent& _event, const std::vector<Crypto::Hash256>& _names)
  {
    std::vector<std::uint8_t> isSeen(drafts.size(), 0);
    std::vector<Crypto::Hash256> unknown;
    for (const Crypto::Hash256& id : _names)
    {
      const std::size_t place = PlaceOf(id);
      if (place == drafts.size())
      {
        unknown.push_back(id);
      }
      else
      {
        isSeen[place] = 1;
      }
    }
    return AddSeeing(_event, isSeen, unknown);
  }

  /// Adds an event that had seen everything there is so far.
  Crypto::Hash256 AddAfterAll(const Rules::KeyEvent& _event)
  {
    return AddSeeing(_event, std::vector<std::uint8_t>(drafts.size(), 1), {});
  }

  [[nodiscard]] std::vector<Rules::KeyEvent> Events() const
  {
    std::vector<Rules::KeyEvent> events;
    events.reserve(drafts.size());
    for (const Draft& draft : drafts)
    {
      events.push_back(draft.event);
      events.back().restsOn = std::span<const Crypto::Hash256>(draft.restsOn);
      events.back().hadSeen = std::span<const Crypto::Hash256>(draft.hadSeen);
      events.back().keeps = std::span<const Crypto::Hash256>(draft.keeps);
      events.back().reaches = std::span<const Rules::SuspensionReach>(draft.reaches);
    }
    return events;
  }

  [[nodiscard]] Rules::JudgedLog Judge() const
  {
    const std::vector<Rules::KeyEvent> events = Events();
    return Rules::JudgeLog(events, INCEPTION);
  }

private:
  [[nodiscard]] std::size_t PlaceOf(const Crypto::Hash256& _id) const noexcept
  {
    std::size_t place = 0;
    while (place < drafts.size() && drafts[place].event.id != _id)
    {
      ++place;
    }
    return place;
  }

  [[nodiscard]] static bool MakesRootKey(const Rules::KeyEvent& _event, const Crypto::Hash256& _key) noexcept
  {
    if (_event.kind == Rules::KeyEventKind::Inception || _event.kind == Rules::KeyEventKind::Switch)
    {
      return _event.rootKeys[0] == _key || _event.rootKeys[1] == _key;
    }
    return _event.kind == Rules::KeyEventKind::ReplaceRootKey && _event.addedKey == _key;
  }

  // Whether an event of this kind, signed by a root key, rests on the earlier event `_on`.
  [[nodiscard]] static bool RestsOn(const Rules::KeyEvent& _event, const Rules::KeyEvent& _on) noexcept
  {
    using Rules::KeyEventKind;
    if (MakesRootKey(_on, _event.signer))
    {
      return true;
    }
    switch (_event.kind)
    {
    case KeyEventKind::Switch:
      return (_on.kind == KeyEventKind::Inception || _on.kind == KeyEventKind::Switch) && _on.fallbackCommitment == _event.fallbackKey;
    case KeyEventKind::ReplaceRootKey:
      return MakesRootKey(_on, _event.subject);
    case KeyEventKind::NameHeir:
      // The removals and the heirs so far are what shows that nobody decides for the removed device.
      return _on.kind == KeyEventKind::Remove || _on.kind == KeyEventKind::NameHeir;
    default:
      return false;
    }
  }

  Crypto::Hash256 AddSeeing(const Rules::KeyEvent& _event, const std::vector<std::uint8_t>& _isSeen,
                            const std::vector<Crypto::Hash256>& _unknown)
  {
    using Rules::KeyEventKind;
    Draft draft;
    draft.event = _event;
    for (std::size_t place = 0; place < drafts.size(); ++place)
    {
      if (_isSeen[place] != 0)
      {
        draft.sees.push_back(place);
      }
    }
    if (_event.kind == KeyEventKind::Suspend)
    {
      // A device numbers what it signs. Here: one more than the suspensions it has signed so far.
      if (_event.number == 0)
      {
        draft.event.number = 1;
        for (const Draft& earlier : drafts)
        {
          if (earlier.event.kind == KeyEventKind::Suspend && earlier.event.signer == _event.signer)
          {
            ++draft.event.number;
          }
        }
      }
      drafts.push_back(std::move(draft));
      return _event.id;
    }
    if (_event.kind == KeyEventKind::Inception)
    {
      drafts.push_back(std::move(draft));
      return _event.id;
    }

    if (!restsOnEveryMaker)
    {
      // What a device writes: the lists the rules derive from what its signer has seen. The tests were written when
      // a removal voided only what it had not seen, so here a removal keeps every suspension its signer has seen.
      const std::vector<Rules::KeyEvent> all = Events();
      std::vector<Rules::KeyEvent> seenEvents;
      std::vector<Crypto::Hash256> seenSuspensions;
      seenEvents.reserve(draft.sees.size());
      for (const std::size_t place : draft.sees)
      {
        seenEvents.push_back(all[place]);
        if (all[place].kind == KeyEventKind::Suspend)
        {
          seenSuspensions.push_back(all[place].id);
        }
      }
      Rules::KeyEventLists lists = Rules::ListsFor(Rules::JudgeLog(seenEvents, INCEPTION), _event, seenSuspensions);
      draft.restsOn = std::move(lists.restsOn);
      draft.hadSeen = std::move(lists.hadSeen);
      draft.keeps = std::move(lists.keeps);
      draft.reaches = std::move(lists.reaches);
    }
    else
    {
      // The devices an event names it rests on, whether or not its signer says it had seen them added.
      const bool namesDevice = _event.kind == KeyEventKind::Remove || _event.kind == KeyEventKind::Lift ||
                               _event.kind == KeyEventKind::AcceptHeld || _event.kind == KeyEventKind::NameHeir;
      if (namesDevice)
      {
        draft.restsOn.push_back(_event.subject);
        if (_event.namesHeir && _event.heir != _event.subject)
        {
          draft.restsOn.push_back(_event.heir);
        }
      }
      for (const std::size_t place : draft.sees)
      {
        const Rules::KeyEvent& seen = drafts[place].event;
        const bool isNamed = std::find(draft.restsOn.begin(), draft.restsOn.end(), seen.id) != draft.restsOn.end();
        if (seen.kind == KeyEventKind::Suspend)
        {
          if (_event.kind == KeyEventKind::Remove && seen.signer == _event.subject)
          {
            draft.keeps.push_back(seen.id);
          }
          if ((_event.kind == KeyEventKind::Lift || _event.kind == KeyEventKind::AcceptHeld) && seen.subject == _event.subject)
          {
            auto reach = std::find_if(draft.reaches.begin(), draft.reaches.end(),
                                      [&](const Rules::SuspensionReach& _reach) { return _reach.signer == seen.signer; });
            if (reach == draft.reaches.end())
            {
              draft.reaches.push_back(Rules::SuspensionReach{seen.signer, seen.number});
            }
            else if (reach->number < seen.number)
            {
              reach->number = seen.number;
            }
          }
        }
        else if (isNamed)
        {
          continue;
        }
        else if (RestsOn(_event, seen))
        {
          draft.restsOn.push_back(seen.id);
        }
        else
        {
          draft.hadSeen.push_back(seen.id);
        }
      }
    }
    draft.hadSeen.insert(draft.hadSeen.end(), _unknown.begin(), _unknown.end());
    drafts.push_back(std::move(draft));
    return _event.id;
  }
};

/// The inception and the three devices, each event having seen the ones before it.
[[nodiscard]] inline World Household()
{
  World world;
  world.AddAfterAll(MakeInception(INCEPTION, FIRST_KEY, SECOND_KEY, FALLBACK_KEY));
  world.AddAfterAll(MakeAddDevice(LAPTOP, FIRST_KEY, Rules::DeviceRole::Home, true));
  world.AddAfterAll(MakeAddDevice(PHONE, SECOND_KEY, Rules::DeviceRole::Cache, true));
  world.AddAfterAll(MakeAddDevice(NODE, FIRST_KEY, Rules::DeviceRole::Node, false));
  return world;
}

/// The frontier of the household alone: its last event.
[[nodiscard]] inline std::vector<Crypto::Hash256> HouseholdFrontier()
{
  return {NODE};
}

/// The world a holder is left with when it drops what the judgment says can be left out.
[[nodiscard]] inline World WithoutSpent(const World& _world, const Rules::JudgedLog& _log)
{
  World kept;
  std::vector<std::size_t> places(_world.drafts.size(), _world.drafts.size());
  for (std::size_t place = 0; place < _world.drafts.size(); ++place)
  {
    const std::size_t index = Rules::FindEvent(_log, _world.drafts[place].event.id);
    if (index != Rules::NO_EVENT && _log.isSpent[index] != 0)
    {
      continue;
    }
    places[place] = kept.drafts.size();
    kept.drafts.push_back(_world.drafts[place]);
    std::vector<std::size_t>& sees = kept.drafts.back().sees;
    for (std::size_t& seen : sees)
    {
      seen = places[seen];
    }
    std::erase(sees, _world.drafts.size());
  }
  return kept;
}

[[nodiscard]] inline Rules::EventStanding StandingOfEvent(const Rules::JudgedLog& _log, const Crypto::Hash256& _id) noexcept
{
  const std::size_t index = Rules::FindEvent(_log, _id);
  return index == Rules::NO_EVENT ? Rules::EventStanding::Incomplete : _log.standings[index];
}

} // namespace Neuron::RulesTests
