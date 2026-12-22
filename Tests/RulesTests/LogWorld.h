// Tests/RulesTests/LogWorld.h
//
// What the tests of the rules build their logs from: made-up hashes, one function per kind of key event, and a
// household of three devices. A hash here is a small number written into 32 bytes, so that a test can say which of
// two is the lower.
#pragma once

#include "Crypto/Hash256.h"
#include "Rules/Admission.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLog.h"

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

/// An event and what it had seen, which the event itself only points at.
struct Draft
{
  Rules::KeyEvent event;
  std::vector<Crypto::Hash256> seen;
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

  /// Adds an event that had seen `_seen`, and gives back its id.
  Crypto::Hash256 Add(const Rules::KeyEvent& _event, std::vector<Crypto::Hash256> _seen)
  {
    drafts.push_back(Draft{_event, std::move(_seen)});
    return _event.id;
  }

  /// Adds an event that had seen everything there is so far.
  Crypto::Hash256 AddAfterAll(const Rules::KeyEvent& _event)
  {
    std::vector<Crypto::Hash256> seen;
    seen.reserve(drafts.size());
    for (const Draft& draft : drafts)
    {
      seen.push_back(draft.event.id);
    }
    return Add(_event, std::move(seen));
  }

  [[nodiscard]] std::vector<Rules::KeyEvent> Events() const
  {
    std::vector<Rules::KeyEvent> events;
    for (const Draft& draft : drafts)
    {
      events.push_back(draft.event);
      events.back().seen = std::span<const Crypto::Hash256>(draft.seen);
    }
    return events;
  }

  [[nodiscard]] Rules::JudgedLog Judge() const
  {
    const std::vector<Rules::KeyEvent> events = Events();
    return Rules::JudgeLog(events, INCEPTION);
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

[[nodiscard]] inline Rules::EventStanding StandingOfEvent(const Rules::JudgedLog& _log, const Crypto::Hash256& _id) noexcept
{
  const std::size_t index = Rules::FindEvent(_log, _id);
  return index == Rules::NO_EVENT ? Rules::EventStanding::Incomplete : _log.standings[index];
}

} // namespace Neuron::RulesTests
