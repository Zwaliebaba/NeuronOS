// Tests/RuntimeTests/SplittableLinkTests.cpp
//
// Calls across a splittable link, as far as the runtime carries them (Design/Components.md, "Handles and protocol
// state" and "Components and links"; Design/Failure.md, "Intents and safe retries"; ADR-046; AGENTS.md R20, R22, R27):
// the time to wait and the deadline it becomes, what a handle allows while the outcome of a write is unknown, what
// counts as the same call asked for again, which answers a retry may have, and what the caller of an instance is told
// when it breaks the interface or stops. The test stands in for the program that embeds the runtime, and so for
// everything on the far side.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Runtime/Instance.h"
#include "Tests/RuntimeTests/CallHelpers.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using PCode::Detail;
using PCode::FaultKind;
using PCode::Outcome;
using Runtime::AnswerStatus;
using Runtime::EnterStatus;
using Runtime::RunStatus;

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint64_t BASE = PCode::MEMORY_BASE_ADDRESS;

// The interface `Journal`, whose handle has two states: 0 shut, 1 open. Skim is a read that moves the state, so that
// it shows which way a read of unknown outcome goes.
constexpr std::string_view JOURNAL = R"pasm(
.interface Journal splittable import
  .states 2
  .operation Open write
    .protocol 0 1 0
  .operation Append write
    .protocol 1 1 1
    .param array 1 { u8*1 @0 }
    .result value u64
  .operation Read read
    .protocol 1 1 1
    .param value u64
    .result array 1 { u8*1 @0 }
  .operation Close write
    .protocol 1 closed 0
  .operation Skim read
    .protocol 1 0 1
.end
)pasm";

// The slots each operation passes after the handle: the time to wait, and one for each value.
constexpr std::uint32_t OPEN = 0;
constexpr std::uint32_t APPEND = 1;
constexpr std::uint32_t READ = 2;
constexpr std::uint32_t CLOSE = 3;
constexpr std::uint32_t SKIM = 4;
constexpr std::uint32_t OPERATION_COUNT = 5;

[[nodiscard]] constexpr std::uint32_t RetryOf(std::uint32_t _operation) noexcept
{
  return OPERATION_COUNT + _operation;
}

[[nodiscard]] constexpr std::uint32_t LookUpOf(std::uint32_t _operation) noexcept
{
  return (2 * OPERATION_COUNT) + _operation;
}

constexpr std::uint64_t JOURNAL_HANDLE = 1;
constexpr std::uint64_t SECOND_HANDLE = 2;
constexpr std::uint64_t WAIT = 1000;
constexpr std::uint64_t ENTRY = BASE;        // the bytes "entry one"
constexpr std::uint64_t RESULT = BASE + 512; // where Append's number and Read's bytes go
constexpr std::uint64_t COUNT = BASE + 768;

// An app that holds two journals, with a function that calls each operation and one that asks for it again
// and one that looks it up.
[[nodiscard]] std::string AppText()
{
  std::string text = ".version 1\n.memory 1024\n.frames 64\n" + std::string(JOURNAL) + std::string(JOURNAL) +
                     ".rodata\n.bytes \"entry one\"\n.data\n.bytes \"other one\"\n";
  for (const std::string_view instruction : {std::string_view("calli"), std::string_view("retryi"), std::string_view("lookupi")})
  {
    const std::string word = instruction == "calli" ? "Call" : instruction == "retryi" ? "Retry" : "LookUp";
    text += Stub(word + "Open", std::to_string(OPEN), 1, instruction);
    text += Stub(word + "Append", std::to_string(APPEND), 4, instruction);
    text += Stub(word + "Read", std::to_string(READ), 5, instruction);
    text += Stub(word + "Close", std::to_string(CLOSE), 1, instruction);
    text += Stub(word + "Skim", std::to_string(SKIM), 1, instruction);
  }
  // Two calls in one: skims the first journal and opens the second, and then a function that opens both. An operation is
  // written as its number, since the interface is in the list twice.
  text += R"pasm(
.function Both returns params 3 slots 9
    mov     s4, s0
    mov     s5, s2
    calli   s3, 4
    mov     s4, s1
    mov     s5, s2
    calli   s3, 0
    ret     s3
.end
.function OpenBoth returns params 3 slots 9
    mov     s4, s0
    mov     s5, s2
    calli   s3, 0
    mov     s4, s1
    mov     s5, s2
    calli   s3, 0
    ret     s3
.end
)pasm";
  return text;
}

constexpr std::uint32_t BOTH = (3 * OPERATION_COUNT) + 1;
constexpr std::uint32_t OPEN_BOTH = BOTH + 1;

