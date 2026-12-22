// Merge/OperationId.h
//
// What names an operation on a merge object (ADR-048): the height of the change that holds it, that change's hash, and
// the operation's number within the change. Ids are ordered by height, then by the hash's bytes, then by the number:
// a total order that is the same on every device and puts an operation after everything its change followed.
#pragma once

#include "Crypto/Hash256.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Merge
{

/// The hash a change is named by.
using ChangeId = Crypto::Hash256;

/// The most ids one operation may name. An operation that needs more is written as several.
inline constexpr std::size_t NAMED_OPERATIONS_MAX = 4096;

struct OperationId
{
  /// 1 for a change that follows nothing, otherwise one more than the greatest height among the changes it follows.
  /// Whoever hands an operation to a merge type computes it from the history. Height 0 belongs to no change.
  std::uint64_t height = 0;
  ChangeId change{};
  std::uint32_t index = 0;

  [[nodiscard]] friend constexpr std::strong_ordering operator<=>(const OperationId& _left, const OperationId& _right) noexcept = default;
  [[nodiscard]] friend constexpr bool operator==(const OperationId& _left, const OperationId& _right) noexcept = default;
};

/// Whether the operation `_naming` may name `_named`: a name points backwards, at a lower height or at an earlier
/// operation of the same change. Two changes of one height did not see each other, and no operation has height 0.
[[nodiscard]] constexpr bool MayName(const OperationId& _naming, const OperationId& _named) noexcept
{
  if (_named.height == 0)
  {
    return false;
  }
  if (_named.height != _naming.height)
  {
    return _named.height < _naming.height;
  }
  return _named.change == _naming.change && _named.index < _naming.index;
}

/// Whether `_names` is a list the operation `_naming` may carry: at most `NAMED_OPERATIONS_MAX` ids, in ascending order
/// with none twice, each of which it may name. One operation then has one form.
[[nodiscard]] constexpr bool MayNameAll(const OperationId& _naming, std::span<const OperationId> _names) noexcept
{
  if (_names.size() > NAMED_OPERATIONS_MAX)
  {
    return false;
  }
  for (std::size_t index = 0; index < _names.size(); ++index)
  {
    if (!MayName(_naming, _names[index]))
    {
      return false;
    }
    if (index != 0 && !(_names[index - 1] < _names[index]))
    {
      return false;
    }
  }
  return true;
}

} // namespace Neuron::Merge
