// Runtime/Instance.h
//
// An instance: one or more components that run together, each with its own memory, its own handles and its own
// frame slots, joined by fused links (Design/Components.md, "Components and links", "Handles and protocol state" and
// "What a call carries"; ADR-006, ADR-009). The interpreter of one component is Runtime/Member.h. What is here is
// everything between components: what each handle leads to and the state its protocol is in, the copying of a call's
// values, and the one counter of steps.
//
// Nothing runs before the first call. The program that embeds the runtime calls an operation a component exports,
// and runs the instance, a budget of steps at a time, until the call has returned. An instance holds no state
// outside itself and reaches nothing: every import of every component is bound, when the instance starts, to an
// interface another of its components exports or to one the embedding program provides (AGENTS.md R19). A call of a
// provided interface comes out of Run as bytes, and the answer goes back in as bytes.
#pragma once

#include "Crypto/Hash256.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Runtime/CallValues.h"
#include "Runtime/Component.h"
#include "Runtime/Member.h"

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
  std::uint64_t frameSlotCountMax = 0; // for each component
};

/// What an import is bound to.
enum class ImportTarget : std::uint32_t
{
  Component, // an interface another component of the instance exports: a fused link
  Provided   // an interface the program that embeds the runtime provides
};

/// The far side of one import. A component names what it needs, and whoever starts the instance says here what it
/// gets: the runtime looks nothing up by name (AGENTS.md R19).
struct ImportBinding
{
  ImportTarget target = ImportTarget::Provided;
  std::uint32_t index = 0;          // which component of the instance, or which of the provided interfaces
  std::uint32_t interfaceIndex = 0; // Component: the exported interface's place in that component's list. Provided: zero
};

/// One component of an instance, as whoever starts the instance hands it in.
struct InstanceComponent
{
  const Component* component = nullptr;   // outlives the instance
  std::span<std::uint8_t> memory;         // exactly as many bytes as the component declares, all zero, the caller's to keep
  std::span<const ImportBinding> imports; // one for each import, in the order the imports stand in the component's list
};

/// An interface the embedding program provides, named by the hash of its description.
struct ProvidedInterface
{
  Crypto::Hash256 hash{};
  std::uint64_t messageBytesMax = 0; // the largest message it takes; a call with more is rejected as too large
};

enum class StartFault : std::uint32_t
{
  None = 0,
  NoComponent,         // an instance of nothing
  MemoryWrongSize,     // the memory handed in is not the size the component declares
  FrameSlotsOverLimit, // the component declares more frame slots than this machine allows
  WrongImportCount,    // not one binding for each import
  NoSuchTarget,        // a binding that names no component, no exported interface or no provided interface
  InterfaceMismatch,   // a binding to an interface that is not the one imported
  SplittableNotBuilt,  // a component imports or exports across a splittable link, which this runtime does not carry yet
  HandleValuesNotBuilt // an interface passes handles as values, which this runtime does not carry yet
};

enum class InstanceState : std::uint32_t
{
  Idle,       // in no call: one can be entered
  InCall,     // in a call, running or paused
  CallingOut, // in a call, and waiting for the answer to one it made of a provided interface
  Ended,      // ended in good order, by `end`
  Faulted     // stopped as a fault
};

/// What stopped an instance (Design/Components.md, "The instructions"): the kind, and the component, the function
/// and the instruction it happened at. The number is the app's own, from `stop`, and is zero for every other kind.
struct FaultReport
{
  PCode::FaultKind kind = PCode::FaultKind::None;
  std::uint32_t componentIndex = 0;   // from 0, in the order the components were handed in
  std::uint32_t functionNumber = 0;   // from 1
  std::uint32_t instructionIndex = 0; // from 0, counted from the function's first instruction
  std::uint32_t stopNumber = 0;
};

enum class EnterStatus : std::uint32_t
{
  Entered,
  NotIdle,            // the instance is in a call, or has ended or faulted
  NoSuchComponent,    // a number that is not a component of the instance
  NoSuchFunction,     // a number that is not in the component's table
  WrongArgumentCount, // not as many arguments as the function has parameters
  NoSuchOperation,    // not an interface the component exports, or not an operation of it
  Rejected,           // the message is not the operation's values, or they do not fit the component's call area
  Faulted             // the function's frame did not fit in the frame slots, and the instance has stopped
};

