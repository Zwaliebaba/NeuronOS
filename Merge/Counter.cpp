// Merge/Counter.cpp
#include "pch.h"
#include "Merge/Counter.h"

#include <limits>

namespace Neuron::Merge
{

ApplyResult Counter::Apply(const CounterAdd& _operation) noexcept
{
  if (_operation.id.height == 0)
  {
    return ApplyResult::Refused;
  }
  const auto [position, inserted] = m_amounts.try_emplace(_operation.id, _operation.amount);
  if (inserted)
  {
    return ApplyResult::Applied;
  }
  return position->second == _operation.amount ? ApplyResult::AlreadyApplied : ApplyResult::Mismatch;
}

std::int64_t Counter::Value(const HeldChanges& _held) const noexcept
{
  // The sum as a 128-bit two's complement number in two halves, in unsigned arithmetic, which wraps by definition.
  // Fewer than 2^64 amounts of 64 bits each can't leave 128 bits, so the sum is exact whatever the order.
  std::uint64_t low = 0;
  std::uint64_t high = 0;
  for (const auto& [id, amount] : m_amounts)
  {
    if (!_held.Counts(id))
    {
      continue;
    }
    const std::uint64_t amountLow = static_cast<std::uint64_t>(amount);
    const std::uint64_t amountHigh = amount < 0 ? std::numeric_limits<std::uint64_t>::max() : 0;
    low += amountLow;
    const std::uint64_t carry = low < amountLow ? 1 : 0;
    high += amountHigh + carry;
  }

  constexpr std::uint64_t SIGN_BIT = std::uint64_t{1} << 63u;
  const bool lowIsNegative = (low & SIGN_BIT) != 0;
  if (high == 0 && !lowIsNegative)
  {
    return static_cast<std::int64_t>(low);
  }
  if (high == std::numeric_limits<std::uint64_t>::max() && lowIsNegative)
  {
    // Since C++20 this conversion is defined: the value congruent to `low` modulo 2^64.
    return static_cast<std::int64_t>(low);
  }
  return (high & SIGN_BIT) != 0 ? std::numeric_limits<std::int64_t>::min() : std::numeric_limits<std::int64_t>::max();
}

std::size_t Counter::OperationCount() const noexcept
{
  return m_amounts.size();
}

} // namespace Neuron::Merge
