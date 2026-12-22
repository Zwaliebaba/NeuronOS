// Platform/Program.h
//
// What a NeuronCore process runs, as an object that is handed one event at a time and never waits (ADR-045). A
// process's main opens the port, makes its program and calls RunProgram; a simulation makes the same program and calls
// it in main's place, so that a whole installation runs in one process (Design/Platform.md, "The platform contract").
#pragma once

#include "Platform/Event.h"
#include "Platform/Port.h"

#include <cstdint>
#include <limits>
#include <optional>

namespace Neuron::Platform
{

/// A deadline the monotonic clock never reaches.
inline constexpr std::uint64_t WAIT_FOREVER = std::numeric_limits<std::uint64_t>::max();

/// What a program wants once it has handled something: to be woken by the next event, or at the deadline on the
/// monotonic clock with TimedOut if none comes first; or, with an exit status, to end.
/// R8: a public aggregate, so plain fields.
struct NextTurn
{
  std::uint64_t deadlineNanoseconds = WAIT_FOREVER;
  std::optional<std::uint32_t> exitStatus = std::nullopt;
};

/// One process's code. It is given its port when it is made, and keeps no state anywhere but in itself. It never calls
/// Wait: whoever runs it does.
class Program
{
public:
  virtual ~Program();

  Program(const Program&) = delete;
  Program& operator=(const Program&) = delete;
  Program(Program&&) = delete;
  Program& operator=(Program&&) = delete;

  /// The first turn, before any event.
  [[nodiscard]] virtual NextTurn Start() noexcept = 0;

  /// One event. Bytes it carries are the port's, and are gone once this returns.
  [[nodiscard]] virtual NextTurn OnEvent(const Event& _event) noexcept = 0;

protected:
  Program() = default;
};

/// Runs a program on a port until it ends, and returns its exit status.
[[nodiscard]] std::uint32_t RunProgram(Port& _port, Program& _program) noexcept;

} // namespace Neuron::Platform