/// What became of an answer handed to AnswerPending. Only Delivered changes anything.
enum class AnswerStatus : std::uint32_t
{
  Delivered,
  NoCallPending,   // the instance is not waiting for an answer
  NotAnOutcome,    // a number that is not one of the fixed outcomes
  UnknownNotBuilt, // an outcome that leaves the effect unknown, which this runtime does not carry yet
  BadAnswer        // bytes that are not the operation's results, or bytes with an outcome that has no results
};

enum class RunStatus : std::uint32_t
{
  NotInCall, // nothing was entered, so nothing ran
  Paused,    // the budget ran out; the instance is intact and goes on from where it was
  CallsOut,  // a component called a provided interface: PendingCall says what, and AnswerPending takes the answer
  Returned,  // the call that was entered has returned
  Ended,
  Faulted
};

struct RunResult
{
  RunStatus status = RunStatus::NotInCall;
  // Returned: for an operation, the outcome and its detail as `calli` leaves them in a slot, and for a function
  // entered by its number, what it returned (zero if nothing). Ended: the number from `end`.
  std::uint64_t value = 0;
  FaultReport fault; // Faulted: what happened and where
};

/// A call a component made of a provided interface, as the embedding program sees it.
struct OutgoingCall
{
  std::uint32_t componentIndex = 0;      // who called
  std::uint32_t handleNumber = 0;        // on which of its handles
  std::uint32_t providedIndex = 0;       // which provided interface that handle leads to
  std::uint32_t operation = 0;           // the operation's place in the interface, from 0
  std::span<const std::uint8_t> message; // the call's values, in the interface's encoding
};

class Instance
{
public:
  /// Starts an instance. Everything is checked before anything is written: each component's memory and frame
  /// slots, and each binding against the interface it is for. Then each component's memory image is written at the
  /// start of its memory. The components, their memory and nothing else must outlive the instance.
  [[nodiscard]] static std::expected<Instance, StartFault> Start(std::span<const InstanceComponent> _components,
                                                                 std::span<const ProvidedInterface> _provided,
                                                                 const InstanceLimits& _limits) noexcept;

  Instance(Instance&&) noexcept = default;
  Instance& operator=(Instance&&) noexcept = default;
  Instance(const Instance&) = delete;
  Instance& operator=(const Instance&) = delete;
  ~Instance() = default;

  /// Begins a call of an operation a component exports, with the call's values as a message. Nothing runs until
  /// Run. A message that is refused leaves the instance as it was, and `_outDetail` says why. Whoever calls holds
  /// the handle and its protocol state: the instance keeps no state for a caller outside it.
  [[nodiscard]] EnterStatus Call(std::uint32_t _componentIndex, std::uint32_t _interfaceIndex, std::uint32_t _operation,
                                 std::span<const std::uint8_t> _message, PCode::Detail& _outDetail) noexcept;

  /// Begins a call of a function by its number, with its parameters as slots. This is the runtime's own door, for
  /// what has no interface: no component and no message reaches it.
  [[nodiscard]] EnterStatus Enter(std::uint32_t _componentIndex, std::uint32_t _functionNumber,
                                  std::span<const std::uint64_t> _arguments) noexcept;

  /// Runs the call that was entered until it returns, the instance ends or faults, a component calls a provided
  /// interface, or at least `_stepBudget` more steps have been counted. The budget is looked at where steps are
  /// charged — after a jump, a call, a return and an instruction that works on a block — so a run may count more
  /// than its budget, by what lies before the next such instruction. A budget of zero runs nothing. Pausing changes
  /// nothing the instance could see.
  [[nodiscard]] RunResult Run(std::uint64_t _stepBudget) noexcept;

  /// The call that Run stopped at with CallsOut. The message is the instance's and is good until the call is
  /// answered.
  [[nodiscard]] OutgoingCall PendingCall() const noexcept;

