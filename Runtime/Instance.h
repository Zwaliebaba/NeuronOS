// Runtime/Instance.h
//
// An instance: one or more components that run together, each with its own memory, its own handles and its own
// frame slots, joined by fused links (Design/Components.md, "Components and links", "Handles and protocol state" and
// "What a call carries"; ADR-006, ADR-009, ADR-046). The interpreter of one component is Runtime/Member.h. What is
// here is everything between components: what each handle leads to and the state its protocol is in, the copying of a
// call's values, and the one counter of steps.
//
// Nothing runs before the first call. The program that embeds the runtime calls an operation a component exports,
// and runs the instance, a budget of steps at a time, until the call has returned. An instance holds no state
// outside itself and reaches nothing: every import of every component is bound, when the instance starts, to an
// interface another of its components exports or to one the embedding program provides (AGENTS.md R19). A call of a
// provided interface comes out of Run as bytes, and the answer goes back in as bytes.
//
// A splittable link always leaves the instance: its far side is another instance, here or on another machine, and the
// embedding program carries the call there. An instance has no clock, no key and nothing durable, so the program
// holds the deadline, makes the intent and stores it, and the instance says what those are made from: how long the
// app will wait, which call this is, and whether it is the same call asked for again (AGENTS.md R20, R22). What the
// instance enforces is what an app may do about an outcome that is unknown.
#pragma once

#include "Crypto/Hash256.h"
#include "PCode/CallAttempt.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Runtime/CallValues.h"
#include "Runtime/Component.h"
#include "Runtime/HandleTable.h"
#include "Runtime/Member.h"

#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <span>
#include <vector>

namespace Neuron::Runtime
{

/// The ceilings of the machine an instance is started on (Design/Components.md, "Limits"). A component that declares
/// more is not started. The memory has no ceiling here, because whoever starts the instance provides it.
struct InstanceLimits
{
  std::uint64_t frameSlotCountMax = 0;      // for each component
  std::uint32_t receivedHandleCountMax = 0; // for each component: the handles it may hold beside those of its imports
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
  // The largest message it takes, with HANDLE_VALUE_BYTES for each handle beside it. A call with more is rejected as too
  // large. A handle whose write is unresolved keeps its message, so it is also the most each handle can keep.
  std::uint64_t messageBytesMax = 0;
};

/// A handle on its way between an instance and the embedding program, passed as a value. The program knows its
/// interface from the operation it goes with, and whether it is lent or given.
struct PassedHandle
{
  ImportBinding binding;
  std::uint8_t state = 0; // of its protocol
};

/// No deadline: for a call that is not made across a splittable link.
inline constexpr std::uint64_t DEADLINE_NONE = std::numeric_limits<std::uint64_t>::max();

/// What comes with a call from outside beside its message.
struct CallTerms
{
  std::uint64_t deadlineNanoseconds = DEADLINE_NONE; // on the embedding program's clock, which only moves forward
  std::span<const PassedHandle> handles;             // the handles the message passes, in order
};

enum class StartFault : std::uint32_t
{
  None = 0,
  NoComponent,           // an instance of nothing
  MemoryWrongSize,       // the memory handed in is not the size the component declares
  FrameSlotsOverLimit,   // the component declares more frame slots than this machine allows
  WrongImportCount,      // not one binding for each import
  NoSuchTarget,          // a binding that names no component, no exported interface or no provided interface
  InterfaceMismatch,     // a binding to an interface that is not the one imported
  SplittableInside,      // a splittable import bound to a component of the same instance: its far side is another instance
  FusedAcrossSplittable, // a splittable interface that passes handles of a fused one, whose calls take no deadline
  LentResult             // an operation that returns a handle that is only lent, for a call that is then over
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
  NoDeadline,         // an operation of a splittable interface, without a deadline
  Rejected,           // the message is not the operation's values, or they do not fit the component's call area
  Faulted             // the function's frame did not fit in the frame slots, and the instance has stopped
};

/// What became of an answer handed to AnswerPending. Only Delivered changes anything.
enum class AnswerStatus : std::uint32_t
{
  Delivered,
  NoCallPending,  // the instance is not waiting for an answer
  NotAnOutcome,   // a number that is not one of the fixed outcomes
  UnknownOnFused, // an outcome that leaves the effect unknown, for a call of a fused interface
  OnlyTheAttempt, // the call is a retry or a lookup, and the outcome says what became of the attempt, not of the write
  BadAnswer       // bytes and handles that are not the operation's results, or any with an outcome that has none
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
  std::uint64_t handleNumber = 0;        // on which of its handles
  std::uint32_t providedIndex = 0;       // which provided interface that handle leads to
  std::uint64_t tag = 0;                 // and which one of them, as the binding said
  std::uint32_t operation = 0;           // the operation's place in the interface, from 0
  std::span<const std::uint8_t> message; // the call's values, in the interface's encoding
  std::span<const PassedHandle> handles; // the handles among them, in the order they are met

