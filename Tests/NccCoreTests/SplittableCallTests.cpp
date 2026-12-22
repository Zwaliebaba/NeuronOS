// Tests/NccCoreTests/SplittableCallTests.cpp
//
// What ncc makes of calls across a splittable link, and of a retry of one (ADR-047; Design/Components.md, "The
// interface's encoding" and "Handles and protocol state"). The components are compiled, verified and run on the
// interpreter with this file standing where the instance would: it reads what each `calli` and `retryi` was given, and
// answers it. So what is held here is ncc's half, and which outcome a retry gets is the runtime's.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include "PCode/Outcome.h"
#include "Runtime/Member.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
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
  bool isRetry = false;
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
    call.isRetry = run.isRetry;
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
    Assert::IsFalse(run.calls[0].isRetry);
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
    Assert::IsFalse(run.calls[0].isRetry);
    constexpr std::array<std::uint64_t, 3> WAITS{100, 200, 400};
    for (std::size_t index = 0; index < run.calls.size(); ++index)
    {
      const SeenCall& call = run.calls[index];
      Assert::AreEqual(index != 0, call.isRetry);
      Assert::AreEqual(APPEND, call.operation);
      Assert::AreEqual(WAITS[index], call.slots[1]);
      std::vector<std::uint64_t> expected = run.calls[0].slots;
      expected[1] = WAITS[index];
      Assert::IsTrue(call.slots == expected);
    }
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
    Assert::IsFalse(run.calls[0].isRetry);
    Assert::IsTrue(run.calls[1].isRetry);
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
    Assert::IsFalse(run.calls[0].isRetry);
    Assert::IsTrue(run.calls[1].isRetry);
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
};

} // namespace Neuron::NccCoreTests
