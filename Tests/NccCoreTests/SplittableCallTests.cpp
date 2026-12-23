// Tests/NccCoreTests/SplittableCallTests.cpp
//
// What ncc makes of calls across a splittable link, and of a retry of one (ADR-047; Design/Components.md, "The
// interface's encoding" and "Handles and protocol state"). The components are compiled, verified and run on the
// interpreter with this file standing where the instance would: it reads what each `calli` and `retryi` was given, and
// answers it. So what is held here is ncc's half, and which outcome a retry gets is the runtime's. The last tests run a
// component as a whole instance (ADR-046), where the two halves meet.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include "PCode/Outcome.h"
#include "Runtime/Instance.h"
#include "Runtime/Member.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// A Journal across a splittable link, with a value of each shape; a Lamp across a fused one; and a Runner, whose one
/// operation a test defines and enters.
constexpr std::string_view HEAD = R"C(#include "Nc/Nc.h"
struct NC_INTERFACE(NC_SPLITTABLE) Journal;
typedef struct Journal Journal;
NcResult JournalOpen(Journal* _journal, uint64_t _waitNanoseconds) NC_WRITE;
NcResult JournalAppend(Journal* _journal, uint64_t _waitNanoseconds, const uint8_t* _bytes NC_COUNT(_byteCount),
                       uint32_t _byteCount, uint64_t* _outEntry) NC_WRITE;
NcResult JournalRead(Journal* _journal, uint64_t _waitNanoseconds, uint64_t _entry,
                     uint8_t* _outBytes NC_ROOM(_roomBytes, _outByteCount), uint32_t _roomBytes, uint32_t* _outByteCount) NC_READ;
struct NC_INTERFACE(NC_FUSED) Lamp;
typedef struct Lamp Lamp;
NcResult LampFlash(Lamp* _lamp) NC_WRITE;
struct NC_INTERFACE(NC_FUSED) Runner;
typedef struct Runner Runner;
NcResult RunnerRun(Runner* _runner) NC_WRITE;
#define J (NC_IMPORT(Journal))
)C";

constexpr std::uint32_t OPEN = 0;
constexpr std::uint32_t APPEND = 1;
constexpr std::uint32_t READ = 2;

constexpr std::uint64_t TIMED_OUT = PCode::MakeResultWord(PCode::Outcome::TimedOut, 0);
constexpr std::uint64_t DONE = PCode::MakeResultWord(PCode::Outcome::Done, 0);

/// The steps one of these functions may run before it is taken to hang.
constexpr std::uint64_t STEPS_MAX = 100'000;

std::string Program(std::string_view _body)
{
  return std::string(HEAD) + std::string(_body);
}

std::wstring Wide(std::string_view _text)
{
  return std::wstring(_text.begin(), _text.end());
}

/// A call as it left the component.
struct SeenCall
{
  PCode::CallAttempt attempt = PCode::CallAttempt::First;
  std::uint32_t operation = 0;
  std::vector<std::uint64_t> slots; // the handle, the time to wait, and the values
};

struct SeenRun
{
  std::vector<SeenCall> calls;
  std::uint64_t value = 0; // what the exported function returned
};

