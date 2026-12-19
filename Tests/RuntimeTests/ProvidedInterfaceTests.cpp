// Tests/RuntimeTests/ProvidedInterfaceTests.cpp
//
// The two doors between an instance and the program that embeds the runtime (ADR-009): an interface that program
// provides, which is how a test supplies the console, and a call of an exported operation from outside. Both carry
// a call's values as bytes in the interface's encoding (Design/Components.md, "What a call carries"), and those
// bytes are checked like any others that arrive.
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
using Runtime::InstanceState;
using Runtime::RunStatus;

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint64_t BASE = PCode::MEMORY_BASE_ADDRESS;

constexpr std::string_view CONSOLE = R"pasm(
.interface Console fused import
  .operation Write write
    .param array 1 { u8*1 @0 }
  .operation Read write
    .result array 1 { u8*1 @0 }
  .operation Size read
    .result value u32
.end
)pasm";

constexpr std::uint32_t CONSOLE_WRITE = 0;
constexpr std::uint32_t CONSOLE_READ = 1;
constexpr std::uint32_t CONSOLE_SIZE = 2;

// An app that imports the console, with the word "hello" where it can't be written, and a function for each
// operation that calls it with the slots it was given.
[[nodiscard]] std::string AppText()
{
  std::string text = ".version 1\n.memory 1024\n.frames 32\n" + std::string(CONSOLE) + ".rodata\nhello: .bytes \"hello\"\n";
  text += Stub("CallWrite", "Console.Write", 2);
  text += Stub("CallRead", "Console.Read", 3);
  text += Stub("CallSize", "Console.Size", 1);
  text += Stub("RetryWrite", "Console.Write", 2, "retryi");
  // Asks for the size twice in one call, into the two addresses it is given, and returns the second outcome.
  text += R"pasm(
.function Twice returns params 2 slots 5
    const32 s3, 1
    mov     s4, s0
    calli   s2, Console.Size
    mov     s4, s1
    calli   s2, Console.Size
    ret     s2
.end
)pasm";
  return text;
}

constexpr std::uint32_t APP_WRITE = 1;
constexpr std::uint32_t APP_READ = 2;
constexpr std::uint32_t APP_SIZE = 3;
constexpr std::uint32_t APP_RETRY_WRITE = 4;
constexpr std::uint32_t APP_TWICE = 5;

constexpr std::uint64_t HANDLE = 1;
constexpr std::uint64_t HELLO = BASE;
constexpr std::uint64_t ROOM = BASE + 512;  // where the app has what it reads put
constexpr std::uint64_t COUNT = BASE + 768; // and how much of it there was

// A component between the two: it exports `Mid`, whose one operation asks the console for its size and has the
// answer written straight into the room for its own result.
constexpr std::string_view MIDDLE_HEAD = ".version 1\n.memory 256\n.frames 16\n.callarea 16\n";
constexpr std::string_view MID_OPERATION = "  .operation Say write\n    .result value u32\n";
constexpr std::string_view MIDDLE_CODE = R"pasm(
.function Say returns params 2 slots 5
    const32 s3, 1
    mov     s4, s1
    calli   s2, Console.Size
    ret     s2
.end
)pasm";

[[nodiscard]] std::string MiddleText()
{
  return std::string(MIDDLE_HEAD) + ".interface Mid fused export\n" + std::string(MID_OPERATION) + "    .export Say\n.end\n" +
         std::string(CONSOLE) + std::string(MIDDLE_CODE);
}

// The same component with its interfaces the other way round.
[[nodiscard]] std::string LateMiddleText()
{
  return std::string(MIDDLE_HEAD) + std::string(CONSOLE) + ".interface Mid fused export\n" + std::string(MID_OPERATION) +
         "    .export Say\n.end\n" + std::string(MIDDLE_CODE);
}

[[nodiscard]] std::string TopText()
{
  return ".version 1\n.memory 256\n.frames 16\n.interface Mid fused import\n" + std::string(MID_OPERATION) + ".end\n" +
         Stub("CallSay", "Mid.Say", 1);
}

// The app alone, with the test providing its console.
[[nodiscard]] Group AppAndConsole(std::uint64_t _messageBytesMax = TEST_MESSAGE_BYTES_MAX)
{
  static const std::string APP = AppText();
  return Group({{APP, {Group::ToProvided(0)}}}, {Group::Provides{.part = 0, .interfaceIndex = 0, .messageBytesMax = _messageBytesMax}});
}

void Enter(Group& _group, std::uint32_t _part, std::uint32_t _functionNumber, std::initializer_list<std::uint64_t> _arguments)
{
  const std::span<const std::uint64_t> arguments(_arguments.begin(), _arguments.size());
  Assert::AreEqual(static_cast<std::uint32_t>(EnterStatus::Entered),
                   static_cast<std::uint32_t>(_group.Instance().Enter(_part, _functionNumber, arguments)));
}

void ExpectStatus(RunStatus _expected, const Runtime::RunResult& _result)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_result.status));
}

void ExpectState(InstanceState _expected, Group& _group)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_group.Instance().State()));
}

// Runs until the instance calls out, and says what the call was.
[[nodiscard]] Runtime::OutgoingCall RunToCall(Group& _group)
{
  ExpectStatus(RunStatus::CallsOut, _group.Instance().Run(NO_BUDGET));
  ExpectState(InstanceState::CallingOut, _group);
  return _group.Instance().PendingCall();
}

void ExpectAnswer(AnswerStatus _expected, AnswerStatus _status)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_status));
}

// Answers the pending call and runs on to the return: what the function that was entered returned.
[[nodiscard]] std::uint64_t AnswerAndReturn(Group& _group, Outcome _outcome, std::uint32_t _detail, const Bytes& _answer)
{
  ExpectAnswer(AnswerStatus::Delivered, _group.Instance().AnswerPending(_outcome, _detail, _answer));
  const Runtime::RunResult result = _group.Instance().Run(NO_BUDGET);
  ExpectStatus(RunStatus::Returned, result);
  return result.value;
}

// The same for an answer that is *done*.
[[nodiscard]] std::uint64_t AnswerAndReturn(Group& _group, std::uint32_t _detail, const Bytes& _answer)
{
  return AnswerAndReturn(_group, Outcome::Done, _detail, _answer);
}

