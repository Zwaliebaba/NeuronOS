// Merge/Sequence.h
//
// The sequence (ADR-048): an ordered list, including text. Each element names the element it goes after, so the
// elements form a tree. The children of one element are ordered from the greatest id to the least, and the sequence
// is the tree read parent first, then each child with everything below it. An element that is removed or held is not
// shown and keeps its place, so that what was inserted after it stays where it was put.
#pragma once

#include "Merge/ApplyResult.h"
#include "Merge/HeldChanges.h"
#include "Merge/OperationId.h"
#include "Merge/Value.h"

#include <cstddef>
#include <functional>
#include <map>
#include <set>
#include <vector>

namespace Neuron::Merge
{

/// What an insertion at the front of a sequence goes after. It is the id of no operation.
inline constexpr OperationId SEQUENCE_START{};

/// Puts `element` after the element that the insertion `after` put there, or at the front.
struct SequenceInsert
{
  OperationId id;
  OperationId after;
  Value element;

  [[nodiscard]] friend bool operator==(const SequenceInsert& _left, const SequenceInsert& _right) noexcept = default;
};

/// Takes out the elements in `removes`, each named by the id of its insertion.
struct SequenceRemove
{
  OperationId id;
  std::vector<OperationId> removes;

  [[nodiscard]] friend bool operator==(const SequenceRemove& _left, const SequenceRemove& _right) noexcept = default;
};

/// One element a sequence shows, and the insertion that put it there.
struct SequenceElement
{
  OperationId id;
  ValueView value;
};

class Sequence
{
public:
  /// `Applied`, `AlreadyApplied`, `Mismatch` or `Refused`. An insertion after an element that is not here yet is
  /// `Applied`: it is kept, and takes its place when that element arrives.
  [[nodiscard]] ApplyResult Apply(const SequenceInsert& _operation) noexcept;
  [[nodiscard]] ApplyResult Apply(const SequenceRemove& _operation) noexcept;

  /// The elements shown, in order. An element is shown when its insertion counts and no remove that counts names it.
  [[nodiscard]] std::vector<SequenceElement> Elements(const HeldChanges& _held) const noexcept;

  [[nodiscard]] std::size_t OperationCount() const noexcept;

private:
  struct Insertion
  {
    OperationId after;
    Value element;
  };

  std::map<OperationId, Insertion> m_insertions;
  /// For each id something was inserted after, what was: the greatest id first. An id may be here before its own
  /// insertion is.
  std::map<OperationId, std::set<OperationId, std::greater<>>> m_followers;
  std::map<OperationId, std::vector<OperationId>> m_removes;
};

} // namespace Neuron::Merge
