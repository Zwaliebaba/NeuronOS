// Runtime/Member.h
//
// One component of an instance, running: its memory, its frame slots and where it has got to (Design/Components.md,
// "The P-code machine", "The instructions" and "Components and links"; AGENTS.md R27). An instance holds one Member
// for each of its components, and they share nothing.
//
// The interpreter is Member::Run. It runs a verified component's code from the component's own bytes and checks, at
// each instruction, everything the verifier could not know: every address, every divisor, every call through a
// pointer and every frame against the slots there are. What it can't do alone is a call across an interface: it
// stops there and says so, and the instance, which knows what every handle leads to, carries the call out
// (Runtime/Instance.h).
#pragma once

#include "PCode/ComponentFile.h"
#include "PCode/CallAttempt.h"
#include "PCode/Fault.h"
#include "Runtime/Component.h"
#include "Runtime/Memory.h"

#include <cstdint>
#include <limits>
#include <span>
#include <vector>

namespace Neuron::Runtime
{

enum class MemberStatus : std::uint32_t
{
  Paused,        // the steps reached the number the run was given; the member goes on from where it was
  Returned,      // the function that was entered has returned
  Ended,         // `end`
  Faulted,       // an instruction stopped the member
  CallsInterface // `calli`, `retryi` or `lookupi`: the instance does the rest
};

/// How one run of a member came out.
struct MemberRun
{
  MemberStatus status = MemberStatus::Paused;
  std::uint64_t stepCount = 0; // the instance's steps, with what this run counted
  std::uint64_t value = 0;     // Returned: what the function returned, zero if nothing. Ended: the number from `end`
  PCode::FaultKind faultKind = PCode::FaultKind::None;
  std::uint32_t stopNumber = 0;                           // Faulted by `stop`: the app's own number
  std::uint32_t functionNumber = 0;                       // Faulted and CallsInterface: the function the instruction is in, from 1
  std::uint32_t instructionIndex = 0;                     // and the instruction, counted from the function's first, from 0
  std::uint16_t resultSlot = 0;                           // CallsInterface: the instruction's a, the slot that receives the outcome
  std::uint32_t target = 0;                               // CallsInterface: the instruction's k, an interface and an operation
  PCode::CallAttempt attempt = PCode::CallAttempt::First; // CallsInterface: which of the three instructions it is
};

class Member
{
public:
  /// `_memory` is the component's memory in this instance. The caller has held its size, and the frame slots the
  /// component declares, against what is allowed: the slots are set aside here (AGENTS.md R16).
  Member(const Component& _component, std::span<std::uint8_t> _memory) noexcept;

  Member(Member&&) noexcept = default;
  Member& operator=(Member&&) noexcept = default;
  Member(const Member&) = delete;
  Member& operator=(const Member&) = delete;
  ~Member() = default;

  [[nodiscard]] const Component& Definition() const noexcept;
  [[nodiscard]] const Memory& OwnMemory() const noexcept;

  /// True from when a function is entered until it has returned: while the member runs, and while it waits for a
  /// call it made. No other call enters it then.
  [[nodiscard]] bool IsInCall() const noexcept;

  /// Begins a call of a function that is in the component's table, with as many arguments as it has parameters.
  /// False when its frame does not fit in the frame slots; nothing has changed then.
  [[nodiscard]] bool Enter(std::uint32_t _functionNumber, std::span<const std::uint64_t> _arguments) noexcept;

  /// Runs from where the member is until it returns, ends, faults or calls across an interface, or until an
  /// instruction that charges steps leaves the count at `_pauseAtSteps` or more. `_stepCount` is the instance's
  /// count so far.
  [[nodiscard]] MemberRun Run(std::uint64_t _stepCount, std::uint64_t _pauseAtSteps) noexcept;

  /// The slots of the function that is running. The member is in a call.
  [[nodiscard]] std::span<std::uint64_t> Slots() noexcept;

private:
  // One call that has not returned. The interpreter keeps these, and never the member's memory. A frame's slots
  // are the last of those in use when it is the innermost, so where they begin is not kept. It is eight bytes, the
  // size of a slot, because one is set aside for every frame slot when the member is made.
  struct Frame
  {
    std::uint32_t returnInstruction = 0; // where the caller goes on, in its own function
    std::uint16_t functionNumber = 0;    // the function running in this frame, from 1
    std::uint16_t resultSlot = 0;        // the caller's slot for what this call returns
  };
  static_assert(sizeof(Frame) == sizeof(std::uint64_t));
  static_assert(PCode::FUNCTION_COUNT_MAX <= std::numeric_limits<std::uint16_t>::max());

  [[nodiscard]] bool PushFrame(std::uint32_t _functionNumber, const std::uint64_t* _arguments, std::uint32_t _returnInstruction,
                               std::uint16_t _resultSlot) noexcept;

  const Component* m_component = nullptr;
  Memory m_memory;
  std::vector<std::uint64_t> m_frameSlots; // as many as the component declares, set aside at the start
  std::uint64_t m_usedSlotCount = 0;
  std::vector<Frame> m_frames;     // never more of them than frame slots, and room for that many from the start
  std::uint32_t m_instruction = 0; // in the innermost frame's function: where the member goes on
};

} // namespace Neuron::Runtime