[[nodiscard]] Bytes Copy(std::span<const std::uint8_t> _bytes)
{
  return Bytes(_bytes.begin(), _bytes.end());
}

[[nodiscard]] std::uint64_t DoneWith(std::uint32_t _detail)
{
  return PCode::MakeResultWord(PCode::Outcome::Done, _detail);
}

// The service of CallHelpers.h alone: what is called from outside.
[[nodiscard]] Group ServiceAlone()
{
  static const std::string SERVICE = ServiceText();
  return Group({{SERVICE, {}}});
}

// A call from outside of one of the service's operations: how it was taken, and the detail if it was refused.
[[nodiscard]] EnterStatus CallIn(Group& _group, std::uint32_t _operation, const Bytes& _message, Detail _expectedDetail = Detail::None)
{
  Detail detail = Detail::Faulted;
  const EnterStatus status = _group.Instance().Call(0, 0, _operation, _message, detail);
  Assert::AreEqual(static_cast<std::uint32_t>(_expectedDetail), static_cast<std::uint32_t>(detail));
  return status;
}

void ExpectEntered(EnterStatus _status)
{
  Assert::AreEqual(static_cast<std::uint32_t>(EnterStatus::Entered), static_cast<std::uint32_t>(_status));
}

void ExpectEnter(EnterStatus _expected, EnterStatus _status)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_status));
}

// 64-bit numbers as a message: each as its eight bytes, lowest first.
[[nodiscard]] Bytes Numbers(std::initializer_list<std::uint64_t> _numbers)
{
  Bytes message;
  for (const std::uint64_t number : _numbers)
  {
    for (std::size_t index = 0; index < sizeof(std::uint64_t); ++index)
    {
      message.push_back(static_cast<std::uint8_t>(number >> (8 * index)));
    }
  }
  return message;
}

[[nodiscard]] Bytes OneNumber(std::uint64_t _number)
{
  return Numbers({_number});
}

[[nodiscard]] Bytes TwoNumbers(std::uint64_t _first, std::uint64_t _second)
{
  return Numbers({_first, _second});
}

} // namespace