  // The rest is for a call across a splittable link, and is zero for any other.
  std::uint64_t waitNanoseconds = 0; // how long the app will wait; PendingDeadline says until when
  // The two numbers that name the call, and that the embedding program derives a write's intent from: which call into
  // the instance is being served, counted from 1, and how many writes across splittable links came before this one while
  // serving it. A retry and a lookup have the numbers of the call they are about, which may have been made while serving
  // an earlier one.
  std::uint64_t entryNumber = 0;
  std::uint64_t callNumber = 0;
  PCode::CallAttempt attempt = PCode::CallAttempt::First;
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
  /// the handle and its protocol state: the instance keeps no state for a caller outside it. The handles that come
  /// with the message are lent for this call, or given: those are the component's own once the call is *done*.
  [[nodiscard]] EnterStatus Call(std::uint32_t _componentIndex, std::uint32_t _interfaceIndex, std::uint32_t _operation,
                                 std::span<const std::uint8_t> _message, PCode::Detail& _outDetail, const CallTerms& _terms = {}) noexcept;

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

  /// Until when the pending call may be waited for, given what the embedding program's clock says now: as long as the
  /// app asked for, and never longer than the call being served has left (AGENTS.md R22). DEADLINE_NONE when neither
  /// sets an end. The instance keeps no reading of the clock, and the app is told none.
  [[nodiscard]] std::uint64_t PendingDeadline(std::uint64_t _nowNanoseconds) const noexcept;

  /// Answers the pending call with one of the fixed outcomes and a detail (ADR-009). The results, as bytes in the
  /// interface's encoding, come with an outcome whose effect is *done* and with no other; the handle goes to the
  /// state its protocol names for that effect. The detail reaches the caller as it is, NeuronCore's own details
  /// included, since a provided interface is the runtime's own side. An answer that is refused changes nothing:
  /// the call is still pending, and the component never sees it.
  ///
  /// An outcome that leaves the effect unknown is taken for a call across a splittable link only. After one a write
  /// is unresolved, and its handle allows nothing but a retry, or a lookup after *needs checking*. The answer to a
  /// retry speaks of the write and not of the attempt: when an attempt could not be sent, or was turned away before
  /// the receiver looked for the intent, what became of the write is as unknown as before, and *timed out* or *needs
  /// checking* is the answer. The outcomes that can only be about the attempt are refused with OnlyTheAttempt
  /// (ADR-046).
  ///
  /// A lookup is answered in one of three ways and no other (ADR-116): an outcome whose effect is *done*, with the
  /// results; *not committed* with the detail NeverHappened; or *needs checking*, after which the write is as unresolved
  /// as it was.
  [[nodiscard]] AnswerStatus AnswerPending(PCode::Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer,
                                           std::span<const PassedHandle> _handles = {}) noexcept;

  /// The results of the operation that has returned, in the interface's encoding. Good until the next call is
  /// entered, and empty unless the outcome's effect was *done*.
  [[nodiscard]] std::span<const std::uint8_t> AnswerBytes() const noexcept;

  /// The handles among those results, in the order they are met. They are no longer the component's.
  [[nodiscard]] std::span<const PassedHandle> AnswerHandles() const noexcept;