  /// Answers the pending call with one of the fixed outcomes and a detail (ADR-009). The results, as bytes in the
  /// interface's encoding, come with an outcome whose effect is *done* and with no other; the handle goes to the
  /// state its protocol names for that effect. The detail reaches the caller as it is, NeuronCore's own details
  /// included, since a provided interface is the runtime's own side. An answer that is refused changes nothing:
  /// the call is still pending, and the component never sees it. An outcome that leaves the effect unknown is
  /// refused for now, because what a handle allows after one belongs to a splittable link.
  [[nodiscard]] AnswerStatus AnswerPending(PCode::Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer) noexcept;

  /// The results of the operation that has returned, in the interface's encoding. Good until the next call is
  /// entered, and empty unless the outcome's effect was *done*.
  [[nodiscard]] std::span<const std::uint8_t> AnswerBytes() const noexcept;

  [[nodiscard]] InstanceState State() const noexcept;

  /// The steps counted since the instance started: one for each instruction it has run, the length of each block
  /// an instruction worked on, and the bytes of each message and answer a call of its own carried. The same on every
  /// machine for the same components and the same calls.
  [[nodiscard]] std::uint64_t StepCount() const noexcept;

private:
  // What a component was handed for one import (Design/Components.md, "Handles and protocol state").
  struct Handle
  {
    std::uint32_t interfaceIndex = 0; // the import's place in the component's own list
    ImportBinding binding;
    std::uint8_t state = 0; // of its protocol; STATE_CLOSED once it is closed
  };

  // A call across an interface that has not been answered.
  struct CallRecord
  {
    bool hasCaller = false;           // false for a call that came from outside the instance
    std::uint32_t caller = 0;         // the component that made it
    std::uint32_t callerFunction = 0; // where its `calli` is, for a fault found when the answer is delivered
    std::uint32_t callerInstruction = 0;
    std::uint16_t resultSlot = 0;      // the `calli`'s a
    std::uint32_t handleNumber = 0;    // from 1
    std::uint32_t callerInterface = 0; // the interface the `calli` named, in the caller's list
    std::uint32_t operation = 0;
    bool hasCallee = false;                 // false for a call of a provided interface
    std::uint32_t callee = 0;               // the component that carries it out, or the provided interface
    std::uint32_t calleeInterface = 0;      // the exported interface, in the callee's list
    std::vector<std::uint64_t> calleeSlots; // what the exported function was called with: the runtime's own copy
  };

  Instance() noexcept = default;

  [[nodiscard]] RunResult StopAsFault(std::uint32_t _componentIndex, PCode::FaultKind _kind, std::uint32_t _functionNumber,
                                      std::uint32_t _instructionIndex, std::uint32_t _stopNumber) noexcept;

  // Each returns true when the instance goes on running, and false when Run has a result to give.
  [[nodiscard]] bool BeginCall(const MemberRun& _run, RunResult& _outResult) noexcept;
  [[nodiscard]] bool FinishCall(const MemberRun& _run, RunResult& _outResult) noexcept;

  // Makes the frame of a function a component is entered at, and counts its slots as a call counts them. False when
  // the frame does not fit.
  [[nodiscard]] bool EnterFunction(std::uint32_t _componentIndex, std::uint32_t _functionNumber,
                                   std::span<const std::uint64_t> _arguments) noexcept;

  // Hands the innermost call's answer to the component that made it, with the detail as the caller is to see it.
  // Everything is checked first: when the answer is not None, nothing has changed and the call is still the innermost.
  [[nodiscard]] CallFault DeliverAnswer(PCode::Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer) noexcept;
  RunResult StopAtCaller(CallFault _fault) noexcept;

  std::vector<Member> m_members;
  std::vector<std::vector<Handle>> m_handles; // for each member, its handles; handle number n is at n - 1
  std::vector<ProvidedInterface> m_provided;
  std::vector<CallRecord> m_calls;   // innermost last; never more than one for each member, and one from outside
  std::vector<std::uint8_t> m_bytes; // the message or the answer in hand
  std::uint32_t m_current = 0;       // the member that runs
  std::uint64_t m_stepCount = 0;
  InstanceState m_state = InstanceState::Idle;
  FaultReport m_fault;
  std::uint32_t m_endNumber = 0;
};

} // namespace Neuron::Runtime
