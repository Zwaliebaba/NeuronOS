// Tests/CryptoTests/StepObserver.h
//
// What one x64 instruction gives away before it runs (ADR-101): where it is, the address it reads or writes, and the
// numbers it divides. AGENTS.md R15 lets no secret decide a branch, a loop bound or a memory index, and a division takes
// a time that depends on its numbers. So a function that keeps to R15 gives the same steps whatever its secret is.
//
// This reads the processor's state and calls nothing of the platform. Tests/CryptoTests/StepRecorder.h takes the steps.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::CryptoTests
{

inline constexpr std::size_t GENERAL_REGISTER_COUNT = 16;

struct ProcessorState
{
  std::uint64_t instructionPointer = 0;
  /// In the order an instruction numbers them: rax, rcx, rdx, rbx, rsp, rbp, rsi, rdi, r8 to r15.
  std::array<std::uint64_t, GENERAL_REGISTER_COUNT> registers{};
};

struct Step
{
  std::uint64_t instruction = 0;
  /// The address and the numbers of a division, folded into one. Zero when there is neither. An address relative to the
  /// instruction counts as none, because it is the same every time the instruction runs.
  std::uint64_t data = 0;

  bool operator==(const Step&) const = default;
};

/// The step the instruction at `_state.instructionPointer` is about to take. It reads the instruction's own bytes, and
/// the divisor of a division when that is in memory.
///
/// It doesn't see the addresses of a gather, whose index is in a vector register, nor the bits that a bit test takes from
/// a register as an offset into memory. Nothing here is written with either.
[[nodiscard]] Step ObserveStep(const ProcessorState& _state) noexcept;

} // namespace Neuron::CryptoTests
