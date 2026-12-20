// Tools/NccCore/ProtocolCheck.h
//
// Checking a call against its handle's protocol (ADR-026; Design/Components.md, "Handles and protocol state"): a call of
// an operation on an import's handle that no state the handle can be in where the call stands allows is an error. It
// is a help to whoever writes the app and never the enforcement, which the runtime keeps (AGENTS.md R27), so it reports
// only what is refused on every path and never what could be allowed.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Program.h"
#include "Tools/NccCore/ProgramLayout.h"

#include <expected>

namespace Neuron::NccCore
{

/// Checks every function reached, in the order of their numbers. The first call that can never be in order, in the order
/// ncc evaluates, is `CompileFault::CallOutOfOrder` at the call.
[[nodiscard]] std::expected<void, CompileError> CheckProtocols(const Program& _program, const ProgramLayout& _layout) noexcept;

} // namespace Neuron::NccCore