TEST_CLASS(ProvidedInterfaceTests)
{
public:
  TEST_METHOD(ACallOfAProvidedInterfaceStopsTheRunAndSaysWhatWasCalled)
  {
    Group group = AppAndConsole();
    Enter(group, 0, APP_WRITE, {HANDLE, HELLO, 5});
    const Runtime::OutgoingCall call = RunToCall(group);
    Assert::AreEqual(std::uint32_t{0}, call.componentIndex);
    Assert::AreEqual(std::uint32_t{1}, call.handleNumber);
    Assert::AreEqual(std::uint32_t{0}, call.providedIndex);
    Assert::AreEqual(CONSOLE_WRITE, call.operation);
    // The message is the call's values in the interface's encoding: a count, and that many bytes.
    Assert::IsTrue(Copy(call.message) == Bytes{5, 0, 0, 0, 'h', 'e', 'l', 'l', 'o'});
    // The frame of seven slots, three `mov`, the `calli`, and the nine bytes of the message.
    Assert::AreEqual(std::uint64_t{7 + 4 + 9}, group.Instance().StepCount());

    // The answer has no results, and the function returns what the call left: done. Its `ret` is one step more.
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {}));
    Assert::AreEqual(std::uint64_t{21}, group.Instance().StepCount());
    ExpectState(InstanceState::Idle, group);
  }

  TEST_METHOD(AnInstanceThatWaitsForAnAnswerDoesNothingElse)
  {
    Group group = AppAndConsole();
    Enter(group, 0, APP_WRITE, {HANDLE, HELLO, 5});
    static_cast<void>(RunToCall(group));
    // Running again changes nothing and says the same.
    ExpectStatus(RunStatus::CallsOut, group.Instance().Run(NO_BUDGET));
    ExpectStatus(RunStatus::CallsOut, group.Instance().Run(1));
    Assert::AreEqual(std::uint64_t{20}, group.Instance().StepCount());
    Assert::IsTrue(Copy(group.Instance().PendingCall().message) == Bytes{5, 0, 0, 0, 'h', 'e', 'l', 'l', 'o'});
    // Nothing can be entered.
    const std::uint64_t arguments[3] = {HANDLE, HELLO, 5};
    ExpectEnter(EnterStatus::NotIdle, group.Instance().Enter(0, APP_WRITE, arguments));
    Detail detail = Detail::Faulted;
    ExpectEnter(EnterStatus::NotIdle, group.Instance().Call(0, 0, 0, {}, detail));
    // And it has no answer of its own to show.
    Assert::IsTrue(group.Instance().AnswerBytes().empty());

    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {}));
    // Once answered, there is no call to answer and none to describe.
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, {}) == AnswerStatus::NoCallPending);
    Assert::IsTrue(group.Instance().PendingCall().message.empty());
    ExpectState(InstanceState::Idle, group);
  }

  TEST_METHOD(ThereIsNothingToAnswerUnlessACallIsPending)
  {
    Group group = AppAndConsole();
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, {}) == AnswerStatus::NoCallPending);
    Enter(group, 0, APP_WRITE, {HANDLE, HELLO, 5});
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, {}) == AnswerStatus::NoCallPending);
    ExpectState(InstanceState::InCall, group);
    static_cast<void>(RunToCall(group));
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, {}) == AnswerStatus::Delivered);
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, {}) == AnswerStatus::NoCallPending);
    ExpectStatus(RunStatus::Returned, group.Instance().Run(NO_BUDGET));
  }

  TEST_METHOD(TheAnswersResultsAreWrittenWhereTheCallerAskedForThem)
  {
    Group group = AppAndConsole();
    std::vector<std::uint8_t>& memory = group.Memory(0);
    std::fill(memory.begin() + 512, memory.end(), std::uint8_t{0x77});

    // Read into room for 16 bytes. The message is the room there is.
    Enter(group, 0, APP_READ, {HANDLE, ROOM, 16, COUNT});
    const Runtime::OutgoingCall call = RunToCall(group);
    Assert::AreEqual(CONSOLE_READ, call.operation);
    Assert::IsTrue(Copy(call.message) == Bytes{16, 0, 0, 0});
    // Nothing of the caller's has been written yet.
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, group.U64At(0, ROOM));
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {3, 0, 0, 0, 'a', 'b', 'c'}));
    // Three bytes and their count, and nothing beside either.
    Assert::AreEqual(std::uint64_t{0x7777777777636261u}, group.U64At(0, ROOM));
    Assert::AreEqual(std::uint64_t{0x7777777700000003u}, group.U64At(0, COUNT));
    // The frame of nine slots, four `mov` for the passed slots, the `calli`, 4 bytes over, 7 back, and the `ret`.
    Assert::AreEqual(std::uint64_t{9 + 4 + 1 + 4 + 7 + 1}, group.Instance().StepCount());

    // A 32-bit number takes four bytes where it is written.
    Enter(group, 0, APP_SIZE, {HANDLE, ROOM + 16});
    Assert::AreEqual(CONSOLE_SIZE, RunToCall(group).operation);
    Assert::IsTrue(group.Instance().PendingCall().message.empty());
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {0x78, 0x56, 0x34, 0x12}));
    Assert::AreEqual(std::uint64_t{0x7777777712345678u}, group.U64At(0, ROOM + 16));
  }

  TEST_METHOD(AnAnswerThatIsNotTheOperationsResultsIsRefusedAndTheCallStaysPending)
  {
    Group group = AppAndConsole();
    std::vector<std::uint8_t>& memory = group.Memory(0);
    std::fill(memory.begin() + 512, memory.end(), std::uint8_t{0x77});
    Enter(group, 0, APP_READ, {HANDLE, ROOM, 4, COUNT});
    static_cast<void>(RunToCall(group));
    const std::uint64_t steps = group.Instance().StepCount();

    const std::vector<Bytes> answers = {
      // More than the room there was.
      {5, 0, 0, 0, 'a', 'b', 'c', 'd', 'e'},
      {0xFF, 0xFF, 0xFF, 0xFF},
      // Not the bytes of a count and that many elements: cut short, too long, or nothing at all.
      {3, 0, 0, 0, 'a', 'b'},
      {3, 0, 0, 0, 'a', 'b', 'c', 'd'},
      {3, 0, 0},
      {},
    };
    for (const Bytes& answer : answers)
    {
      // The component never sees it: whoever provides the interface is told, and nothing has changed.
      ExpectAnswer(AnswerStatus::BadAnswer, group.Instance().AnswerPending(Outcome::Done, 0, answer));
      ExpectAnswer(AnswerStatus::BadAnswer, group.Instance().AnswerPending(Outcome::NotYetSynced, 300, answer));
      ExpectState(InstanceState::CallingOut, group);
      ExpectStatus(RunStatus::CallsOut, group.Instance().Run(NO_BUDGET));
    }
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, group.U64At(0, ROOM));
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, group.U64At(0, COUNT));
    Assert::AreEqual(steps, group.Instance().StepCount());
    const Runtime::OutgoingCall call = group.Instance().PendingCall();
    Assert::AreEqual(CONSOLE_READ, call.operation);
    Assert::IsTrue(Copy(call.message) == Bytes{4, 0, 0, 0});

    // The call is still there to answer. Exactly the room is fine, and so is nothing at all.
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {4, 0, 0, 0, 'a', 'b', 'c', 'd'}));
    Assert::AreEqual(std::uint64_t{0x7777777764636261u}, group.U64At(0, ROOM));
    Enter(group, 0, APP_READ, {HANDLE, ROOM, 4, COUNT});
    static_cast<void>(RunToCall(group));
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {0, 0, 0, 0}));
    Assert::AreEqual(std::uint64_t{0x7777777700000000u}, group.U64At(0, COUNT));
    Assert::AreEqual(std::uint64_t{0x7777777764636261u}, group.U64At(0, ROOM));
  }

  TEST_METHOD(AProvidedInterfaceAnswersWithAnyOutcomeWhoseEffectIsKnown)
  {
    Group group = AppAndConsole();
    std::vector<std::uint8_t>& memory = group.Memory(0);
    std::fill(memory.begin() + 512, memory.end(), std::uint8_t{0x77});
    const auto read = [&group](Outcome _outcome, std::uint32_t _detail, const Bytes& _answer)
    {
      Enter(group, 0, APP_READ, {HANDLE, ROOM, 4, COUNT});
      static_cast<void>(RunToCall(group));
      return AnswerAndReturn(group, _outcome, _detail, _answer);
    };

    // An outcome whose effect is none has no results: the caller gets the outcome and the detail, and its memory
    // is as it was.
    for (const Outcome outcome : {Outcome::WaitingForApproval, Outcome::NotAvailableOffline, Outcome::NotCommitted, Outcome::Conflict,
                                  Outcome::Busy, Outcome::Unreachable, Outcome::Rejected, Outcome::UnsupportedVersion, Outcome::NotTrusted})
    {
      Assert::AreEqual(PCode::MakeResultWord(outcome, 300), read(outcome, 300, {}));
      Assert::AreEqual(PCode::MakeResultWord(outcome, 0), read(outcome, 0, {}));
      // A provided interface is the runtime's own side, so NeuronCore's details are its to give.
      Assert::AreEqual(PCode::MakeResultWord(outcome, static_cast<std::uint32_t>(Detail::NoSuchHandle)),
                       read(outcome, static_cast<std::uint32_t>(Detail::NoSuchHandle), {}));
    }
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, group.U64At(0, ROOM));
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, group.U64At(0, COUNT));

    // *Not yet synced* is done here, so its results are written like those of *done*.
    Assert::AreEqual(PCode::MakeResultWord(Outcome::NotYetSynced, 256), read(Outcome::NotYetSynced, 256, {2, 0, 0, 0, 'x', 'y'}));
    Assert::AreEqual(std::uint64_t{0x7777777777777978u}, group.U64At(0, ROOM));
    Assert::AreEqual(std::uint64_t{0x7777777700000002u}, group.U64At(0, COUNT));
  }

  TEST_METHOD(AProvidedInterfacesAnswerMovesTheHandleByItsEffect)
  {
    // A door of three states. A knock goes to state 1 when it was carried out and to state 2 when it was not, and
    // each of the other two operations is allowed in one of those states only.
    static const std::string DOOR = std::string(".version 1\n.memory 64\n.frames 16\n"
                                                ".interface Door fused import\n  .states 3\n"
                                                "  .operation Knock write\n    .protocol 0 1 2\n"
                                                "  .operation GoIn write\n    .protocol 1 1 1\n"
                                                "  .operation GoAway write\n    .protocol 2 2 2\n.end\n") +
                                    Stub("CallKnock", "Door.Knock", 0) + Stub("CallGoIn", "Door.GoIn", 0) +
                                    Stub("CallGoAway", "Door.GoAway", 0);
    constexpr std::uint32_t KNOCK = 1;
    constexpr std::uint32_t GO_IN = 2;
    constexpr std::uint32_t GO_AWAY = 3;
    const std::uint64_t outOfOrder = PCode::MakeResultWord(Outcome::Rejected, static_cast<std::uint32_t>(Detail::OutOfOrder));
    // The knock answered with `_outcome`, and then which of the two the door allows: the one it allows calls out,
    // and the other is refused before anything leaves the instance.
    const auto expectStateAfter = [&](Outcome _outcome, std::uint32_t _allowed, std::uint32_t _refused)
    {
      Group group({{DOOR, {Group::ToProvided(0)}}},
                  {Group::Provides{.part = 0, .interfaceIndex = 0, .messageBytesMax = TEST_MESSAGE_BYTES_MAX}});
      Enter(group, 0, KNOCK, {HANDLE});
      static_cast<void>(RunToCall(group));
      Assert::AreEqual(PCode::MakeResultWord(_outcome, 0), AnswerAndReturn(group, _outcome, 0, {}));
      Assert::AreEqual(outOfOrder, group.Returns(0, _refused, {HANDLE}));
      Enter(group, 0, _allowed, {HANDLE});
      static_cast<void>(RunToCall(group));
      Assert::AreEqual(DoneWith(0), AnswerAndReturn(group, 0, {}));
    };
    expectStateAfter(Outcome::Done, GO_IN, GO_AWAY);
    expectStateAfter(Outcome::NotYetSynced, GO_IN, GO_AWAY);
    expectStateAfter(Outcome::Rejected, GO_AWAY, GO_IN);
    expectStateAfter(Outcome::Busy, GO_AWAY, GO_IN);
    expectStateAfter(Outcome::NotTrusted, GO_AWAY, GO_IN);
  }

  TEST_METHOD(AnAnswerThatCannotBeTakenChangesNothing)
  {
    Group group = AppAndConsole();
    Enter(group, 0, APP_READ, {HANDLE, ROOM, 4, COUNT});
    static_cast<void>(RunToCall(group));
    const std::uint64_t steps = group.Instance().StepCount();

    // An outcome with no effect has no results, not even ones that would be right.
    ExpectAnswer(AnswerStatus::BadAnswer, group.Instance().AnswerPending(Outcome::Busy, 0, Bytes{0, 0, 0, 0}));
    ExpectAnswer(AnswerStatus::BadAnswer, group.Instance().AnswerPending(Outcome::Rejected, 0, Bytes{0}));
    // A number that is not one of the fourteen.
    ExpectAnswer(AnswerStatus::NotAnOutcome, group.Instance().AnswerPending(static_cast<Outcome>(0), 0, {}));
    ExpectAnswer(AnswerStatus::NotAnOutcome, group.Instance().AnswerPending(static_cast<Outcome>(15), 0, {}));
    ExpectAnswer(AnswerStatus::NotAnOutcome, group.Instance().AnswerPending(static_cast<Outcome>(0xFFFFFFFFu), 0, {}));
    // An outcome that leaves the effect unknown: what a handle allows after one is a splittable link's to carry.
    for (const Outcome outcome : {Outcome::NotConfirmed, Outcome::TimedOut, Outcome::NeedsChecking})
    {
      ExpectAnswer(AnswerStatus::UnknownNotBuilt, group.Instance().AnswerPending(outcome, 0, {}));
      ExpectAnswer(AnswerStatus::UnknownNotBuilt, group.Instance().AnswerPending(outcome, 0, Bytes{0, 0, 0, 0}));
    }
    ExpectState(InstanceState::CallingOut, group);
    Assert::AreEqual(steps, group.Instance().StepCount());
    Assert::IsTrue(Copy(group.Instance().PendingCall().message) == Bytes{4, 0, 0, 0});
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {0, 0, 0, 0}));
  }

  TEST_METHOD(AProvidedInterfaceGivesAnyDetail)
  {
    // A provided interface is the runtime's own side, so the numbers NeuronCore keeps for itself are its to give
    // as well as an interface's own: what it says reaches the caller as it is.
    Group group = AppAndConsole();
    const auto write = [&group](std::uint32_t _detail)
    {
      Enter(group, 0, APP_WRITE, {HANDLE, HELLO, 5});
      static_cast<void>(RunToCall(group));
      return AnswerAndReturn(group, _detail, {});
    };
    Assert::AreEqual(DONE, write(0));
    Assert::AreEqual(DoneWith(256), write(256));
    Assert::AreEqual(DoneWith(300), write(300));
    Assert::AreEqual(DoneWith(0xFFFFFFFFu), write(0xFFFFFFFFu));
    Assert::AreEqual(DoneWith(1), write(1));
    Assert::AreEqual(DoneWith(static_cast<std::uint32_t>(Detail::Faulted)), write(static_cast<std::uint32_t>(Detail::Faulted)));
    Assert::AreEqual(DoneWith(255), write(255));
  }

  TEST_METHOD(AMessageLargerThanTheProvidedInterfaceTakesRejectsTheCall)
  {
    // The console here takes 8 bytes: a count and four of them.
    Group group = AppAndConsole(8);
    Assert::AreEqual(RejectedFor(Detail::TooLarge), group.Returns(0, APP_WRITE, {HANDLE, HELLO, 5}));
    ExpectState(InstanceState::Idle, group);
    // Nothing was written for the call, so it cost its five instructions in a frame of seven slots, and no bytes.
    Assert::AreEqual(std::uint64_t{5 + 7}, group.Instance().StepCount());
    Enter(group, 0, APP_WRITE, {HANDLE, HELLO, 4});
    Assert::IsTrue(Copy(RunToCall(group).message) == Bytes{4, 0, 0, 0, 'h', 'e', 'l', 'l'});
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {}));
  }

  TEST_METHOD(WhatTheRuntimeRefusesItRefusesBeforeTheProvidedInterfaceIsAsked)
  {
    Group group = AppAndConsole();
    Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(0, APP_WRITE, {2, HELLO, 5}));
    Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), group.Returns(0, APP_WRITE, {0, HELLO, 5}));
    Assert::AreEqual(RejectedFor(Detail::NothingToRetry), group.Returns(0, APP_RETRY_WRITE, {HANDLE, HELLO, 5}));
    ExpectState(InstanceState::Idle, group);
    // Bytes that are not all in the app's memory stop it at the `calli`, which is CallWrite's instruction 3.
    ExpectFaultIn(group.Call(0, APP_WRITE, {HANDLE, BASE + 1020, 5}), 0, FaultKind::OutsideMemory, APP_WRITE, 3);
    ExpectState(InstanceState::Faulted, group);
    Assert::IsTrue(group.Instance().PendingCall().message.empty());
  }

  TEST_METHOD(AResultAddressThatCannotBeWrittenStopsTheInstanceBeforeTheCallGoesOut)
  {
    {
      Group group = AppAndConsole();
      // The first 5 bytes of the app's memory are its constants. CallRead's `calli` is its instruction 4.
      ExpectFaultIn(group.Call(0, APP_READ, {HANDLE, HELLO, 4, COUNT}), 0, FaultKind::ReadOnlyMemory, APP_READ, 4);
    }
    {
      Group group = AppAndConsole();
      ExpectFaultIn(group.Call(0, APP_READ, {HANDLE, ROOM, 4, BASE + 1022}), 0, FaultKind::OutsideMemory, APP_READ, 4);
    }
    {
      // Room for nothing has no address to be wrong, and its count still has one.
      Group group = AppAndConsole();
      Enter(group, 0, APP_READ, {HANDLE, 0, 0, COUNT});
      Assert::IsTrue(Copy(RunToCall(group).message) == Bytes{0, 0, 0, 0});
      Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {0, 0, 0, 0}));
    }
  }

  TEST_METHOD(OneCallOfTheInstanceCanCallOutMoreThanOnce)
  {
    Group group = AppAndConsole();
    Enter(group, 0, APP_TWICE, {ROOM, ROOM + 8});
    Assert::AreEqual(CONSOLE_SIZE, RunToCall(group).operation);
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, Bytes{1, 0, 0, 0}) == AnswerStatus::Delivered);
    Assert::AreEqual(CONSOLE_SIZE, RunToCall(group).operation);
    Assert::AreEqual(DoneWith(500), AnswerAndReturn(group, 500, {2, 0, 0, 0}));
    Assert::AreEqual(std::uint64_t{1}, group.U64At(0, ROOM));
    Assert::AreEqual(std::uint64_t{2}, group.U64At(0, ROOM + 8));
    // Six instructions in a frame of five slots, and 4 bytes back twice.
    Assert::AreEqual(std::uint64_t{6 + 5 + 4 + 4}, group.Instance().StepCount());
  }

  TEST_METHOD(ACallOutIsAPlaceTheRunStopsWhateverTheBudget)
  {
    // With a budget of one step the run pauses after each instruction that charges. The `calli` charges, and the
    // call it makes stops the run as a call out, not as a pause.
    Group group = AppAndConsole();
    Enter(group, 0, APP_TWICE, {ROOM, ROOM + 8});
    // The frame of five slots and three instructions, and then the four bytes of the answer.
    ExpectStatus(RunStatus::CallsOut, group.Instance().Run(1));
    Assert::AreEqual(std::uint64_t{5 + 3}, group.Instance().StepCount());
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, Bytes{1, 0, 0, 0}) == AnswerStatus::Delivered);
    Assert::AreEqual(std::uint64_t{8 + 4}, group.Instance().StepCount());
    ExpectStatus(RunStatus::CallsOut, group.Instance().Run(1));
    Assert::IsTrue(group.Instance().AnswerPending(Outcome::Done, 0, Bytes{2, 0, 0, 0}) == AnswerStatus::Delivered);
    const Runtime::RunResult result = group.Instance().Run(1);
    ExpectStatus(RunStatus::Returned, result);
    Assert::AreEqual(DONE, result.value);
    Assert::AreEqual(std::uint64_t{19}, group.Instance().StepCount());
    // A budget of nothing runs nothing, and says paused, while a call is entered and not waiting. Entering made a
    // frame of five slots.
    Enter(group, 0, APP_SIZE, {HANDLE, ROOM});
    ExpectStatus(RunStatus::Paused, group.Instance().Run(0));
    Assert::AreEqual(std::uint64_t{19 + 5}, group.Instance().StepCount());
  }

  TEST_METHOD(AComponentBehindAFusedLinkCallsOutAndItsCallerWaits)
  {
    static const std::string TOP = TopText();
    static const std::string MIDDLE = MiddleText();
    // The top imports Mid from the middle, and the middle's console is the test's: its interface at place 1.
    Group group({{TOP, {Group::ToComponent(1, 0)}}, {MIDDLE, {Group::ToProvided(0)}}}, {Group::Provides{.part = 1, .interfaceIndex = 1}});
    Enter(group, 0, 1, {HANDLE, BASE + 64});
    const Runtime::OutgoingCall call = RunToCall(group);
    Assert::AreEqual(std::uint32_t{1}, call.componentIndex, L"the middle made the call");
    Assert::AreEqual(std::uint32_t{1}, call.handleNumber);
    Assert::AreEqual(CONSOLE_SIZE, call.operation);
    // Two `mov` and a `calli` in the top, then a `const32`, a `mov` and a `calli` in the middle, each in a frame of
    // five slots. Neither message has a byte, and the middle's call area has four zeroed for its result.
    Assert::AreEqual(std::uint64_t{6 + 5 + 5 + 4}, group.Instance().StepCount());

    // The console answers 1000 with a detail of its own. The middle returns the outcome it got, so the detail
    // goes on to the top, and the size with it, through the room for the middle's result.
    Assert::AreEqual(DoneWith(777), AnswerAndReturn(group, 777, {0xE8, 0x03, 0, 0}));
    Assert::AreEqual(std::uint64_t{1000}, group.U64At(0, BASE + 64));
    // 4 bytes back to the middle, its `ret`, 4 bytes back to the top, and the top's `ret`.
    Assert::AreEqual(std::uint64_t{20 + 4 + 1 + 4 + 1}, group.Instance().StepCount());
    ExpectState(InstanceState::Idle, group);

    // A detail the runtime keeps for itself is the console's to give, since it is the runtime's own side, and the
    // middle's to see. It is not the middle's to give, so it stops at the link between the two components.
    Enter(group, 0, 1, {HANDLE, BASE + 64});
    static_cast<void>(RunToCall(group));
    Assert::AreEqual(DONE, AnswerAndReturn(group, 14, {0, 0, 0, 0}));
    // An outcome whose effect is none goes on too: the middle returns the *busy* it got, with the console's own
    // detail, and has no results to give, so the top's room for the size is as it was.
    std::fill_n(group.Memory(0).begin() + 64, 8, std::uint8_t{0x77});
    Enter(group, 0, 1, {HANDLE, BASE + 64});
    static_cast<void>(RunToCall(group));
    Assert::AreEqual(PCode::MakeResultWord(Outcome::Busy, 300), AnswerAndReturn(group, Outcome::Busy, 300, {}));
    Assert::AreEqual(std::uint64_t{0x7777777777777777u}, group.U64At(0, BASE + 64));
  }
};

