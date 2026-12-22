// Merge/Set.h
//
// The set (ADR-048): add and remove, where a remove only removes what it saw. A remove names the adds it takes out,
// so an add it did not see keeps the element in.
#pragma once

#include "Merge/ApplyResult.h"
#include "Merge/HeldChanges.h"
#include "Merge/OperationId.h"
#include "Merge/Value.h"

#include <cstddef>
#include <map>
#include <vector>

namespace Neuron::Merge
{

struct SetAdd
{
  OperationId id;
  Value element;

  [[nodiscard]] friend bool operator==(const SetAdd& _left, const SetAdd& _right) noexcept = default;
};

/// Takes out the adds in `removes`, which is what `AddsOf(element)` gave on the device that removed.
struct SetRemove
{
  OperationId id;
  std::vector<OperationId> removes;

  [[nodiscard]] friend bool operator==(const SetRemove& _left, const SetRemove& _right) noexcept = default;
};

class Set
{
public:
  /// `Applied`, `AlreadyApplied`, `Mismatch` or `Refused`.
  [[nodiscard]] ApplyResult Apply(const SetAdd& _operation) noexcept;
  [[nodiscard]] ApplyResult Apply(const SetRemove& _operation) noexcept;

  /// The elements, in the order of their bytes, each once. An element is in the set when some add of it counts and
  /// no remove that counts names that add.
  [[nodiscard]] std::vector<ValueView> Elements(const HeldChanges& _held) const noexcept;
  [[nodiscard]] bool Contains(ValueView _element, const HeldChanges& _held) const noexcept;

  /// What a remove of `_element` names: every add of it that is here, held or not, in ascending order.
  [[nodiscard]] std::vector<OperationId> AddsOf(ValueView _element) const noexcept;

  [[nodiscard]] std::size_t OperationCount() const noexcept;

private:
  std::map<OperationId, Value> m_adds;
  std::map<OperationId, std::vector<OperationId>> m_removes;
};

} // namespace Neuron::Merge