  /// The answer to give a caller across a splittable link when the instance stopped while serving it, as `calli` leaves
  /// it in a slot (Design/Components.md, "Components and links"): *not committed* when the call had sent no write of
  /// its own across such a link, and otherwise *needs checking*, with the detail that says the other side faulted if it
  /// did. Zero unless the instance has ended or faulted.
  [[nodiscard]] std::uint64_t StoppedAnswer() const noexcept;

  [[nodiscard]] InstanceState State() const noexcept;

  /// The steps counted since the instance started: one for each instruction it has run, the length of each block
  /// an instruction worked on, and the bytes of each message and answer a call of its own carried. The same on every
  /// machine for the same components and the same calls.
  [[nodiscard]] std::uint64_t StepCount() const noexcept;

private:
  // One handle a call passes: its number on each side that has one.
  struct PassedNumbers
  {
    std::uint64_t callerNumber = 0;
    std::uint64_t calleeNumber = 0;
    PCode::HandleMode mode = PCode::HandleMode::None;
  };

  // A handle that is about to be written into a component's table.
  struct ArrivingHandle
  {
    std::shared_ptr<Endpoint> endpoint;
    std::uint16_t handleInterface = 0; // as the interface that is called names it
    HandleHolding holding = HandleHolding::Own;
  };

  // A call across an interface that has not been answered.
  struct CallRecord
  {
    bool hasCaller = false;           // false for a call that came from outside the instance
    std::uint32_t caller = 0;         // the component that made it
    std::uint32_t callerFunction = 0; // where its `calli` is, for a fault found when the answer is delivered
    std::uint32_t callerInstruction = 0;
    std::uint16_t resultSlot = 0;      // the `calli`'s a
    std::uint64_t handleNumber = 0;    // from 1
    PCode::ProtocolStep step;          // what the call does to that handle, from the state it was in
    std::uint32_t callerInterface = 0; // the interface the `calli` named, in the caller's list
    std::uint32_t operation = 0;
    bool hasCallee = false;                 // false for a call of a provided interface
    std::uint32_t callee = 0;               // the component that carries it out, or the provided interface
    std::uint32_t calleeInterface = 0;      // the exported interface, in the callee's list
    std::vector<std::uint64_t> calleeSlots; // what the exported function was called with: the runtime's own copy
    std::vector<PassedNumbers> passed;      // the handles the call passes, in order
    std::uint64_t tag = 0;                  // of the binding, for a call of a provided interface
    bool isSplittable = false;
    bool isWrite = false;
    PCode::CallAttempt attempt = PCode::CallAttempt::First;
    std::uint64_t waitNanoseconds = 0;
    std::uint64_t entryNumber = 0;
    std::uint64_t callNumber = 0;
  };

  Instance() noexcept = default;

  [[nodiscard]] RunResult StopAsFault(std::uint32_t _componentIndex, PCode::FaultKind _kind, std::uint32_t _functionNumber,
                                      std::uint32_t _instructionIndex, std::uint32_t _stopNumber) noexcept;

  // Each returns true when the instance goes on running, and false when Run has a result to give.
  [[nodiscard]] bool BeginCall(const MemberRun& _run, RunResult& _outResult) noexcept;
  [[nodiscard]] bool FinishCall(const MemberRun& _run, RunResult& _outResult) noexcept;

  // Lays the message in hand out in the called component, with numbers of its own for the handles. When the answer is
  // not None the call is refused for it, and nothing has been handed over.
  [[nodiscard]] PCode::Detail PassToCallee(CallRecord& _call, std::uint32_t& _outFunctionNumber) noexcept;

  // Makes the call the pending one, for the embedding program to answer.
  void CallOut(CallRecord _call, const Endpoint& _called) noexcept;

  // Makes the frame of a function a component is entered at, and counts its slots as a call counts them. False when
  // the frame does not fit.
  [[nodiscard]] bool EnterFunction(std::uint32_t _componentIndex, std::uint32_t _functionNumber,
                                   std::span<const std::uint64_t> _arguments) noexcept;

  // What a call, a retry or a lookup on this handle is refused for before its values are looked at, as `calli` leaves it in a
  // slot. Zero when it is not refused.
  [[nodiscard]] std::uint64_t RefusalBeforeValues(std::uint32_t _callerIndex, std::uint64_t _handleNumber, std::uint32_t _interfaceIndex,
                                                  std::uint32_t _operationIndex, PCode::CallAttempt _attempt) noexcept;

