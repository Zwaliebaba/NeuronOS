// Merge/HeldChanges.h
//
// Which changes are held for review, as a reader of a merge object is told it (ADR-048). A held change stays in the
// object and counts for nothing (Design/Identity.md, "Held for review"). The merge types do not work out what is held:
// that is judged from the signer's chain and the key-event log, by whoever calls.
#pragma once

#include "Merge/OperationId.h"

#include <cstddef>
#include <set>

namespace Neuron::Merge
{

class HeldChanges
{
public:
  void Hold(const ChangeId& _change) noexcept;
  void Accept(const ChangeId& _change) noexcept;

  [[nodiscard]] bool Holds(const ChangeId& _change) const noexcept;
  /// Whether the operation's change is not held.
  [[nodiscard]] bool Counts(const OperationId& _operation) const noexcept;
  [[nodiscard]] std::size_t Count() const noexcept;

private:
  std::set<ChangeId> m_changes;
};

} // namespace Neuron::Merge