/// Compiles `_body`, enters the first operation the component exports with `_arguments`, and answers its calls in turn
/// with `_answers`. Fails the test unless it returns after exactly that many calls.
SeenRun RunExport(std::string_view _body, std::span<const std::uint64_t> _arguments, std::span<const std::uint64_t> _answers)
{
  SeenRun seen;
  const auto compiled = CompileWithLibrary({{"Program.c", Program(_body)}});
  if (!compiled)
  {
    Assert::Fail(
      (Wide(NccCore::Describe(compiled.error().First().fault)) + L" at line " + std::to_wstring(compiled.error().First().place.line))
        .c_str());
  }
  const std::expected<Runtime::Component, Runtime::VerifyError> component = Runtime::Component::Verify(compiled->component);
  Assert::IsTrue(component.has_value(), L"what ncc wrote must verify");
  std::uint32_t function = 0;
  for (const Runtime::ComponentInterface& listed : component->Interfaces())
  {
    if (listed.role == PCode::InterfaceRole::Exported)
    {
      function = component->ExportedFunction(listed.firstExport);
    }
  }
  Assert::AreNotEqual(0u, function);

  std::vector<std::uint8_t> memory(component->Header().memoryBytes, 0);
  const std::span<const std::uint8_t> image = component->MemoryImage();
  std::copy(image.begin(), image.end(), memory.begin());
  Runtime::Member member(*component, memory);
  Assert::IsTrue(member.Enter(function, _arguments));
  while (true)
  {
    const Runtime::MemberRun run = member.Run(0, STEPS_MAX);
    if (run.status == Runtime::MemberStatus::Returned)
    {
      seen.value = run.value;
      Assert::AreEqual(_answers.size(), seen.calls.size(), L"as many calls as there are answers");
      return seen;
    }
    Assert::IsTrue(run.status == Runtime::MemberStatus::CallsInterface, L"it must return or call");
    Assert::IsTrue(seen.calls.size() < _answers.size(), L"a call more than there are answers");
    const Runtime::ComponentInterface& called = component->Interfaces()[run.target >> 16u];
    SeenCall call;
    call.attempt = run.attempt;
    call.operation = run.target & 0xFFFFu;
    const std::size_t slotCount =
      called.operationSlotCounts[call.operation] + (called.description.linkKind == PCode::LinkKind::Splittable ? std::size_t{1} : 0);
    const std::span<std::uint64_t> slots = member.Slots();
    const std::span<const std::uint64_t> given = slots.subspan(run.resultSlot + std::size_t{1}, slotCount);
    call.slots.assign(given.begin(), given.end());
    slots[run.resultSlot] = _answers[seen.calls.size()];
    seen.calls.push_back(std::move(call));
  }
}

/// The same for a Runner, which is given its handle and nothing else.
SeenRun RunRunner(std::string_view _body, std::span<const std::uint64_t> _answers)
{
  constexpr std::array<std::uint64_t, 1> ARGUMENTS{0};
  return RunExport(_body, ARGUMENTS, _answers);
}

/// A component whose Runner calls a Journal, as an instance, with the test on the far side of the Journal.
class RunnerInstance
{
public:
  explicit RunnerInstance(std::string_view _body)
    : m_component(Compiled(_body)),
      m_memory(m_component.Header().memoryBytes),
      m_instance(Started(m_component, m_memory))
  {
    std::uint32_t runner = 0;
    while (m_component.Interfaces()[runner].role != PCode::InterfaceRole::Exported)
    {
      ++runner;
    }
    PCode::Detail detail = PCode::Detail::None;
    Assert::IsTrue(m_instance.Call(0, runner, 0, {}, detail) == Runtime::EnterStatus::Entered);
  }

  RunnerInstance(const RunnerInstance&) = delete;
  RunnerInstance& operator=(const RunnerInstance&) = delete;

  /// Runs to the next call of the Journal.
  [[nodiscard]] Runtime::OutgoingCall NextCall()
  {
    Assert::IsTrue(m_instance.Run(STEPS_MAX).status == Runtime::RunStatus::CallsOut, L"it must call out");
    return m_instance.PendingCall();
  }

  [[nodiscard]] Runtime::AnswerStatus Answer(PCode::Outcome _outcome, std::span<const std::uint8_t> _results = {})
  {
    return m_instance.AnswerPending(_outcome, 0, _results);
  }

  /// Runs to the end: what RunnerRun returned.
  [[nodiscard]] std::uint64_t Returned()
  {
    const Runtime::RunResult result = m_instance.Run(STEPS_MAX);
    Assert::IsTrue(result.status == Runtime::RunStatus::Returned, L"it must return");
    return result.value;
  }

private:
  static Runtime::Component Compiled(std::string_view _body)
  {
    const auto compiled = CompileWithLibrary({{"Program.c", Program(_body)}});
    Assert::IsTrue(compiled.has_value(), L"it must compile");
    std::expected<Runtime::Component, Runtime::VerifyError> component = Runtime::Component::Verify(compiled->component);
    Assert::IsTrue(component.has_value(), L"what ncc wrote must verify");
    return std::move(*component);
  }