TEST_CLASS(CallFromOutsideTests)
{
public:
  TEST_METHOD(AnExportedOperationIsCalledWithItsValuesAsBytes)
  {
    Group group = ServiceAlone();
    ExpectEntered(CallIn(group, SERVICE_ADD, TwoNumbers(3, 4)));
    ExpectState(InstanceState::InCall, group);
    Assert::IsTrue(group.Instance().AnswerBytes().empty());
    const Runtime::RunResult result = group.Instance().Run(NO_BUDGET);
    ExpectStatus(RunStatus::Returned, result);
    Assert::AreEqual(DONE, result.value);
    Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{7, 0, 0, 0, 0, 0, 0, 0});
    Assert::AreEqual(std::uint64_t{1}, group.U64At(0, SERVICE_CALLS_ADDRESS));
    ExpectState(InstanceState::Idle, group);
    // The ten instructions of Add, in frames of 6 and 2 slots: the 16 bytes of the message, the 8 of the call area
    // that are zeroed for the result, and the 8 of the answer. A call from outside costs what one between components
    // does.
    Assert::AreEqual(std::uint64_t{10 + (6 + 2) + 16 + 8 + 8}, group.Instance().StepCount());

    // The answer is good until the next call is entered.
    ExpectEntered(CallIn(group, SERVICE_ADD, TwoNumbers(0xFFFFFFFFFFFFFFFFu, 2)));
    Assert::IsTrue(group.Instance().AnswerBytes().empty());
    ExpectStatus(RunStatus::Returned, group.Instance().Run(NO_BUDGET));
    Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{1, 0, 0, 0, 0, 0, 0, 0});
  }

  TEST_METHOD(ArraysArriveInTheCallAreaAndComeBackAsBytes)
  {
    Group group = ServiceAlone();
    ExpectEntered(CallIn(group, SERVICE_SUM_BYTES, {3, 0, 0, 0, 10, 20, 30}));
    ExpectStatus(RunStatus::Returned, group.Instance().Run(NO_BUDGET));
    Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{60, 0, 0, 0, 0, 0, 0, 0});

    // Layout returns the slots it was called with: a block of 3 bytes, an array of 2, and room for 8 numbers.
    ExpectEntered(CallIn(group, SERVICE_LAYOUT, {0xA1, 0xA2, 0xA3, 2, 0, 0, 0, 0xB1, 0xB2, 8, 0, 0, 0}));
    const Runtime::RunResult result = group.Instance().Run(NO_BUDGET);
    ExpectStatus(RunStatus::Returned, result);
    Assert::AreEqual(DONE, result.value);
    const Bytes answer = Copy(group.Instance().AnswerBytes());
    Assert::AreEqual(std::size_t{4 + (7 * 8)}, answer.size());
    Assert::AreEqual(std::uint32_t{7}, std::uint32_t{answer[0]});
    const auto number = [&answer](std::size_t _index)
    {
      std::uint64_t value = 0;
      for (std::size_t byte = 0; byte < 8; ++byte)
      {
        value |= std::uint64_t{answer[4 + (_index * 8) + byte]} << (8 * byte);
      }
      return value;
    };
    Assert::AreEqual(std::uint64_t{0}, number(0), L"the handle of whoever called is zero for now");
    Assert::AreEqual(SERVICE_CALL_AREA_ADDRESS, number(1));
    Assert::AreEqual(SERVICE_CALL_AREA_ADDRESS + 8, number(2));
    Assert::AreEqual(std::uint64_t{2}, number(3));
    Assert::AreEqual(SERVICE_CALL_AREA_ADDRESS + 16, number(4));
    Assert::AreEqual(std::uint64_t{8}, number(5));
    Assert::AreEqual(SERVICE_CALL_AREA_ADDRESS + 80, number(6));
  }

  TEST_METHOD(AMessageThatIsNotTheOperationsValuesIsRejectedAndNothingIsEntered)
  {
    Group group = ServiceAlone();
    Bytes message = TwoNumbers(3, 4);
    message.pop_back();
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_ADD, message, Detail::BadValue));
    message = TwoNumbers(3, 4);
    message.push_back(0);
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_ADD, message, Detail::BadValue));
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_ADD, {}, Detail::BadValue));
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_FLAG, {2}, Detail::BadValue));
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_SUM_BYTES, {3, 0, 0, 0, 10, 20}, Detail::BadValue));
    // Values that do not fit the call area of 256 bytes.
    Bytes large = {44, 1, 0, 0};
    large.resize(4 + 300, 1);
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_SUM_BYTES, large, Detail::TooLarge));
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_FILL, {0, 0, 0, 0, 253, 0, 0, 0}, Detail::TooLarge));
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_FILL, {0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF}, Detail::TooLarge));

    ExpectState(InstanceState::Idle, group);
    ExpectStatus(RunStatus::NotInCall, group.Instance().Run(NO_BUDGET));
    Assert::AreEqual(std::uint64_t{0}, group.Instance().StepCount());
    Assert::AreEqual(std::uint64_t{0}, group.U64At(0, SERVICE_CALLS_ADDRESS));
    // And the next call is taken as if none of that had been tried.
    ExpectEntered(CallIn(group, SERVICE_FLAG, {1}));
    ExpectStatus(RunStatus::Returned, group.Instance().Run(NO_BUDGET));
    Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{1, 0, 0, 0, 0, 0, 0, 0});
    // A call that is refused is not entered, so the answer in hand is still the last call's.
    ExpectEnter(EnterStatus::Rejected, CallIn(group, SERVICE_FLAG, {2}, Detail::BadValue));
    Detail detail = Detail::None;
    ExpectEnter(EnterStatus::NoSuchOperation, group.Instance().Call(0, 0, 11, {}, detail));
    ExpectEnter(EnterStatus::NoSuchFunction, group.Instance().Enter(0, 0, {}));
    Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{1, 0, 0, 0, 0, 0, 0, 0});
  }

  TEST_METHOD(AFunctionEnteredByItsNumberLeavesNoAnswer)
  {
    Group group = ServiceAlone();
    ExpectEntered(CallIn(group, SERVICE_ADD, TwoNumbers(3, 4)));
    ExpectStatus(RunStatus::Returned, group.Instance().Run(NO_BUDGET));
    Assert::AreEqual(std::size_t{8}, group.Instance().AnswerBytes().size());
    // CountCall is the function after the eleven that carry out an operation: no operation, so no results.
    const std::uint32_t countCall = FunctionOf(SERVICE_FLAG) + 1;
    ExpectEntered(group.Instance().Enter(0, countCall, {}));
    Assert::IsTrue(group.Instance().AnswerBytes().empty());
    ExpectStatus(RunStatus::Returned, group.Instance().Run(NO_BUDGET));
    Assert::IsTrue(group.Instance().AnswerBytes().empty());
    Assert::AreEqual(std::uint64_t{2}, group.U64At(0, SERVICE_CALLS_ADDRESS));
  }

  TEST_METHOD(TheExportedInterfaceNeedNotBeTheFirstInTheList)
  {
    static const std::string TOP = TopText();
    static const std::string LATE = LateMiddleText();
    // The middle lists the console first, so what it exports is at place 1 and its console at place 0.
    Group group({{TOP, {Group::ToComponent(1, 1)}}, {LATE, {Group::ToProvided(0)}}}, {Group::Provides{.part = 1, .interfaceIndex = 0}});
    Detail detail = Detail::Faulted;
    ExpectEnter(EnterStatus::NoSuchOperation, group.Instance().Call(1, 0, 0, {}, detail));
    ExpectEntered(group.Instance().Call(1, 1, 0, {}, detail));
    Assert::AreEqual(CONSOLE_SIZE, RunToCall(group).operation);
    Assert::AreEqual(DoneWith(300), AnswerAndReturn(group, 300, {0xE8, 0x03, 0, 0}));
    Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{0xE8, 0x03, 0, 0});

    // And the same across the fused link from the top.
    Enter(group, 0, 1, {HANDLE, BASE + 64});
    Assert::AreEqual(std::uint32_t{1}, RunToCall(group).componentIndex);
    Assert::AreEqual(DONE, AnswerAndReturn(group, 0, {0x10, 0x27, 0, 0}));
    Assert::AreEqual(std::uint64_t{10000}, group.U64At(0, BASE + 64));
  }

  TEST_METHOD(OnlyAnOperationThatIsExportedCanBeCalled)
  {
    Group group(ClientAndService());
    Detail detail = Detail::Faulted;
    const Bytes message = TwoNumbers(3, 4);
    // The client imports the interface: it has no operation to call.
    ExpectEnter(EnterStatus::NoSuchOperation, group.Instance().Call(0, 0, SERVICE_ADD, message, detail));
    ExpectEnter(EnterStatus::NoSuchOperation, group.Instance().Call(1, 1, SERVICE_ADD, message, detail));
    ExpectEnter(EnterStatus::NoSuchOperation, group.Instance().Call(1, 0, 11, message, detail));
    ExpectEnter(EnterStatus::NoSuchOperation, group.Instance().Call(1, 0xFFFFFFFFu, 0xFFFFFFFFu, message, detail));
    ExpectEnter(EnterStatus::NoSuchComponent, group.Instance().Call(2, 0, SERVICE_ADD, message, detail));
    ExpectEnter(EnterStatus::NoSuchComponent, group.Instance().Call(0xFFFFFFFFu, 0, SERVICE_ADD, message, detail));
    Assert::AreEqual(static_cast<std::uint32_t>(Detail::None), static_cast<std::uint32_t>(detail));
    ExpectState(InstanceState::Idle, group);

    ExpectEnter(EnterStatus::Entered, group.Instance().Call(1, 0, SERVICE_ADD, message, detail));
    // One call at a time.
    ExpectEnter(EnterStatus::NotIdle, group.Instance().Call(1, 0, SERVICE_ADD, message, detail));
    ExpectStatus(RunStatus::Returned, group.Instance().Run(NO_BUDGET));
    // The answer is the service's, which is the second component.
    Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{7, 0, 0, 0, 0, 0, 0, 0});
    ExpectEnter(EnterStatus::Entered, group.Instance().Call(1, 0, SERVICE_ADD, message, detail));
  }

  TEST_METHOD(WhatTheOperationReturnsIsReadAsAcrossAnyFusedLink)
  {
    Group group = ServiceAlone();
    const auto answer = [&group](std::uint64_t _returned)
    {
      ExpectEntered(CallIn(group, SERVICE_ANSWER, OneNumber(_returned)));
      const Runtime::RunResult result = group.Instance().Run(NO_BUDGET);
      ExpectStatus(RunStatus::Returned, result);
      return result.value;
    };
    Assert::AreEqual(DONE, answer(1));
    Assert::AreEqual(PCode::MakeResultWord(PCode::Outcome::Rejected, 0), answer(PCode::MakeResultWord(PCode::Outcome::Rejected, 9)));
    Assert::AreEqual(PCode::MakeResultWord(PCode::Outcome::Rejected, 300), answer(PCode::MakeResultWord(PCode::Outcome::Rejected, 300)));
    Assert::AreEqual(DONE, answer(DoneWith(255)));
    Assert::AreEqual(DoneWith(256), answer(DoneWith(256)));
    // An outcome whose effect is unknown, or a number that is no outcome, breaks the interface: a fault at Answer's
    // `ret`, its instruction 1, with no answer handed out.
    for (const std::uint64_t returned : {std::uint64_t{0}, std::uint64_t{13}, std::uint64_t{15}})
    {
      Group faulting = ServiceAlone();
      ExpectEntered(CallIn(faulting, SERVICE_ANSWER, OneNumber(returned)));
      ExpectFaultIn(faulting.Instance().Run(NO_BUDGET), 0, FaultKind::BadAnswer, FunctionOf(SERVICE_ANSWER), 1);
      Assert::IsTrue(faulting.Instance().AnswerBytes().empty());
    }
  }

  TEST_METHOD(ResultsThatBreakTheInterfaceStopTheInstanceAndAreNotHandedOut)
  {
    {
      // Fill says it returns five bytes into room for four: a fault at its `ret`, which is its instruction 3.
      Group group = ServiceAlone();
      ExpectEntered(CallIn(group, SERVICE_FILL, {5, 0, 0, 0, 4, 0, 0, 0}));
      ExpectFaultIn(group.Instance().Run(NO_BUDGET), 0, FaultKind::BadAnswer, FunctionOf(SERVICE_FILL), 3);
      Assert::IsTrue(group.Instance().AnswerBytes().empty());
      ExpectState(InstanceState::Faulted, group);
      ExpectEnter(EnterStatus::NotIdle, CallIn(group, SERVICE_FILL, {3, 0, 0, 0, 4, 0, 0, 0}));
    }
    {
      // Truth returns a bool that is neither, at its instruction 2.
      Group group = ServiceAlone();
      ExpectEntered(CallIn(group, SERVICE_TRUTH, OneNumber(2)));
      ExpectFaultIn(group.Instance().Run(NO_BUDGET), 0, FaultKind::BadAnswer, FunctionOf(SERVICE_TRUTH), 2);
      Assert::IsTrue(group.Instance().AnswerBytes().empty());
    }
    {
      // One that fits is handed out: three bytes, which are the zeros the room began as.
      Group group = ServiceAlone();
      ExpectEntered(CallIn(group, SERVICE_FILL, {3, 0, 0, 0, 4, 0, 0, 0}));
      const Runtime::RunResult result = group.Instance().Run(NO_BUDGET);
      Assert::AreEqual(DONE, result.value);
      Assert::IsTrue(Copy(group.Instance().AnswerBytes()) == Bytes{3, 0, 0, 0, 0, 0, 0});
    }
  }

  TEST_METHOD(AFaultInACallFromOutsideStopsTheInstance)
  {
    {
      Group group = ServiceAlone();
      ExpectEntered(CallIn(group, SERVICE_CRASH, OneNumber(0)));
      ExpectFaultIn(group.Instance().Run(NO_BUDGET), 0, FaultKind::DivisionByZero, FunctionOf(SERVICE_CRASH), 1);
      ExpectState(InstanceState::Faulted, group);
      ExpectEnter(EnterStatus::NotIdle, CallIn(group, SERVICE_QUIT, {}));
    }
    {
      // A frame that does not fit is found when the call is entered.
      Group group = ServiceAlone();
      ExpectEnter(EnterStatus::Faulted, CallIn(group, SERVICE_WIDE, {}));
      ExpectFaultIn(group.Instance().Run(NO_BUDGET), 0, FaultKind::FrameSlotsExceeded, FunctionOf(SERVICE_WIDE), 0);
    }
    {
      Group group = ServiceAlone();
      ExpectEntered(CallIn(group, SERVICE_QUIT, {}));
      const Runtime::RunResult result = group.Instance().Run(NO_BUDGET);
      ExpectStatus(RunStatus::Ended, result);
      Assert::AreEqual(std::uint64_t{9}, result.value);
      ExpectEnter(EnterStatus::NotIdle, CallIn(group, SERVICE_QUIT, {}));
    }
  }

  TEST_METHOD(ACallFromOutsideCanBePausedLikeAnyOther)
  {
    Group whole = ServiceAlone();
    ExpectEntered(CallIn(whole, SERVICE_SUM_BYTES, {5, 0, 0, 0, 1, 2, 3, 4, 5}));
    ExpectStatus(RunStatus::Returned, whole.Instance().Run(NO_BUDGET));

    Group stepped = ServiceAlone();
    ExpectEntered(CallIn(stepped, SERVICE_SUM_BYTES, {5, 0, 0, 0, 1, 2, 3, 4, 5}));
    std::uint32_t pauseCount = 0;
    Runtime::RunResult result = stepped.Instance().Run(1);
    while (result.status == RunStatus::Paused)
    {
      ++pauseCount;
      result = stepped.Instance().Run(1);
    }
    ExpectStatus(RunStatus::Returned, result);
    // The call, the return from it, the jump over an empty array, which is not taken but is a jump, and five
    // times round the loop.
    Assert::AreEqual(std::uint32_t{8}, pauseCount);
    Assert::AreEqual(whole.Instance().StepCount(), stepped.Instance().StepCount());
    Assert::IsTrue(Copy(whole.Instance().AnswerBytes()) == Copy(stepped.Instance().AnswerBytes()));
    Assert::IsTrue(whole.Memory(0) == stepped.Memory(0));
  }
};

} // namespace Neuron::RuntimeTests
