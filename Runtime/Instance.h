// Runtime/Instance.h
//
// A component that is running: its memory, its frames and where it has got to (Design/Components.md, "The P-code
// machine" and "The instructions"; AGENTS.md R27). The interpreter is Instance::Run. It runs a verified component's
// code from the component's own bytes and checks, at each instruction, everything the verifier could not know: every
// address, every divisor, every call through a pointer and every frame against the slots there are.
//
// Nothing runs before the first call. The program that embeds the runtime enters a function and runs it, a budget of
// steps at a time, until it returns, ends the instance or stops it as a fault. An instance holds no state outside
// itself and reaches nothing: what it can call arrives when it starts (AGENTS.md R19).
#pragma once

#include "PCode/Fault.h"
#include "Runtime/Component.h"

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Runtime
{

/// The ceilings of the machine an instance is started on (Design/Components.md, "Limits"). A component that declares
/// more is not started. The memory has no ceiling here, because whoever starts the instance provides it.
struct InstanceLimits
{
  std::uint64_t frameSlotCountMax = 0;
};

enum class StartFault : std::uint32_t
{
  None = 0,
  MemoryWrongSize,    // the memory handed in is not the size the component declares
  FrameSlotsOverLimit // the component declares more frame slots than this machine allows
};

enum class InstanceState : std::uint32_t
{
  Idle,   // in no call: a function can be entered
  InCall, // in a call, running or paused
  Ended,  // ended in good order, by `end`
  Faulted // stopped as a fault
};

/// What stopped an instance (Design/Components.md, "The instructions"): the kind, and the function and instruction
/// it happened at. The number is the app's own, from `stop`, and is zero for every other kind.
struct FaultReport
{
  PCode::FaultKind kind = PCode::FaultKind::None;
  std::uint32_t functionNumber = 0;   // from 1
  std::uint32_t instructionIndex = 0; // from 0, counted from the function's first instruction
  std::uint32_t stopNumber = 0;
};

enum class EnterStatus : std::uint32_t
{
  Entered,
  NotIdle,            // the instance is in a call, or has ended or faulted
  NoSuchFunction,     // a number that is not in the component's table
  WrongArgumentCount, // not as many arguments as the function has parameters
  Faulted             // the function's frame did not fit in the frame slots, and the instance has stopped
};

enum class RunStatus : std::uint32_t
{
  NotInCall, // nothing was entered, so nothing ran
  Paused,    // the budget ran out; the instance is intact and goes on from where it was
  Returned,  // the function that was entered has returned
  Ended,
  Faulted
};

struct RunResult
{
  RunStatus status = RunStatus::NotInCall;
  std::uint64_t value = 0; // Returned: what the function returned, zero if it returns nothing. Ended: the number from `end`
  FaultReport fault;       // Faulted: what happened and where
};

class Instance
{
public:
  /// Starts an instance of a component. `_memory` is the instance's memory: exactly as many bytes as the component
  /// declares, every one of them zero, kept by the caller for as long as the instance lives. The memory image is
  /// written at its start. The component must outlive the instance too.
  [[nodiscard]] static std::expected<Instance, StartFault> Start(const Component& _component, std::span<std::uint8_t> _memory,
                                                                 const InstanceLimits& _limits) noexcept;

  Instance(Instance&&) noexcept = default;
  Instance& operator=(Instance&&) noexcept = default;
  Instance(const Instance&) = delete;
  Instance& operator=(const Instance&) = delete;
  ~Instance() = default;

  /// Begins a call of a function, by its number, with its parameters as slots. Nothing runs until Run.
  [[nodiscard]] EnterStatus Enter(std::uint32_t _functionNumber, std::span<const std::uint64_t> _arguments) noexcept;

  /// Runs the call that was entered until it returns, the instance ends or faults, or at least `_stepBudget` more
  /// steps have been counted. The budget is looked at where steps are charged — after a jump, a call, a return and an
  /// instruction that works on a block — so a run may count more than its budget, by what lies before the next such
  /// instruction. A budget of zero runs nothing. Pausing changes nothing the instance could see.
  [[nodiscard]] RunResult Run(std::uint64_t _stepBudget) noexcept;

  [[nodiscard]] InstanceState State() const noexcept;

  /// The steps counted since the instance started: one for each instruction it has run, and the length of each
  /// block an instruction worked on. The same on every machine for the same component and the same calls.
  [[nodiscard]] std::uint64_t StepCount() const noexcept;

private:
  // One call that has not returned. The interpreter keeps these, and never the instance's memory.
  struct Frame
  {
    std::uint64_t firstSlot = 0;         // where this call's slots begin, among the instance's frame slots
    std::uint32_t functionNumber = 0;    // the function running in this frame, from 1
    std::uint32_t returnInstruction = 0; // where the caller goes on, in its own function
    std::uint16_t resultSlot = 0;        // the caller's slot for what this call returns
  };

  Instance() noexcept = default;

  [[nodiscard]] bool PushFrame(std::uint32_t _functionNumber, const std::uint64_t* _arguments, std::uint32_t _returnInstruction,
                               std::uint16_t _resultSlot) noexcept;
  [[nodiscard]] bool IsInsideMemory(std::uint64_t _address, std::uint64_t _byteCount) const noexcept;
  [[nodiscard]] bool IsWritable(std::uint64_t _address) const noexcept;

  const Component* m_component = nullptr;
  std::span<std::uint8_t> m_memory;
  std::uint64_t m_readOnlyBytes = 0;
  std::vector<std::uint64_t> m_frameSlots; // as many as the component declares, set aside at the start
  std::uint64_t m_usedSlotCount = 0;
  std::vector<Frame> m_frames;     // never more of them than frame slots, since every frame takes one
  std::uint32_t m_instruction = 0; // in the innermost frame's function: where a paused instance goes on
  std::uint64_t m_stepCount = 0;
  InstanceState m_state = InstanceState::Idle;
  FaultReport m_fault;
  std::uint32_t m_endNumber = 0;
};

} // namespace Neuron::Runtime