[[nodiscard]] std::uint64_t Word(Outcome _outcome, Detail _detail = Detail::None)
{
  return PCode::MakeResultWord(_outcome, static_cast<std::uint32_t>(_detail));
}

void ExpectAnswer(AnswerStatus _expected, AnswerStatus _status)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_status));
}

void ExpectStatus(RunStatus _expected, const Runtime::RunResult& _result)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_result.status));
}

// The app, and the test on the far side of both its journals.
class App
{
public:
  App()
    : m_text(AppText()),
      m_group({{m_text, {Group::ToProvided(0), Runtime::ImportBinding{.index = 0, .tag = 77}}}},
              {Group::Provides{.part = 0, .interfaceIndex = 0, .messageBytesMax = 64}})
  {
  }

  [[nodiscard]] Group& Whole()
  {
    return m_group;
  }

  [[nodiscard]] Runtime::Instance& Instance()
  {
    return m_group.Instance();
  }

  // Enters a function that calls out, and says what the call was.
  [[nodiscard]] Runtime::OutgoingCall Out(std::uint32_t _operation, std::initializer_list<std::uint64_t> _arguments)
  {
    ExpectStatus(RunStatus::CallsOut, m_group.Call(0, _operation + 1, _arguments));
    return Instance().PendingCall();
  }

  // Answers the pending call and runs on: what the function returned, which is what the app was told.
  [[nodiscard]] std::uint64_t Answer(Outcome _outcome, Detail _detail = Detail::None, const Bytes& _answer = {})
  {
    ExpectAnswer(AnswerStatus::Delivered, Instance().AnswerPending(_outcome, static_cast<std::uint32_t>(_detail), _answer));
    const Runtime::RunResult result = Instance().Run(NO_BUDGET);
    ExpectStatus(RunStatus::Returned, result);
    return result.value;
  }

  // A call that comes back without leaving the instance.
  [[nodiscard]] std::uint64_t Inside(std::uint32_t _operation, std::initializer_list<std::uint64_t> _arguments)
  {
    return m_group.Returns(0, _operation + 1, _arguments);
  }

  void Open(std::uint64_t _handle = JOURNAL_HANDLE)
  {
    static_cast<void>(Out(OPEN, {_handle, WAIT}));
    Assert::AreEqual(DONE, Answer(Outcome::Done));
  }

