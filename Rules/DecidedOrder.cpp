// Rules/DecidedOrder.cpp
#include "pch.h"
#include "Rules/DecidedOrder.h"

#include <algorithm>

namespace Neuron::Rules
{

namespace
{

constexpr Crypto::Hash256 NO_ENTRY{};

// The devices that decide, one after the other: the first, then the heir of each that was removed.
struct Line
{
  std::vector<Crypto::Hash256> devices;
  // For each device but the last: the heir that follows it, as the log names it.
  std::vector<Heir> heirs;
};

[[nodiscard]] Line LineOf(const JudgedLog& _log, const Crypto::Hash256& _firstDecider) noexcept
{
  Line line;
  line.devices.push_back(_firstDecider);
  for (;;)
  {
    const Heir heir = HeirOf(_log, line.devices.back());
    // Two removals may name each other's device as heir. The line ends where it would turn back on itself.
    if (!heir.isNamed || std::find(line.devices.begin(), line.devices.end(), heir.device) != line.devices.end())
    {
      return line;
    }
    line.heirs.push_back(heir);
    line.devices.push_back(heir.device);
  }
}

[[nodiscard]] std::span<const ChainItem> ChainOf(std::span<const DeviceChain> _chains, const Crypto::Hash256& _device) noexcept
{
  for (const DeviceChain& chain : _chains)
  {
    if (chain.device == _device)
    {
      return chain.items;
    }
  }
  return {};
}

[[nodiscard]] EntryStanding FromAdmission(Admission _admission) noexcept
{
  switch (_admission)
  {
  case Admission::Admitted:
    return EntryStanding::InOrder;
  case Admission::Held:
    return EntryStanding::Held;
  case Admission::Refused:
    return EntryStanding::Refused;
  case Admission::Undecided:
    break;
  }
  return EntryStanding::Undecided;
}

// The worse of two: refused, then held, then undecided, then in order.
[[nodiscard]] EntryStanding Worse(EntryStanding _left, EntryStanding _right) noexcept
{
  for (const EntryStanding standing : {EntryStanding::Refused, EntryStanding::Held, EntryStanding::Undecided})
  {
    if (_left == standing || _right == standing)
    {
      return standing;
    }
  }
  return EntryStanding::InOrder;
}

// What an entry is by itself, before the entry it follows is looked at. `_place` is its signer's place in the line.
[[nodiscard]] EntryStanding StandingAlone(const JudgedLog& _log, const Line& _line, std::span<const DeviceChain> _chains,
                                          const OrderEntry& _entry, std::size_t _place) noexcept
{
  const std::span<const ChainItem> chain = ChainOf(_chains, _entry.item.device);
  EntryStanding standing = FromAdmission(Admit(_log, chain, _entry.item));
  if (_place > 0)
  {
    // An heir decides only once it knows that it is the heir: its item cites the event that names it.
    const LogPosition cited = PositionOf(_log, _entry.item.cites);
    if (!Contains(cited, _line.heirs[_place - 1].namedBy))
    {
      standing = EntryStanding::Refused;
    }
  }
  if (_place < _line.heirs.size())
  {
    // What a removed device decided above its heir's start is held, even where it is below the cut.
    const Below below = IsAtOrBelow(chain, _entry.item.link, _line.heirs[_place].start);
    standing = Worse(standing, below == Below::Yes  ? EntryStanding::InOrder
                               : below == Below::No ? EntryStanding::Held
                                                    : EntryStanding::Undecided);
  }
  return standing;
}

} // namespace

Crypto::Hash256 DecidingDevice(const JudgedLog& _log, const Crypto::Hash256& _firstDecider, bool& _outIsFrozen) noexcept
{
  const Line line = LineOf(_log, _firstDecider);
  _outIsFrozen = StandingOf(_log, line.devices.back()).isRemoved;
  return line.devices.back();
}

OrderJudgment JudgeOrder(const JudgedLog& _log, const Crypto::Hash256& _firstDecider, std::span<const DeviceChain> _chains,
                         std::span<const OrderEntry> _entries) noexcept
{
  OrderJudgment judgment;
  const std::size_t entryCount = _entries.size();
  judgment.standings.assign(entryCount, EntryStanding::Undecided);
  if (entryCount > ORDER_ENTRY_CEILING)
  {
    return judgment;
  }
  const Line line = LineOf(_log, _firstDecider);

  // Each entry by itself.
  std::vector<std::size_t> places(entryCount, NO_EVENT);
  std::vector<EntryStanding> alone(entryCount, EntryStanding::Refused);
  for (std::size_t index = 0; index < entryCount; ++index)
  {
    const OrderEntry& entry = _entries[index];
    const auto found = std::find(line.devices.begin(), line.devices.end(), entry.item.device);
    if (found != line.devices.end())
    {
      places[index] = static_cast<std::size_t>(found - line.devices.begin());
      alone[index] = StandingAlone(_log, line, _chains, entry, places[index]);
      continue;
    }
    // Not in the line. What another heir decided as heir is held for review; anything else is not a decision.
    for (const Crypto::Hash256& device : line.devices)
    {
      if (IsLosingHeir(_log, device, entry.item.device))
      {
        alone[index] = Worse(EntryStanding::Held, FromAdmission(Admit(_log, ChainOf(_chains, entry.item.device), entry.item)));
      }
    }
  }

  // Then along the order, from the first entries on. An entry is settled once the entry it follows is. The entries are
  // looked up by what they follow, each group in the order they were given, so that a long order is not read through
  // once for every entry of it.
  std::vector<std::size_t> byFollowed(entryCount);
  for (std::size_t index = 0; index < entryCount; ++index)
  {
    byFollowed[index] = index;
  }
  std::stable_sort(byFollowed.begin(), byFollowed.end(),
                   [&_entries](std::size_t _left, std::size_t _right) { return _entries[_left].follows < _entries[_right].follows; });
  std::vector<std::uint8_t> isSettled(entryCount, 0);
  std::vector<std::size_t> wave;
  std::vector<Crypto::Hash256> settledNow{NO_ENTRY};
  std::vector<EntryStanding> standingNow{EntryStanding::InOrder};
  std::vector<std::size_t> placeNow{0};
  while (!settledNow.empty())
  {
    std::vector<Crypto::Hash256> settledNext;
    std::vector<EntryStanding> standingNext;
    std::vector<std::size_t> placeNext;
    for (std::size_t parent = 0; parent < settledNow.size(); ++parent)
    {
      wave.clear();
      auto followers = std::lower_bound(byFollowed.begin(), byFollowed.end(), settledNow[parent],
                                        [&_entries](std::size_t _index, const Crypto::Hash256& _followed)
                                        { return _entries[_index].follows < _followed; });
      for (; followers != byFollowed.end() && _entries[*followers].follows == settledNow[parent]; ++followers)
      {
        if (isSettled[*followers] == 0 && _entries[*followers].id != NO_ENTRY)
        {
          wave.push_back(*followers);
        }
      }
      // An entry follows one that the same device decided, or one that a device before it in the line decided.
      std::size_t eligibleCount = 0;
      for (const std::size_t index : wave)
      {
        const bool followsItsLine = places[index] == NO_EVENT || places[index] >= placeNow[parent];
        if (!followsItsLine && alone[index] != EntryStanding::Refused)
        {
          alone[index] = EntryStanding::Held;
        }
        if (alone[index] == EntryStanding::InOrder)
        {
          ++eligibleCount;
        }
      }
      for (const std::size_t index : wave)
      {
        EntryStanding standing = Worse(alone[index], standingNow[parent]);
        if (eligibleCount > 1 && alone[index] == EntryStanding::InOrder)
        {
          // One order has one entry in each place. Two are a fork of the order, and neither stands by itself.
          standing = Worse(standing, EntryStanding::Held);
          judgment.isForked = judgment.isForked || standingNow[parent] == EntryStanding::InOrder;
        }
        judgment.standings[index] = standing;
        isSettled[index] = 1;
        settledNext.push_back(_entries[index].id);
        standingNext.push_back(standing);
        placeNext.push_back(places[index] == NO_EVENT ? placeNow[parent] : places[index]);
        if (standing == EntryStanding::InOrder)
        {
          judgment.hasHead = true;
          judgment.head = _entries[index].id;
        }
      }
    }
    settledNow = std::move(settledNext);
    standingNow = std::move(standingNext);
    placeNow = std::move(placeNext);
  }
  // What was never reached follows an entry that is not held: it stays undecided, unless it is refused by itself.
  for (std::size_t index = 0; index < entryCount; ++index)
  {
    if (isSettled[index] == 0 && alone[index] == EntryStanding::Refused)
    {
      judgment.standings[index] = EntryStanding::Refused;
    }
  }
  return judgment;
}

} // namespace Neuron::Rules