  static Runtime::Instance Started(const Runtime::Component& _component, std::span<std::uint8_t> _memory)
  {
    std::vector<Runtime::ProvidedInterface> provided;
    std::vector<Runtime::ImportBinding> imports;
    for (const Runtime::ComponentInterface& listed : _component.Interfaces())
    {
      if (listed.role == PCode::InterfaceRole::Imported)
      {
        imports.push_back(
          Runtime::ImportBinding{.target = Runtime::ImportTarget::Provided, .index = static_cast<std::uint32_t>(provided.size())});
        provided.push_back(Runtime::ProvidedInterface{listed.hash, 1024});
      }
    }
    const Runtime::InstanceComponent member{&_component, _memory, imports};
    std::expected<Runtime::Instance, Runtime::StartFault> instance =
      Runtime::Instance::Start(std::span(&member, 1), provided, Runtime::InstanceLimits{TEST_FRAME_SLOTS_MAX});
    Assert::IsTrue(instance.has_value(), L"it must start");
    return std::move(*instance);
  }

  Runtime::Component m_component; // the two after it are made from it, in this order
  std::vector<std::uint8_t> m_memory;
  Runtime::Instance m_instance;
};

/// The program is refused with BadRetry on line `_line` of `_body`.
void AssertBadRetry(std::uint32_t _line, std::string_view _body)
{
  const auto compiled = CompileWithLibrary({{"Program.c", Program(_body)}});
  Assert::IsFalse(compiled.has_value(), Wide(_body).c_str());
  const NccCore::CompileError& error = compiled.error().First();
  Assert::AreEqual(static_cast<std::uint32_t>(NccCore::CompileFault::BadRetry), static_cast<std::uint32_t>(error.fault),
                   Wide(_body).c_str());
  const auto headLines = static_cast<std::uint32_t>(std::count(HEAD.begin(), HEAD.end(), '\n'));
  Assert::AreEqual(headLines + _line, error.place.line, Wide(_body).c_str());
}

} // namespace

