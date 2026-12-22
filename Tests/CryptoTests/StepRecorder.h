// Tests/CryptoTests/StepRecorder.h
//
// Runs a function one instruction at a time and keeps every step it takes (ADR-101): the processor's trap flag raises
// an exception after each instruction, and the platform hands it to us. What is recorded is the very code the build made,
// with the optimizer's choices in it, and the answer has no noise in it: two runs either took the same steps or did not.
//
// x64 only, like the CI that runs it.
#pragma once

#include "Tests/CryptoTests/StepObserver.h"

#include <cstddef>
#include <memory>
#include <span>

namespace Neuron::CryptoTests
{

class StepLog
{
public:
  explicit StepLog(std::size_t _capacity);

  void Clear() noexcept;
  void Add(const Step& _step) noexcept;

  /// False when there were more steps than there was room for. The steps past the end are lost.
  [[nodiscard]] bool IsWhole() const noexcept;
  [[nodiscard]] std::span<const Step> Steps() const noexcept;

private:
  std::unique_ptr<Step[]> m_steps;
  std::size_t m_capacity;
  std::size_t m_count = 0;
  bool m_isWhole = true;
};

/// Calls `_function` with `_argument` and puts every step this thread takes from there to its return in `_outLog`. One
/// call at a time in a process. `_function` may not throw. False when the platform would not hand the exceptions over.
///
/// It is never inlined: its own few instructions are among the steps, and a copy at each call would be other instructions.
[[nodiscard]] __declspec(noinline) bool RecordSteps(void (*_function)(void*), void* _argument, StepLog& _outLog) noexcept;

} // namespace Neuron::CryptoTests
