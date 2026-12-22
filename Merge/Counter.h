// Merge/Counter.h
//
// The counter (ADR-048): increments and decrements from any device. Its state is the set of additions it was handed,
// and its value is the sum of those whose changes are not held, computed when it is read.
#pragma once

#include "Merge/ApplyResult.h"
#include "Merge/HeldChanges.h"
#include "Merge/OperationId.h"

#include <cstddef>
#include <cstdint>
#include <map>

namespace Neuron::Merge
{

/// Adds `amount` to a counter. A decrement adds a negative amount.
struct CounterAdd
{
  OperationId id;
  std::int64_t amount = 0;

  [[nodiscard]] friend bool operator==(const CounterAdd& _left, const CounterAdd& _right) noexcept = default;
};

class Counter
{
public:
  /// `Applied`, `AlreadyApplied`, `Mismatch` or `Refused`.
  [[nodiscard]] ApplyResult Apply(const CounterAdd& _operation) noexcept;

  /// The exact sum of the amounts that count, or the nearest end of what 64 bits hold when the sum is outside it.
  [[nodiscard]] std::int64_t Value(const HeldChanges& _held) const noexcept;

  [[nodiscard]] std::size_t OperationCount() const noexcept;

private:
  std::map<OperationId, std::int64_t> m_amounts;
};

} // namespace Neuron::Merge