TEST_CLASS(SplittableCallTests)
{
public:
  TEST_METHOD(TheTimeToWaitFollowsTheHandle)
  {
    constexpr std::array ANSWERS{DONE};
    const SeenRun run = RunRunner("NcResult RunnerRun(Runner* _runner) { (void)_runner; return JournalOpen(J, 5000000000u); }\n", ANSWERS);
    Assert::IsTrue(run.calls[0].attempt == PCode::CallAttempt::First);
    Assert::AreEqual(OPEN, run.calls[0].operation);
    Assert::IsTrue(run.calls[0].slots == std::vector<std::uint64_t>{1, 5'000'000'000});
    Assert::AreEqual(DONE, run.value);
  }

  TEST_METHOD(AReadPassesItsValuesAndThenItsRoom)
  {
    constexpr std::array ANSWERS{DONE};
    const SeenRun run = RunRunner(R"C(static uint8_t g_bytes[32];
static uint32_t g_byteCount;
NcResult RunnerRun(Runner* _runner)
{
  (void)_runner;
  return JournalRead(J, 7, 41, g_bytes, sizeof g_bytes, &g_byteCount);
}
)C",
                                  ANSWERS);
    const std::vector<std::uint64_t>& slots = run.calls[0].slots;
    Assert::AreEqual(READ, run.calls[0].operation);
    Assert::AreEqual(std::size_t{6}, slots.size());
    Assert::AreEqual(std::uint64_t{7}, slots[1]);
    Assert::AreEqual(std::uint64_t{41}, slots[2]);
    Assert::AreEqual(std::uint64_t{32}, slots[4]);
    Assert::IsTrue(slots[3] != 0 && slots[5] != 0 && slots[3] != slots[5]);
  }

  TEST_METHOD(ARetryIsTheSameCallMarked)
  {
    // The wait may differ: it is how long to wait, and no part of what is asked for.
    constexpr std::array ANSWERS{TIMED_OUT, TIMED_OUT, DONE};
    const SeenRun run = RunRunner(R"C(static const uint8_t ENTRY[3] = {1, 2, 3};
static uint64_t g_entry;
NcResult RunnerRun(Runner* _runner)
{
  (void)_runner;
  NcResult result = JournalAppend(J, 100, ENTRY, sizeof ENTRY, &g_entry);
  for (uint64_t wait = 200; result.outcome == NcOutcomeTimedOut; wait *= 2)
  {
    result = NC_RETRY(JournalAppend(J, wait, ENTRY, sizeof ENTRY, &g_entry));
  }
  return result;
}
)C",
                                  ANSWERS);
    Assert::AreEqual(DONE, run.value);
    Assert::IsTrue(run.calls[0].attempt == PCode::CallAttempt::First);
    constexpr std::array<std::uint64_t, 3> WAITS{100, 200, 400};
    for (std::size_t index = 0; index < run.calls.size(); ++index)
    {
      const SeenCall& call = run.calls[index];
      Assert::IsTrue(call.attempt == (index != 0 ? PCode::CallAttempt::Retry : PCode::CallAttempt::First));
      Assert::AreEqual(APPEND, call.operation);
      Assert::AreEqual(WAITS[index], call.slots[1]);
      std::vector<std::uint64_t> expected = run.calls[0].slots;
      expected[1] = WAITS[index];
      Assert::IsTrue(call.slots == expected);
    }
  }

  TEST_METHOD(ALookUpIsTheSameCallMarkedAsOne)
  {
    constexpr std::uint64_t NEEDS_CHECKING = PCode::MakeResultWord(PCode::Outcome::NeedsChecking, 0);
    constexpr std::array ANSWERS{NEEDS_CHECKING, NEEDS_CHECKING, DONE};
    const SeenRun run = RunRunner(R"C(static const uint8_t ENTRY[3] = {1, 2, 3};
static uint64_t g_entry;
NcResult RunnerRun(Runner* _runner)
{
  (void)_runner;
  NcResult result = JournalAppend(J, 100, ENTRY, sizeof ENTRY, &g_entry);
  while (result.outcome == NcOutcomeNeedsChecking)
  {
    result = NC_LOOK_UP(JournalAppend(J, 100, ENTRY, sizeof ENTRY, &g_entry));
  }
  return result;
}
)C",
                                  ANSWERS);
    Assert::AreEqual(DONE, run.value);
    for (std::size_t index = 0; index < run.calls.size(); ++index)
    {
      Assert::IsTrue(run.calls[index].attempt == (index == 0 ? PCode::CallAttempt::First : PCode::CallAttempt::LookUp));
      Assert::AreEqual(APPEND, run.calls[index].operation);
      Assert::IsTrue(run.calls[index].slots == run.calls[0].slots);
    }
  }

  TEST_METHOD(ACallIsMadeOneWay)
  {
    AssertBadRetry(1, "NcResult RunnerRun(Runner* _runner) { (void)_runner; return NC_LOOK_UP(NC_RETRY(JournalOpen(J, 1))); }\n");
    AssertBadRetry(1, "NcResult RunnerRun(Runner* _runner) { (void)_runner; return NC_RETRY((NC_LOOK_UP(JournalOpen(J, 1)))); }\n");
    AssertBadRetry(1, "NcResult RunnerRun(Runner* _runner) { (void)_runner; return NC_LOOK_UP(LampFlash(NC_IMPORT(Lamp))); }\n");
  }

  TEST_METHOD(OnlyTheCallItselfIsMarkedAndNotOneAmongItsArguments)
  {
    constexpr std::array ANSWERS{DONE, DONE};
    const SeenRun run = RunRunner(R"C(NcResult RunnerRun(Runner* _runner)
{
  (void)_runner;
  return NC_RETRY(JournalOpen(J, JournalOpen(J, 1).outcome));
}
)C",
                                  ANSWERS);
    Assert::IsTrue(run.calls[0].attempt == PCode::CallAttempt::First);
    Assert::IsTrue(run.calls[1].attempt == PCode::CallAttempt::Retry);
    Assert::AreEqual(std::uint64_t{1}, run.calls[1].slots[1]);
  }

  TEST_METHOD(ARetryOnAHandleInAVariableIsARetry)
  {
    constexpr std::array ANSWERS{TIMED_OUT, DONE};
    const SeenRun run = RunRunner(R"C(static NcResult Open(Journal* _journal)
{
  NcResult result = JournalOpen(_journal, 1);
  return result.outcome == NcOutcomeTimedOut ? NC_RETRY((JournalOpen(_journal, 1))) : result;
}
NcResult RunnerRun(Runner* _runner)
{
  (void)_runner;
  return Open(J);
}
)C",
                                  ANSWERS);
    Assert::IsTrue(run.calls[0].attempt == PCode::CallAttempt::First);
    Assert::IsTrue(run.calls[1].attempt == PCode::CallAttempt::Retry);
    Assert::AreEqual(DONE, run.value);
  }

  TEST_METHOD(AnExportAcrossASplittableLinkIsEnteredWithoutTheWait)
  {
    // The runtime keeps the time to wait, so the function is entered with the handle and the values, and reads a wait of
    // zero. Its own calls state the wait they want.
    constexpr std::array<std::uint64_t, 2> ARGUMENTS{0, 41};
    constexpr std::array ANSWERS{TIMED_OUT};
    const SeenRun run = RunExport(R"C(struct NC_INTERFACE(NC_SPLITTABLE) Desk;
typedef struct Desk Desk;
NcResult DeskAsk(Desk* _desk, uint64_t _waitNanoseconds, uint64_t _question) NC_WRITE;
NcResult DeskAsk(Desk* _desk, uint64_t _waitNanoseconds, uint64_t _question)
{
  (void)_desk;
  return JournalOpen(J, _waitNanoseconds + _question);
}
)C",
                                  ARGUMENTS, ANSWERS);
    Assert::AreEqual(std::uint64_t{41}, run.calls[0].slots[1]);
    Assert::AreEqual(TIMED_OUT, run.value);
  }

  TEST_METHOD(ARetryOfWhatCanNeverBeRetriedIsRefused)
  {
    // A read has no intent, a fused link no outcome that is unknown, and the rest are no call of an operation.
    AssertBadRetry(5, R"C(static uint8_t g_bytes[4];
static uint32_t g_count;
NcResult RunnerRun(Runner* _runner)
{ (void)_runner;
  return NC_RETRY(JournalRead(J, 1, 1, g_bytes, 4, &g_count));
}
)C");
    AssertBadRetry(1, "NcResult RunnerRun(Runner* _runner) { (void)_runner; return NC_RETRY(LampFlash(NC_IMPORT(Lamp))); }\n");
    AssertBadRetry(2, "static NcResult Help(void) { return JournalOpen(J, 1); }\n"
                      "NcResult RunnerRun(Runner* _runner) { (void)_runner; return NC_RETRY(Help()); }\n");
    AssertBadRetry(1, "NcResult RunnerRun(Runner* _runner) { (void)_runner; (void)NC_RETRY(1); return JournalOpen(J, 1); }\n");
    AssertBadRetry(1, "NcResult RunnerRun(Runner* _runner) { (void)_runner; return NC_RETRY((0, JournalOpen(J, 1))); }\n");
  }

  TEST_METHOD(ARetryOfTheComponentsOwnExportIsRefused)
  {
    // Inside the component that defines it, an operation is a function like any other, and no call leaves.
    AssertBadRetry(7, R"C(struct NC_INTERFACE(NC_SPLITTABLE) Desk;
typedef struct Desk Desk;
NcResult DeskAsk(Desk* _desk, uint64_t _waitNanoseconds) NC_WRITE;
NcResult DeskAsk(Desk* _desk, uint64_t _waitNanoseconds) { (void)_desk; return JournalOpen(J, _waitNanoseconds); }
NcResult RunnerRun(Runner* _runner)
{ (void)_runner;
  return NC_RETRY(DeskAsk(nullptr, 1));
}
)C");
  }

  TEST_METHOD(ARetryWhoseResultIsDroppedIsRefused)
  {
    const auto compiled = CompileWithLibrary(
      {{"Program.c",
        Program("NcResult RunnerRun(Runner* _runner) { (void)_runner; NC_RETRY(JournalOpen(J, 1)); return JournalOpen(J, 1); }\n")}});
    Assert::IsFalse(compiled.has_value());
    Assert::AreEqual(static_cast<std::uint32_t>(NccCore::CompileFault::ResultDiscarded),
                     static_cast<std::uint32_t>(compiled.error().First().fault));
  }

  TEST_METHOD(ARetryLoopRunsInAnInstanceUntilTheWriteIsResolved)
  {
    RunnerInstance runner(R"C(static const uint8_t ENTRY[3] = {1, 2, 3};
NcResult RunnerRun(Runner* _runner)
{
  (void)_runner;
  uint64_t entry = 0;
  NcResult result = JournalAppend(J, 100, ENTRY, sizeof ENTRY, &entry);
  while (result.outcome == NcOutcomeTimedOut)
  {
    result = NC_RETRY(JournalAppend(J, 200, ENTRY, sizeof ENTRY, &entry));
  }
  return (NcResult){result.outcome, NC_DETAIL_FIRST + (uint32_t)entry};
}
)C");
    const Runtime::OutgoingCall first = runner.NextCall();
    const std::vector<std::uint8_t> message(first.message.begin(), first.message.end());
    Assert::IsTrue(first.attempt == PCode::CallAttempt::First);
    Assert::AreEqual(std::uint64_t{100}, first.waitNanoseconds);
    Assert::IsTrue(runner.Answer(PCode::Outcome::TimedOut) == Runtime::AnswerStatus::Delivered);

    const Runtime::OutgoingCall second = runner.NextCall();
    Assert::IsTrue(second.attempt == PCode::CallAttempt::Retry);
    Assert::AreEqual(std::uint64_t{200}, second.waitNanoseconds);
    Assert::AreEqual(first.entryNumber, second.entryNumber);
    Assert::AreEqual(first.callNumber, second.callNumber);
    Assert::IsTrue(std::ranges::equal(message, second.message));
    // That this attempt was never sent says nothing of the write, so the app may not be told so and end its loop.
    Assert::IsTrue(runner.Answer(PCode::Outcome::Unreachable) == Runtime::AnswerStatus::OnlyTheAttempt);
    Assert::IsTrue(runner.Answer(PCode::Outcome::TimedOut) == Runtime::AnswerStatus::Delivered);

    Assert::IsTrue(runner.NextCall().attempt == PCode::CallAttempt::Retry);
    constexpr std::array<std::uint8_t, 8> ENTRY_NUMBER{7};
    Assert::IsTrue(runner.Answer(PCode::Outcome::Done, ENTRY_NUMBER) == Runtime::AnswerStatus::Delivered);
    Assert::AreEqual(PCode::MakeResultWord(PCode::Outcome::Done, 256 + 7), runner.Returned());
  }

  TEST_METHOD(ARetryWithOtherBytesIsRefusedAndTheWriteStaysUnresolved)
  {
    // Each detail NeuronCore gives is handed out as one of the component's own, since those below 256 do not pass.
    RunnerInstance runner(R"C(NcResult RunnerRun(Runner* _runner)
{
  (void)_runner;
  uint64_t entry = 0;
  uint8_t bytes[2] = {1, 2};
  (void)JournalAppend(J, 1, bytes, sizeof bytes, &entry);
  bytes[1] = 3;
  const NcResult differs = NC_RETRY(JournalAppend(J, 1, bytes, sizeof bytes, &entry));
  const NcResult unresolved = JournalOpen(J, 1);
  bytes[1] = 2;
  const NcResult same = NC_RETRY(JournalAppend(J, 1, bytes, sizeof bytes, &entry));
  const NcResult nothing = NC_RETRY(JournalAppend(J, 1, bytes, sizeof bytes, &entry));
  return (NcResult){same.outcome, 1000 + 100 * differs.detail + 10 * unresolved.detail + nothing.detail};
}
)C");
    static_cast<void>(runner.NextCall());
    Assert::IsTrue(runner.Answer(PCode::Outcome::TimedOut) == Runtime::AnswerStatus::Delivered);
    Assert::IsTrue(runner.NextCall().attempt == PCode::CallAttempt::Retry);
    constexpr std::array<std::uint8_t, 8> ENTRY_NUMBER{1};
    Assert::IsTrue(runner.Answer(PCode::Outcome::Done, ENTRY_NUMBER) == Runtime::AnswerStatus::Delivered);
    // RetryDiffers is 7, Unresolved 5, NothingToRetry 6.
    Assert::AreEqual(PCode::MakeResultWord(PCode::Outcome::Done, 1756), runner.Returned());
  }
};

} // namespace Neuron::NccCoreTests
