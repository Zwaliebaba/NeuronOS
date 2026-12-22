// Tests/MergeTests/History.h
//
// What the merge types' tests build histories from (ADR-048, "What is tested"): ids that read as a device and a
// number, every ordering of a short history, and a seeded generator for the long ones. The generator is written here
// and uses nothing whose result the standard leaves open, so a failure repeats on every machine (AGENTS.md R21).
#pragma once

#include "Merge/HeldChanges.h"
#include "Merge/OperationId.h"
#include "Merge/Value.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <numeric>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::MergeTests
{

/// A change's hash for a test: the device in the first byte and the change's number after it, the rest zero.
[[nodiscard]] inline Merge::ChangeId MakeChange(std::uint8_t _device, std::uint32_t _number) noexcept
{
  Merge::ChangeId change{};
  change[0] = _device;
  change[1] = static_cast<std::uint8_t>(_number);
  change[2] = static_cast<std::uint8_t>(_number >> 8u);
  change[3] = static_cast<std::uint8_t>(_number >> 16u);
  change[4] = static_cast<std::uint8_t>(_number >> 24u);
  return change;
}

/// The id of operation `_index` of the change `_number` of `_device`, at `_height`.
[[nodiscard]] inline Merge::OperationId MakeId(std::uint64_t _height, std::uint8_t _device, std::uint32_t _number = 0,
                                               std::uint32_t _index = 0) noexcept
{
  return Merge::OperationId{_height, MakeChange(_device, _number), _index};
}

/// The bytes of `_text`, as a value.
[[nodiscard]] inline Merge::Value MakeValue(std::string_view _text)
{
  return Merge::Value(_text.begin(), _text.end());
}

/// Holds every change among `_ids` whose device has its bit set in `_deviceMask`: bit 0 for device 1, and so on.
[[nodiscard]] inline Merge::HeldChanges HoldDevices(std::uint32_t _deviceMask, std::span<const Merge::OperationId> _ids)
{
  Merge::HeldChanges held;
  for (const Merge::OperationId& id : _ids)
  {
    const std::uint32_t device = id.change[0];
    if (device >= 1 && device <= 32 && ((_deviceMask >> (device - 1u)) & 1u) != 0)
    {
      held.Hold(id.change);
    }
  }
  return held;
}

/// Calls `_visit` with every ordering of the numbers below `_count`, as a `const std::vector<std::size_t>&`.
template <typename Fn> void ForEachOrdering(std::size_t _count, Fn&& _visit)
{
  std::vector<std::size_t> order(_count);
  std::iota(order.begin(), order.end(), std::size_t{0});
  do
  {
    _visit(order);
  } while (std::next_permutation(order.begin(), order.end()));
}

/// xorshift64*, seeded. Not for anything but tests.
class Generator
{
public:
  explicit Generator(std::uint64_t _seed) noexcept
    : m_state(_seed == 0 ? 0x9E3779B97F4A7C15u : _seed)
  {
  }

  [[nodiscard]] std::uint64_t Next() noexcept
  {
    m_state ^= m_state >> 12u;
    m_state ^= m_state << 25u;
    m_state ^= m_state >> 27u;
    return m_state * 0x2545F4914F6CDD1Du;
  }

  /// A number below `_bound`, which is not zero. The slight unevenness of a remainder does not matter to a test.
  [[nodiscard]] std::uint64_t Below(std::uint64_t _bound) noexcept
  {
    return Next() % _bound;
  }

private:
  std::uint64_t m_state;
};

/// An order of delivery for `_count` operations in which each comes once and some come again: every number below
/// `_count` in a shuffled order, with `_repeatCount` more picks mixed in.
[[nodiscard]] inline std::vector<std::size_t> ShuffledDelivery(std::size_t _count, std::size_t _repeatCount, Generator& _generator)
{
  std::vector<std::size_t> order(_count);
  std::iota(order.begin(), order.end(), std::size_t{0});
  for (std::size_t repeat = 0; repeat < _repeatCount && _count != 0; ++repeat)
  {
    order.push_back(static_cast<std::size_t>(_generator.Below(_count)));
  }
  for (std::size_t last = order.size(); last > 1; --last)
  {
    const std::size_t pick = static_cast<std::size_t>(_generator.Below(last));
    std::swap(order[last - 1], order[pick]);
  }
  return order;
}

} // namespace Neuron::MergeTests
