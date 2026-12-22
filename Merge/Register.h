// Merge/Register.h
//
// The register (ADR-048): a single value. Writes that did not see each other are both shown until one is chosen, by
// a write that names them, so nothing is silently lost.
#pragma once

#include "Merge/ApplyResult.h"
#include "Merge/HeldChanges.h"
#include "Merge/OperationId.h"
#include "Merge/Value.h"
#include "Merge/WriteHistory.h"

#include <cstddef>
#include <vector>

namespace Neuron::Merge
{

/// Writes `value`, replacing the writes in `replaces` and everything in their past. `replaces` is what `Unreplaced()`
/// gave on the device that wrote.
struct RegisterWrite
{
  OperationId id;
  Value value;
  std::vector<OperationId> replaces;

  [[nodiscard]] friend bool operator==(const RegisterWrite& _left, const RegisterWrite& _right) noexcept = default;
};

/// One value a register shows, and the write that put it there.
struct RegisterValue
{
  OperationId id;
  ValueView value;
};

class Register
{
public:
  /// `Applied`, `AlreadyApplied`, `Mismatch` or `Refused`.
  [[nodiscard]] ApplyResult Apply(const RegisterWrite& _operation) noexcept;

  /// The values shown, in the order of their writes' ids: none before the first write that counts, one when the
  /// writes agree on a last one, several when writes did not see each other.
  [[nodiscard]] std::vector<RegisterValue> Values(const HeldChanges& _held) const noexcept;

  /// What a new write names: every write here that no write here has replaced, held or not.
  [[nodiscard]] std::vector<OperationId> Unreplaced() const noexcept;

  [[nodiscard]] std::size_t OperationCount() const noexcept;

private:
  WriteHistory<Value> m_writes;
};

} // namespace Neuron::Merge