  // Whether the handles in m_handleValues may go with this call: None when they may.
  [[nodiscard]] PCode::Detail CheckPassedHandles(std::uint32_t _callerIndex, std::uint32_t _interfaceIndex, const Endpoint& _called,
                                                 std::uint64_t _handleNumber, bool _isOfUnresolvedWrite) noexcept;

  // True when the message and the handles in hand are those of the endpoint's unresolved write.
  [[nodiscard]] bool RepeatsUnresolvedWrite(std::uint32_t _callerIndex, const Endpoint& _called) noexcept;

  // Makes endpoints of the handles the embedding program passes, each held against the interface it is to be of.
  // m_handleValues lists what the operation expects.
  [[nodiscard]] PCode::Detail TakeFromOutside(const Component& _component, std::uint32_t _interfaceIndex,
                                              std::span<const PassedHandle> _handles, std::vector<ArrivingHandle>& _outArriving) noexcept;

  // Whether the results in m_handleValues are handles the called component may give, and what they lead to.
  [[nodiscard]] bool TakeResults(const CallRecord& _call, std::vector<ArrivingHandle>& _outArriving) noexcept;

  [[nodiscard]] std::vector<std::uint64_t> NumbersFor(std::uint32_t _componentIndex, std::size_t _count) const noexcept;
  void Receive(std::uint32_t _componentIndex, std::uint32_t _interfaceIndex, std::span<ArrivingHandle> _arriving) noexcept;

  // Ends what a call held in the called component's table: what was lent goes, and what was given stays only when the
  // call was done.
  void SettleCallee(const CallRecord& _call, bool _isDone) noexcept;

  // The same on the caller's side, and the state of the handle the call was made on.
  void SettleCaller(const CallRecord& _call, PCode::Outcome _outcome, std::uint32_t _detail) noexcept;

  // Records in the called handle that the outcome of this write is unknown. The message in hand goes with it.
  void KeepUnresolved(const CallRecord& _call, Endpoint& _called, PCode::Outcome _outcome, std::uint32_t _detail) noexcept;

  // Puts a handle in a state of its protocol. One that is closed leaves the table, unless it is an import's.
  void MoveHandle(std::uint32_t _componentIndex, std::uint64_t _number, std::uint8_t _state) noexcept;

  // Hands the innermost call's answer to the component that made it, with the detail as the caller is to see it.
  // Everything is checked first: when the answer is not None, nothing has changed and the call is still the innermost.
  [[nodiscard]] CallFault DeliverAnswer(PCode::Outcome _outcome, std::uint32_t _detail, std::span<const std::uint8_t> _answer,
                                        std::span<ArrivingHandle> _arriving) noexcept;
  RunResult StopAtCaller(CallFault _fault) noexcept;

  // Notes that a call into the instance begins.
  void BeginServing(std::uint64_t _deadlineNanoseconds) noexcept;

  std::vector<Member> m_members;
  std::vector<HandleTable> m_handles; // for each member, its handles
  std::vector<ProvidedInterface> m_provided;
  std::vector<CallRecord> m_calls;             // innermost last; never more than one for each member, and one from outside
  std::vector<std::uint8_t> m_bytes;           // the message or the answer in hand
  std::vector<HandleValue> m_handleValues;     // the handles that go with it, as the component that sent it numbers them
  std::vector<PassedHandle> m_outgoingHandles; // the same for the embedding program: of the pending call, or of the answer
  std::uint64_t m_endpointCount = 0;
  std::uint64_t m_deadlineNanoseconds = DEADLINE_NONE; // of the call from outside that is being served
  std::uint64_t m_entryNumber = 0;                     // of that call, from 1
  std::uint64_t m_writeCount = 0;                      // the writes made across splittable links while serving it
  bool m_hasSentWrite = false;                         // and whether one of them was a write that may have been sent
  std::uint32_t m_current = 0;                         // the member that runs
  std::uint64_t m_stepCount = 0;
  InstanceState m_state = InstanceState::Idle;
  FaultReport m_fault;
  std::uint32_t m_endNumber = 0;
};

} // namespace Neuron::Runtime