  // Opens the journal and appends to it, and the answer never comes.
  void LeaveAppendUnknown(Outcome _outcome = Outcome::TimedOut, Detail _detail = Detail::None)
  {
    Open();
    static_cast<void>(Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(Word(_outcome, _detail), Answer(_outcome, _detail));
  }

  // The write is still unresolved: nothing but a retry is allowed, whatever the operation or its state.
  void ExpectUnresolved()
  {
    Assert::AreEqual(RejectedFor(Detail::Unresolved), Inside(OPEN, {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(RejectedFor(Detail::Unresolved), Inside(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::Unresolved), Inside(READ, {JOURNAL_HANDLE, WAIT, 0, RESULT, 4, COUNT}));
    Assert::AreEqual(RejectedFor(Detail::Unresolved), Inside(CLOSE, {JOURNAL_HANDLE, WAIT}));
  }

private:
  std::string m_text;
  Group m_group;
};

[[nodiscard]] Bytes NumberSeven()
{
  return {7, 0, 0, 0, 0, 0, 0, 0};
}

// A component behind a splittable export: what it does when it is called is in the first number it is given.
constexpr std::string_view SERVER = R"pasm(
.version 1
.memory 1024
.frames 32
.callarea 64
.interface Server splittable export
  .operation Serve write
    .param value u64
    .param value u64
    .result array 1 { u8*1 @0 }
    .export Serve
  .operation Truth write
    .result value bool
    .export Truth
  .operation Leave write
    .export Leave
.end
.interface Below splittable import
  .operation Put write
  .operation Get read
.end

; s1 what to do below first: 0 nothing, 1 a write, 2 a read. s2 what to return: zero divides by zero.
; s3 the room, s4 how much there is, s5 where the count goes
.function Serve returns params 6 slots 12
    jz      s1, below
    const32 s7, 1
    const32 s8, 500
    const32 s9, 2
    eq64    s9, s1, s9
    jnz     s9, read
    calli   s6, Below.Put
    jmp     below
read:
    calli   s6, Below.Get
below:
    addi64  s4, 1
    st32    s4, s5, 0
    const32 s10, 1
    divu64  s10, s10, s2
    ret     s2
.end

.function Truth returns params 2 slots 3
    const32 s2, 2
    st8     s2, s1, 0
    const32 s2, 1
    ret     s2
.end

.function Leave returns params 1 slots 2
    const32 s1, 3
    end     s1
.end
)pasm";

constexpr std::uint32_t SERVE = 0;
constexpr std::uint32_t TRUTH = 1;
constexpr std::uint32_t LEAVE = 2;
constexpr std::uint64_t DEADLINE = 1'000'000;

[[nodiscard]] Group Server()
{
  return Group({{SERVER, {Group::ToProvided(0)}}}, {Group::Provides{.part = 0, .interfaceIndex = 1}});
}

[[nodiscard]] Bytes ServeMessage(std::uint8_t _below, std::uint8_t _returns)
{
  return {_below, 0, 0, 0, 0, 0, 0, 0, _returns, 0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0};
}

[[nodiscard]] EnterStatus CallIn(Group& _group, std::uint32_t _operation, const Bytes& _message,
                                 std::uint64_t _deadlineNanoseconds = DEADLINE)
{
  Detail detail = Detail::None;
  return _group.Instance().Call(0, 0, _operation, _message, detail,
                                Runtime::CallTerms{.deadlineNanoseconds = _deadlineNanoseconds, .handles = {}});
}

// Calls Serve, answers what it asks below, and says how the run ended.
[[nodiscard]] Runtime::RunResult Serve(Group& _group, std::uint8_t _below, std::uint8_t _returns, Outcome _answer)
{
  Assert::IsTrue(CallIn(_group, SERVE, ServeMessage(_below, _returns)) == EnterStatus::Entered);
  Runtime::RunResult result = _group.Instance().Run(NO_BUDGET);
  if (_below != 0)
  {
    ExpectStatus(RunStatus::CallsOut, result);
    ExpectAnswer(AnswerStatus::Delivered, _group.Instance().AnswerPending(_answer, 0, {}));
    result = _group.Instance().Run(NO_BUDGET);
  }
  return result;
}

} // namespace

TEST_CLASS(SplittableLinkTests)
{
public:
  TEST_METHOD(TheTimeToWaitIsBetweenTheHandleAndTheValues)
  {
    App app;
    app.Open();
    const std::uint64_t steps = app.Instance().StepCount();
    const Runtime::OutgoingCall call = app.Out(APPEND, {JOURNAL_HANDLE, 0x1234567890ABCDEFu, ENTRY, 9, RESULT});
    Assert::AreEqual(APPEND, call.operation);
    Assert::AreEqual(std::uint64_t{0x1234567890ABCDEFu}, call.waitNanoseconds);
    Assert::IsTrue(call.attempt == PCode::CallAttempt::First);
    const Bytes expected = {9, 0, 0, 0, 'e', 'n', 't', 'r', 'y', ' ', 'o', 'n', 'e'};
    Assert::IsTrue(std::ranges::equal(expected, call.message), L"the time to wait is not in the message");
    // The frame of eleven slots, five `mov`, the `calli` and the thirteen bytes: the time to wait costs nothing.
    Assert::AreEqual(steps + 11 + 6 + 13, app.Instance().StepCount());
    Assert::AreEqual(DONE, app.Answer(Outcome::Done, Detail::None, NumberSeven()));
    Assert::AreEqual(std::uint64_t{7}, app.Whole().U64At(0, RESULT));
  }

  TEST_METHOD(EachCallSaysWhichHandleOfTheInterfaceItIsOn)
  {
    App app;
    Assert::AreEqual(std::uint64_t{0}, app.Out(OPEN, {JOURNAL_HANDLE, WAIT}).tag);
    Assert::AreEqual(DONE, app.Answer(Outcome::Done));
    const Runtime::OutgoingCall second = app.Out(OPEN, {SECOND_HANDLE, WAIT});
    Assert::AreEqual(std::uint64_t{77}, second.tag);
    Assert::AreEqual(std::uint64_t{2}, second.handleNumber);
    Assert::AreEqual(DONE, app.Answer(Outcome::Done));
  }

  TEST_METHOD(ADeadlineIsNeverLaterThanTheOneBeingServed)
  {
    // Entered by the runtime itself, there is no call to inherit a deadline from, and the wait is all there is.
    App app;
    static_cast<void>(app.Out(OPEN, {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(std::uint64_t{5000 + WAIT}, app.Instance().PendingDeadline(5000));
    static_cast<void>(app.Answer(Outcome::Done));
    // A wait past the end of the clock is one without an end, and does not wrap.
    static_cast<void>(app.Out(SKIM, {JOURNAL_HANDLE, 0xFFFFFFFFFFFFFFFFu}));
    Assert::AreEqual(Runtime::DEADLINE_NONE, app.Instance().PendingDeadline(5000));

    // The server waits 500 below, while its own caller waits until 1,000,000.
    Group server = Server();
    Assert::IsTrue(CallIn(server, SERVE, ServeMessage(1, 1)) == EnterStatus::Entered);
    ExpectStatus(RunStatus::CallsOut, server.Instance().Run(NO_BUDGET));
    Assert::AreEqual(std::uint64_t{500}, server.Instance().PendingCall().waitNanoseconds);
    Assert::AreEqual(DEADLINE - 1, server.Instance().PendingDeadline(DEADLINE - 501));
    Assert::AreEqual(DEADLINE, server.Instance().PendingDeadline(DEADLINE - 500));
    Assert::AreEqual(DEADLINE, server.Instance().PendingDeadline(DEADLINE - 1));
    Assert::AreEqual(DEADLINE, server.Instance().PendingDeadline(DEADLINE + 1), L"it has passed, and is not put off");
  }

  TEST_METHOD(ACallAcrossASplittableLinkHasADeadline)
  {
    Group server = Server();
    Detail detail = Detail::None;
    Assert::IsTrue(server.Instance().Call(0, 0, SERVE, ServeMessage(0, 1), detail) == EnterStatus::NoDeadline);
    Assert::IsTrue(server.Instance().State() == Runtime::InstanceState::Idle);
    Assert::AreEqual(std::uint64_t{0}, server.Instance().StepCount());
  }

  TEST_METHOD(AnOutcomeThatIsKnownLeavesNothingToRetry)
  {
    App app;
    app.Open();
    for (const Outcome outcome : {Outcome::Unreachable, Outcome::Busy, Outcome::Conflict, Outcome::NotCommitted, Outcome::Rejected})
    {
      static_cast<void>(app.Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
      Assert::AreEqual(Word(outcome), app.Answer(outcome));
      Assert::AreEqual(RejectedFor(Detail::NothingToRetry), app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    }
    static_cast<void>(app.Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(Word(Outcome::NotYetSynced), app.Answer(Outcome::NotYetSynced, Detail::None, NumberSeven()));
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
  }

  TEST_METHOD(AWriteOfUnknownOutcomeStopsEverythingOnItsHandleAndOnNoOther)
  {
    for (const Outcome outcome : {Outcome::TimedOut, Outcome::NotConfirmed, Outcome::NeedsChecking})
    {
      App app;
      app.LeaveAppendUnknown(outcome);
      Assert::AreEqual(std::uint64_t{0}, app.Whole().U64At(0, RESULT));
      app.ExpectUnresolved();
      app.Open(SECOND_HANDLE);
    }
  }

  TEST_METHOD(AnUnknownOutcomeBringsNothingBack)
  {
    App app;
    app.Open();
    static_cast<void>(app.Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    ExpectAnswer(AnswerStatus::BadAnswer, app.Instance().AnswerPending(Outcome::TimedOut, 0, NumberSeven()));
    Assert::AreEqual(Word(Outcome::TimedOut), app.Answer(Outcome::TimedOut));
  }

  TEST_METHOD(ARetryIsTheSameCallUnderTheSameNumbers)
  {
    App app;
    app.Open(); // entry 1
    const Runtime::OutgoingCall first = app.Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT});
    Assert::AreEqual(std::uint64_t{2}, first.entryNumber);
    Assert::AreEqual(std::uint64_t{0}, first.callNumber);
    const Bytes message(first.message.begin(), first.message.end());
    static_cast<void>(app.Answer(Outcome::TimedOut));

    // It may wait for another time and put the result elsewhere, and as often as it is needed.
    for (const Outcome outcome : {Outcome::TimedOut, Outcome::NotConfirmed, Outcome::Done})
    {
      const Runtime::OutgoingCall again = app.Out(RetryOf(APPEND), {JOURNAL_HANDLE, 5 * WAIT, ENTRY, 9, RESULT + 8});
      Assert::IsTrue(again.attempt == PCode::CallAttempt::Retry);
      Assert::AreEqual(5 * WAIT, again.waitNanoseconds);
      Assert::AreEqual(std::uint64_t{2}, again.entryNumber, L"it was made while serving the second call");
      Assert::AreEqual(std::uint64_t{0}, again.callNumber);
      Assert::IsTrue(std::ranges::equal(message, again.message));
      const Bytes answer = outcome == Outcome::Done ? NumberSeven() : Bytes{};
      Assert::AreEqual(Word(outcome), app.Answer(outcome, Detail::None, answer));
    }
    Assert::AreEqual(std::uint64_t{0}, app.Whole().U64At(0, RESULT));
    Assert::AreEqual(std::uint64_t{7}, app.Whole().U64At(0, RESULT + 8));
    // Resolved: the handle is open, as Append leaves it, and there is nothing more to ask for.
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    static_cast<void>(app.Out(CLOSE, {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(DONE, app.Answer(Outcome::Done));
  }

  TEST_METHOD(AReadDoesNotMoveTheNumbersOfTheWritesAfterIt)
  {
    // How often a component reads or waits may differ when the same call is served again after a crash (ADR-116).
    App app;
    app.Open();
    ExpectStatus(RunStatus::CallsOut, app.Whole().Call(0, BOTH, {JOURNAL_HANDLE, SECOND_HANDLE, WAIT}));
    Assert::AreEqual(std::uint64_t{0}, app.Instance().PendingCall().callNumber);
    ExpectAnswer(AnswerStatus::Delivered, app.Instance().AnswerPending(Outcome::Done, 0, {}));
    ExpectStatus(RunStatus::CallsOut, app.Instance().Run(NO_BUDGET));
    Assert::AreEqual(std::uint64_t{0}, app.Instance().PendingCall().callNumber);
  }

  TEST_METHOD(WritesAreNumberedWithinTheCallBeingServed)
  {
    App app;
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), app.Inside(CLOSE, {JOURNAL_HANDLE, WAIT}));
    ExpectStatus(RunStatus::CallsOut, app.Whole().Call(0, OPEN_BOTH, {JOURNAL_HANDLE, SECOND_HANDLE, WAIT}));
    Assert::AreEqual(std::uint64_t{2}, app.Instance().PendingCall().entryNumber);
    Assert::AreEqual(std::uint64_t{0}, app.Instance().PendingCall().callNumber);
    ExpectAnswer(AnswerStatus::Delivered, app.Instance().AnswerPending(Outcome::Done, 0, {}));
    ExpectStatus(RunStatus::CallsOut, app.Instance().Run(NO_BUDGET));
    Assert::AreEqual(std::uint64_t{2}, app.Instance().PendingCall().entryNumber);
    Assert::AreEqual(std::uint64_t{1}, app.Instance().PendingCall().callNumber);
    Assert::AreEqual(Word(Outcome::TimedOut), app.Answer(Outcome::TimedOut));
    // The retry comes while another call is served, and is no call of that one's: the next call is its first.
    const Runtime::OutgoingCall again = app.Out(RetryOf(OPEN), {SECOND_HANDLE, WAIT});
    Assert::AreEqual(std::uint64_t{2}, again.entryNumber);
    Assert::AreEqual(std::uint64_t{1}, again.callNumber);
    Assert::AreEqual(DONE, app.Answer(Outcome::Done));
    Assert::AreEqual(std::uint64_t{4}, app.Out(CLOSE, {JOURNAL_HANDLE, WAIT}).entryNumber);
    Assert::AreEqual(std::uint64_t{0}, app.Instance().PendingCall().callNumber);
  }

  TEST_METHOD(ARetryResolvesTheHandleToTheStateItsProtocolNames)
  {
    // Close: done closes the handle, and no effect leaves it shut.
    for (const bool isDone : {true, false})
    {
      App app;
      app.Open();
      static_cast<void>(app.Out(CLOSE, {JOURNAL_HANDLE, WAIT}));
      static_cast<void>(app.Answer(Outcome::TimedOut));
      static_cast<void>(app.Out(RetryOf(CLOSE), {JOURNAL_HANDLE, WAIT}));
      const Outcome outcome = isDone ? Outcome::Done : Outcome::Conflict;
      Assert::AreEqual(Word(outcome), app.Answer(outcome));
      if (isDone)
      {
        Assert::AreEqual(RejectedFor(Detail::Closed), app.Inside(OPEN, {JOURNAL_HANDLE, WAIT}));
      }
      else
      {
        Assert::AreEqual(RejectedFor(Detail::OutOfOrder), app.Inside(CLOSE, {JOURNAL_HANDLE, WAIT}));
        app.Open();
      }
    }
  }

  TEST_METHOD(ARetryThatDiffersIsRefusedAndTheWriteStaysUnresolved)
  {
    App app;
    app.LeaveAppendUnknown();
    // Another operation; bytes that differ, fewer of them, and more than the far side takes.
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(RetryOf(CLOSE), {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(RetryOf(READ), {JOURNAL_HANDLE, WAIT, 0, RESULT, 4, COUNT}));
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY + 1, 9, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 8, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 100, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), app.Inside(RetryOf(APPEND), {SECOND_HANDLE, WAIT, ENTRY, 9, RESULT}));
    app.ExpectUnresolved();
    // The same bytes from another place are the same call.
    for (std::size_t index = 0; index < 9; ++index)
    {
      app.Whole().Memory(0)[256 + index] = app.Whole().Memory(0)[index];
    }
    Assert::IsTrue(app.Out(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, BASE + 256, 9, RESULT}).attempt == PCode::CallAttempt::Retry);
    Assert::AreEqual(DONE, app.Answer(Outcome::Done, Detail::None, NumberSeven()));
  }

  TEST_METHOD(ARetryWithAResultOutsideTheMemoryStopsTheInstance)
  {
    App app;
    app.LeaveAppendUnknown();
    const Runtime::RunResult result = app.Whole().Call(0, RetryOf(APPEND) + 1, {JOURNAL_HANDLE, WAIT, ENTRY, 9, BASE + 1020});
    ExpectFaultAt(result, FaultKind::OutsideMemory, RetryOf(APPEND) + 1, 5);
  }

  TEST_METHOD(AnAnswerAboutTheAttemptIsNoAnswerToARetry)
  {
    App app;
    app.LeaveAppendUnknown();
    static_cast<void>(app.Out(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    const std::uint64_t steps = app.Instance().StepCount();
    // Each promises that nothing happened, and can only mean this attempt.
    for (const Outcome outcome : {Outcome::Unreachable, Outcome::Busy, Outcome::WaitingForApproval, Outcome::UnsupportedVersion})
    {
      ExpectAnswer(AnswerStatus::OnlyTheAttempt, app.Instance().AnswerPending(outcome, 0, {}));
    }
    for (const Detail detail : {Detail::CapabilityInvalid, Detail::CapabilityExpired, Detail::CapabilityRevoked})
    {
      ExpectAnswer(AnswerStatus::OnlyTheAttempt, app.Instance().AnswerPending(Outcome::Rejected, static_cast<std::uint32_t>(detail), {}));
    }
    Assert::AreEqual(steps, app.Instance().StepCount());
    // What it is told instead is that the write is as unknown as before, and it may be told why.
    Assert::AreEqual(Word(Outcome::TimedOut, Detail::CapabilityRevoked), app.Answer(Outcome::TimedOut, Detail::CapabilityRevoked));
    app.ExpectUnresolved();
    // The receiver's own answer to the write is one, a refusal included.
    static_cast<void>(app.Out(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::BadValue), app.Answer(Outcome::Rejected, Detail::BadValue));
    static_cast<void>(app.Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(DONE, app.Answer(Outcome::Done, Detail::None, NumberSeven()));
  }

  TEST_METHOD(AWriteThatNeedsCheckingIsNeverSentAgain)
  {
    App app;
    app.LeaveAppendUnknown(Outcome::NeedsChecking, Detail::Faulted);
    const std::uint64_t same = Word(Outcome::NeedsChecking, Detail::Faulted);
    Assert::AreEqual(same, app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    // Nothing about the call is looked at, since nothing is sent.
    Assert::AreEqual(same, app.Inside(RetryOf(CLOSE), {JOURNAL_HANDLE, WAIT}));
    app.ExpectUnresolved();

    // It may become so by a retry.
    App later;
    later.LeaveAppendUnknown();
    static_cast<void>(later.Out(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(Word(Outcome::NeedsChecking), later.Answer(Outcome::NeedsChecking));
    Assert::AreEqual(Word(Outcome::NeedsChecking), later.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
  }

  TEST_METHOD(ALookUpIsAboutTheSameCallUnderTheSameNumbers)
  {
    App app;
    app.Open();
    const Runtime::OutgoingCall first = app.Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT});
    const Bytes message(first.message.begin(), first.message.end());
    static_cast<void>(app.Answer(Outcome::NeedsChecking));

    // It may be asked as often as the answer is that nobody knows yet, and each time the write stays unresolved.
    for (std::uint32_t count = 0; count < 3; ++count)
    {
      const Runtime::OutgoingCall lookUp = app.Out(LookUpOf(APPEND), {JOURNAL_HANDLE, 5 * WAIT, ENTRY, 9, RESULT + 8});
      Assert::IsTrue(lookUp.attempt == PCode::CallAttempt::LookUp);
      Assert::AreEqual(5 * WAIT, lookUp.waitNanoseconds);
      Assert::AreEqual(std::uint64_t{2}, lookUp.entryNumber, L"the write was made while serving the second call");
      Assert::AreEqual(std::uint64_t{0}, lookUp.callNumber);
      Assert::IsTrue(std::ranges::equal(message, lookUp.message));
      Assert::AreEqual(Word(Outcome::NeedsChecking, Detail::StillUnknown), app.Answer(Outcome::NeedsChecking, Detail::StillUnknown));
      app.ExpectUnresolved();
      Assert::AreEqual(Word(Outcome::NeedsChecking, Detail::StillUnknown),
                       app.Inside(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}), L"and is not retried either");
    }
    static_cast<void>(app.Out(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT + 8}));
    Assert::AreEqual(DONE, app.Answer(Outcome::Done, Detail::None, NumberSeven()));
    Assert::AreEqual(std::uint64_t{0}, app.Whole().U64At(0, RESULT));
    Assert::AreEqual(std::uint64_t{7}, app.Whole().U64At(0, RESULT + 8), L"it happened, and this is the reply");
    // Resolved, and a call made now has numbers of its own.
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), app.Inside(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(std::uint64_t{0}, app.Out(CLOSE, {JOURNAL_HANDLE, WAIT}).callNumber);
    Assert::AreEqual(DONE, app.Answer(Outcome::Done));
  }

  TEST_METHOD(AWriteThatNeverHappenedLeavesTheHandleAsItsProtocolSays)
  {
    // Close: with no effect the journal is shut and can be opened again.
    App app;
    app.Open();
    static_cast<void>(app.Out(CLOSE, {JOURNAL_HANDLE, WAIT}));
    static_cast<void>(app.Answer(Outcome::NeedsChecking));
    static_cast<void>(app.Out(LookUpOf(CLOSE), {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(Word(Outcome::NotCommitted, Detail::NeverHappened), app.Answer(Outcome::NotCommitted, Detail::NeverHappened));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), app.Inside(CLOSE, {JOURNAL_HANDLE, WAIT}));
    app.Open();
  }

  TEST_METHOD(ALookUpHasThreeAnswersAndNoOther)
  {
    App app;
    app.LeaveAppendUnknown(Outcome::NeedsChecking);
    static_cast<void>(app.Out(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    const std::uint64_t steps = app.Instance().StepCount();
    // *Timed out* would allow a retry, and each that promises that nothing happened would free the handle.
    for (std::uint32_t number = PCode::OUTCOME_FIRST; number <= PCode::OUTCOME_LAST; ++number)
    {
      const Outcome outcome = static_cast<Outcome>(number);
      if (PCode::EffectOf(outcome) == PCode::Effect::Done || outcome == Outcome::NeedsChecking)
      {
        continue;
      }
      for (const Detail detail : {Detail::None, Detail::CapabilityRevoked, Detail::StillUnknown, Detail::NeverHappened})
      {
        if (outcome != Outcome::NotCommitted || detail != Detail::NeverHappened)
        {
          ExpectAnswer(AnswerStatus::OnlyTheAttempt, app.Instance().AnswerPending(outcome, static_cast<std::uint32_t>(detail), {}));
        }
      }
    }
    Assert::AreEqual(steps, app.Instance().StepCount());
    // It may be told why nobody could say.
    Assert::AreEqual(Word(Outcome::NeedsChecking, Detail::CapabilityRevoked),
                     app.Answer(Outcome::NeedsChecking, Detail::CapabilityRevoked));
    app.ExpectUnresolved();
  }

  TEST_METHOD(OnlyAWriteThatNeedsCheckingIsLookedUp)
  {
    App app;
    app.Open();
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), app.Inside(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    static_cast<void>(app.Out(APPEND, {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    static_cast<void>(app.Answer(Outcome::TimedOut));
    // A retry gets the same answer, and does the work where there is none yet.
    Assert::AreEqual(RejectedFor(Detail::RetryAllowed), app.Inside(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    app.ExpectUnresolved();
    static_cast<void>(app.Out(RetryOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    static_cast<void>(app.Answer(Outcome::NeedsChecking));

    // Another write is not this one, and asking about it moves nothing.
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(LookUpOf(CLOSE), {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY + 1, 9, RESULT}));
    Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Inside(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 100, RESULT}));
    app.ExpectUnresolved();
    static_cast<void>(app.Out(LookUpOf(APPEND), {JOURNAL_HANDLE, WAIT, ENTRY, 9, RESULT}));
    Assert::AreEqual(DONE, app.Answer(Outcome::Done, Detail::None, NumberSeven()));
  }

  TEST_METHOD(AReadThatIsNotAnsweredLeavesNothingToResolve)
  {
    App app;
    app.Open();
    static_cast<void>(app.Out(READ, {JOURNAL_HANDLE, WAIT, 0, RESULT, 4, COUNT}));
    Assert::AreEqual(Word(Outcome::TimedOut), app.Answer(Outcome::TimedOut));
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), app.Inside(RetryOf(READ), {JOURNAL_HANDLE, WAIT, 0, RESULT, 4, COUNT}));
    // Skim would have shut the journal. Unanswered it leaves it open, as one that did nothing does.
    static_cast<void>(app.Out(SKIM, {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(Word(Outcome::NeedsChecking), app.Answer(Outcome::NeedsChecking));
    static_cast<void>(app.Out(SKIM, {JOURNAL_HANDLE, WAIT}));
    Assert::AreEqual(DONE, app.Answer(Outcome::Done));
    Assert::AreEqual(RejectedFor(Detail::OutOfOrder), app.Inside(SKIM, {JOURNAL_HANDLE, WAIT}));
  }

  TEST_METHOD(AnExportedFunctionMayNotKnowWhatBecameOfItsCall)
  {
    // A component whose own write is unresolved says so to its caller, which is what a retry is for.
    Group server = Server();
    for (const Outcome outcome : {Outcome::TimedOut, Outcome::NotConfirmed, Outcome::NeedsChecking, Outcome::Busy})
    {
      const Runtime::RunResult result = Serve(server, 0, static_cast<std::uint8_t>(outcome), Outcome::Done);
      ExpectStatus(RunStatus::Returned, result);
      Assert::AreEqual(Word(outcome), result.value);
      Assert::IsTrue(server.Instance().AnswerBytes().empty());
    }
  }

  TEST_METHOD(AnAnswerThatBreaksTheInterfaceIsToldToTheCaller)
  {
    // Serve says it returns one byte more than there is room for. Nothing was sent below, so nothing happened.
    Group server = Server();
    const Runtime::RunResult large = Serve(server, 0, 1, Outcome::Done);
    ExpectStatus(RunStatus::Returned, large);
    Assert::AreEqual(RejectedFor(Detail::ResultTooLarge), large.value);
    Assert::IsTrue(server.Instance().AnswerBytes().empty());
    // A number that is no outcome, and a bool that is neither.
    Assert::AreEqual(RejectedFor(Detail::BadValue), Serve(server, 0, 99, Outcome::Done).value);
    Assert::IsTrue(CallIn(server, TRUTH, {}) == EnterStatus::Entered);
    Assert::AreEqual(RejectedFor(Detail::BadValue), server.Instance().Run(NO_BUDGET).value);
    // Once a write has gone below, *rejected* would not be true.
    Assert::AreEqual(Word(Outcome::NeedsChecking, Detail::ResultTooLarge), Serve(server, 1, 1, Outcome::Done).value);
    // And the instance still serves: the next call begins with nothing sent.
    Assert::AreEqual(RejectedFor(Detail::ResultTooLarge), Serve(server, 0, 1, Outcome::Done).value);
  }

  TEST_METHOD(TheRuntimeAnswersForAnInstanceThatStopped)
  {
    const auto answerAfter = [](std::uint8_t _below, Outcome _outcome)
    {
      Group server = Server();
      ExpectFaultAt(Serve(server, _below, 0, _outcome), FaultKind::DivisionByZero, 1, 12);
      return server.Instance().StoppedAnswer();
    };
    const std::uint64_t nothingHappened = Word(Outcome::NotCommitted, Detail::Faulted);
    const std::uint64_t mayHave = Word(Outcome::NeedsChecking, Detail::Faulted);
    Assert::AreEqual(nothingHappened, answerAfter(0, Outcome::Done));
    Assert::AreEqual(nothingHappened, answerAfter(2, Outcome::Done), L"a read is no write");
    Assert::AreEqual(nothingHappened, answerAfter(1, Outcome::Unreachable), L"it was never sent");
    Assert::AreEqual(nothingHappened, answerAfter(1, Outcome::WaitingForApproval));
    for (const Outcome outcome : {Outcome::Done, Outcome::NotYetSynced, Outcome::Conflict, Outcome::TimedOut})
    {
      Assert::AreEqual(mayHave, answerAfter(1, outcome));
    }

    // An instance that ended has not answered its caller either, and did not fault.
    Group server = Server();
    Assert::AreEqual(std::uint64_t{0}, server.Instance().StoppedAnswer());
    Assert::IsTrue(CallIn(server, LEAVE, {}) == EnterStatus::Entered);
    ExpectStatus(RunStatus::Ended, server.Instance().Run(NO_BUDGET));
    Assert::AreEqual(Word(Outcome::NotCommitted), server.Instance().StoppedAnswer());
  }
};

} // namespace Neuron::RuntimeTests
