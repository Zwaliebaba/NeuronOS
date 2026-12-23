// Tests/NccCoreTests/DemonstratorTests.cpp
//
// The demonstrator's components (ADR-068), compiled from Apps/ as the solution compiles them and run on the
// interpreter, with this file standing where the runtime service would: it answers each call a component makes of a
// provided interface. What the runtime does with a kept write, and what crosses between machines, is not held here.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// The answer a stand-in gives: an outcome, and the results in the interface's encoding.
struct Reply
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::vector<std::uint8_t> results;
  PCode::Detail detail = PCode::Detail::None;
};

/// A call of a provided interface: "Interface.operation" by the operation's place, and how it was made.
struct Asked
{
  std::string call;
  std::vector<std::uint8_t> message;
  PCode::CallAttempt attempt = PCode::CallAttempt::First;
};

struct Demonstrated
{
  Runtime::RunStatus end = Runtime::RunStatus::NotInCall;
  PCode::Outcome outcome = PCode::Outcome::Done; // of the operation that was entered
  std::vector<std::uint8_t> answer;
  std::vector<Asked> calls; // those of every interface but the console
  std::string console;
};

std::string Text(std::span<const std::uint8_t> _bytes)
{
  return std::string(_bytes.begin(), _bytes.end());
}

void Append(std::vector<std::uint8_t>& _bytes, std::uint64_t _value, std::size_t _count)
{
  for (std::size_t index = 0; index < _count; ++index)
  {
    _bytes.push_back(static_cast<std::uint8_t>(_value >> (8 * index)));
  }
}

std::vector<std::uint8_t> Number(std::uint64_t _value, std::size_t _count = 8)
{
  std::vector<std::uint8_t> bytes;
  Append(bytes, _value, _count);
  return bytes;
}

/// Compiles the app's one `.c` file with the library, enters operation `_operation` of the interface `_exported` with
/// `_message`, and answers each call out with `_reply`. The console answers itself.
Demonstrated RunApp(std::string_view _app, std::string_view _exported, std::uint32_t _operation, const std::vector<std::uint8_t>& _message,
                    const std::function<Reply(const Asked&)>& _reply)
{
  const std::string name = "Apps/" + std::string(_app) + "/" + std::string(_app) + ".c";
  std::ifstream stream(RepositoryRoot() / name, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
  Assert::IsFalse(text.empty(), L"the app's source");

  const auto compiled = CompileWithLibrary({{name, text}});
  Assert::IsTrue(compiled.has_value(), L"ncc builds the app");
  const std::expected<Runtime::Component, Runtime::VerifyError> component = Runtime::Component::Verify(compiled->component);
  Assert::IsTrue(component.has_value(), L"what ncc wrote verifies");

  std::vector<Runtime::ProvidedInterface> provided;
  std::vector<Runtime::ImportBinding> imports;
  std::vector<std::string> providedNames;
  std::uint32_t exportedIndex = 0xFFFFFFFFu;
  const std::span<const Runtime::ComponentInterface> interfaces = component->Interfaces();
  for (std::uint32_t index = 0; index < interfaces.size(); ++index)
  {
    if (interfaces[index].role == PCode::InterfaceRole::Imported)
    {
      imports.push_back(Runtime::ImportBinding{Runtime::ImportTarget::Provided, static_cast<std::uint32_t>(provided.size()), 0});
      provided.push_back(Runtime::ProvidedInterface{interfaces[index].hash, 1u << 20u});
      providedNames.push_back(Text(interfaces[index].description.name));
    }
    else if (interfaces[index].role == PCode::InterfaceRole::Exported && Text(interfaces[index].description.name) == _exported)
    {
      exportedIndex = index;
    }
  }
  Assert::AreNotEqual(0xFFFFFFFFu, exportedIndex, L"the app exports the interface");

  std::vector<std::uint8_t> memory(component->Header().memoryBytes, 0);
  const Runtime::InstanceComponent member{&*component, memory, imports};
  std::expected<Runtime::Instance, Runtime::StartFault> instance =
    Runtime::Instance::Start(std::span(&member, 1), provided, Runtime::InstanceLimits{TEST_FRAME_SLOTS_MAX});
  Assert::IsTrue(instance.has_value(), L"the instance starts");

  Runtime::CallTerms terms;
  if (interfaces[exportedIndex].description.linkKind == PCode::LinkKind::Splittable)
  {
    terms.deadlineNanoseconds = 1'000'000'000'000;
  }
  PCode::Detail detail = PCode::Detail::None;
  Assert::IsTrue(instance->Call(0, exportedIndex, _operation, _message, detail, terms) == Runtime::EnterStatus::Entered, L"entered");

  Demonstrated run;
  while (true)
  {
    const Runtime::RunResult result = instance->Run(PROGRAM_STEPS_MAX);
    run.end = result.status;
    if (result.status != Runtime::RunStatus::CallsOut)
    {
      if (result.status == Runtime::RunStatus::Returned)
      {
        run.outcome = static_cast<PCode::Outcome>(result.value & 0xFFFFFFFFu);
        const std::span<const std::uint8_t> answer = instance->AnswerBytes();
        run.answer.assign(answer.begin(), answer.end());
      }
      return run;
    }
    const Runtime::OutgoingCall call = instance->PendingCall();
    const std::string& interfaceName = providedNames[call.providedIndex];
    if (interfaceName == "NcConsole")
    {
      // The stream as 4 bytes, then the bytes as a count of 4 bytes and the bytes.
      const std::uint64_t count = ReadLittle(call.message, 4, 4);
      run.console.append(reinterpret_cast<const char*>(call.message.data()) + 8, count);
      Assert::IsTrue(instance->AnswerPending(PCode::Outcome::Done, 0, {}) == Runtime::AnswerStatus::Delivered);
      continue;
    }
    Asked asked{interfaceName + "." + std::to_string(call.operation), {call.message.begin(), call.message.end()}, call.attempt};
    run.calls.push_back(asked);
    Assert::IsTrue(run.calls.size() < 100, L"the app goes on for ever");
    const Reply reply = _reply(asked);
    Assert::IsTrue(instance->AnswerPending(reply.outcome, static_cast<std::uint32_t>(reply.detail), reply.results) ==
                     Runtime::AnswerStatus::Delivered,
                   L"the answer is taken");
  }
}

std::string Calls(const Demonstrated& _run)
{
  std::string calls;
  for (const Asked& asked : _run.calls)
  {
    calls += asked.call;
    calls += asked.attempt == PCode::CallAttempt::First ? ";" : asked.attempt == PCode::CallAttempt::Retry ? " again;" : " looked up;";
  }
  return calls;
}

/// The state an object's watch gives.
Reply State(std::uint64_t _version, std::uint32_t _isNotYetSynced, std::uint32_t _pendingCount)
{
  std::vector<std::uint8_t> bytes = Number(_version);
  Append(bytes, _isNotYetSynced, 4);
  Append(bytes, _pendingCount, 4);
  return {PCode::Outcome::Done, bytes};
}

/// What TallyRecord returns: the value, and whether the post is owed.
Reply Recorded(std::uint64_t _value, std::uint32_t _isOwed)
{
  std::vector<std::uint8_t> bytes = Number(_value);
  Append(bytes, _isOwed, 4);
  return {PCode::Outcome::Done, bytes};
}

/// NcProgramRun with one argument.
std::vector<std::uint8_t> ProgramMessage()
{
  std::vector<std::uint8_t> message = Number(2, 4);
  message.push_back('c');
  message.push_back(0);
  return message;
}

Demonstrated RunCaller(const std::function<Reply(const Asked&)>& _reply)
{
  return RunApp("Caller", "NcProgram", 0, ProgramMessage(), _reply);
}

} // namespace

TEST_CLASS(DemonstratorTests)
{
public:
  TEST_METHOD(TheCallerPrintsEachOutcomeAndEachChangeOfState)
  {
    int watchCount = 0;
    const Demonstrated run = RunCaller(
      [&watchCount](const Asked& _asked) -> Reply
      {
        if (_asked.call == "Tally.0")
        {
          return Recorded(1, 1);
        }
        if (_asked.call == "Tally.1")
        {
          return {PCode::Outcome::Done, Number(1)};
        }
        ++watchCount;
        if (watchCount == 2)
        {
          return {PCode::Outcome::TimedOut, {}};
        }
        return watchCount == 1 ? State(1, 1, 1) : State(2, 0, 0);
      });
    Assert::AreEqual(std::string("caller: read: done, the tally is 1\n"
                                 "caller: record: done, the tally is 1, the post is owed\n"
                                 "caller: read: done, the tally is 1\n"
                                 "caller: the object is not yet synced, writes owed: 1\n"
                                 "caller: the object is synced, writes owed: 0\n"
                                 "caller: read: done, the tally is 1\n"),
                     run.console);
    Assert::AreEqual(std::uint64_t{0}, ReadLittle(run.answer, 0, 4), L"status");
  }

  TEST_METHOD(ARecordThatTimesOutIsAskedForAgainAsTheSameWrite)
  {
    int recordCount = 0;
    const Demonstrated run = RunCaller(
      [&recordCount](const Asked& _asked) -> Reply
      {
        if (_asked.call == "Tally.0")
        {
          ++recordCount;
          return recordCount == 1 ? Reply{PCode::Outcome::TimedOut, {}} : Recorded(1, 0);
        }
        return _asked.call == "Tally.1" ? Reply{PCode::Outcome::Done, Number(1)} : State(1, 0, 0);
      });
    Assert::AreEqual(std::string("Tally.1;Tally.0;Tally.0 again;Tally.1;NcWatch.0;Tally.1;"), Calls(run));
    Assert::IsTrue(run.console.find("caller: record: timed out\ncaller: record: done, the tally is 1\n") != std::string::npos);
  }

  TEST_METHOD(ARecordThatNeedsCheckingIsLookedUp)
  {
    int recordCount = 0;
    const Demonstrated run = RunCaller(
      [&recordCount](const Asked& _asked) -> Reply
      {
        if (_asked.call == "Tally.0")
        {
          ++recordCount;
          return recordCount == 1 ? Reply{PCode::Outcome::NeedsChecking, {}} : Recorded(1, 0);
        }
        return _asked.call == "Tally.1" ? Reply{PCode::Outcome::Done, Number(1)} : State(1, 0, 0);
      });
    Assert::AreEqual(std::string("Tally.1;Tally.0;Tally.0 looked up;Tally.1;NcWatch.0;Tally.1;"), Calls(run));
    Assert::IsTrue(run.console.find("caller: record: needs checking\ncaller: record: done, the tally is 1\n") != std::string::npos);
  }

  TEST_METHOD(ARecordThatNeverHappenedIsMadeAnew)
  {
    int recordCount = 0;
    const Demonstrated run = RunCaller(
      [&recordCount](const Asked& _asked) -> Reply
      {
        if (_asked.call == "Tally.0")
        {
          ++recordCount;
          return recordCount == 1   ? Reply{PCode::Outcome::NeedsChecking, {}}
                 : recordCount == 2 ? Reply{PCode::Outcome::NotCommitted, {}, PCode::Detail::NeverHappened}
                                    : Recorded(1, 0);
        }
        return _asked.call == "Tally.1" ? Reply{PCode::Outcome::Done, Number(1)} : State(1, 0, 0);
      });
    Assert::AreEqual(std::string("Tally.1;Tally.0;Tally.0 looked up;Tally.0;Tally.1;NcWatch.0;Tally.1;"), Calls(run));
    Assert::AreEqual(std::uint64_t{0}, ReadLittle(run.answer, 0, 4), L"status");
  }

  TEST_METHOD(ARecordThatStaysUnknownIsNotMadeAgain)
  {
    const Demonstrated run = RunCaller(
      [](const Asked& _asked) -> Reply
      {
        return _asked.call == "Tally.0" ? Reply{PCode::Outcome::NeedsChecking, {}, PCode::Detail::StillUnknown}
                                        : Reply{PCode::Outcome::Done, Number(1)};
      });
    Assert::AreEqual(std::string("Tally.1;Tally.0;Tally.0 looked up;"), Calls(run));
    Assert::AreEqual(std::uint64_t{1}, ReadLittle(run.answer, 0, 4), L"status");
  }

  TEST_METHOD(TheCallerGivesUpOnAnObjectThatNeverSettles)
  {
    int watchCount = 0;
    const Demonstrated run = RunCaller(
      [&watchCount](const Asked& _asked) -> Reply
      {
        if (_asked.call == "Tally.0")
        {
          return Recorded(1, 1);
        }
        if (_asked.call == "Tally.1")
        {
          return {PCode::Outcome::Done, Number(1)};
        }
        ++watchCount;
        return watchCount == 1 ? State(1, 1, 1) : Reply{PCode::Outcome::TimedOut, {}};
      });
    Assert::AreEqual(25, watchCount);
    Assert::IsTrue(run.console.find("caller: gave up waiting for a change\n") != std::string::npos);
    Assert::AreEqual(std::uint64_t{1}, ReadLittle(run.answer, 0, 4), L"status");
  }

  TEST_METHOD(ARecordIsCountedAndThenPosted)
  {
    const Demonstrated run = RunApp("Tally", "Tally", 0, Number(5),
                                    [](const Asked& _asked) -> Reply
                                    {
                                      if (_asked.call == "Ledger.0" || _asked.call == "NcCounter.1")
                                      {
                                        return {PCode::Outcome::Done, Number(5)};
                                      }
                                      return {};
                                    });
    Assert::AreEqual(std::string("NcCounter.0;Ledger.0;NcCounter.1;"), Calls(run));
    Assert::IsTrue(run.outcome == PCode::Outcome::Done);
    Assert::AreEqual(std::uint64_t{5}, ReadLittle(run.answer, 0, 8));
    Assert::AreEqual(std::uint64_t{0}, ReadLittle(run.answer, 8, 4), L"nothing owed");
  }

  TEST_METHOD(APostThatCantBeSentIsKeptAndTheRecordIsDone)
  {
    for (const PCode::Outcome outcome :
         {PCode::Outcome::Unreachable, PCode::Outcome::TimedOut, PCode::Outcome::Busy, PCode::Outcome::NotCommitted})
    {
      const Demonstrated run = RunApp("Tally", "Tally", 0, Number(5),
                                      [outcome](const Asked& _asked) -> Reply
                                      {
                                        if (_asked.call == "Ledger.0")
                                        {
                                          return {outcome, {}};
                                        }
                                        return _asked.call == "NcCounter.1" ? Reply{PCode::Outcome::Done, Number(5)} : Reply{};
                                      });
      Assert::AreEqual(std::string("NcCounter.0;Ledger.0;NcKeeper.0;NcCounter.1;"), Calls(run));
      Assert::IsTrue(run.outcome == PCode::Outcome::Done);
      Assert::AreEqual(std::uint64_t{1}, ReadLittle(run.answer, 8, 4), L"the post is owed");
    }
  }

  TEST_METHOD(ARecordWhosePostCantBeKeptSaysSo)
  {
    const Demonstrated run = RunApp("Tally", "Tally", 0, Number(5),
                                    [](const Asked& _asked) -> Reply
                                    {
                                      if (_asked.call == "Ledger.0")
                                      {
                                        return {PCode::Outcome::Unreachable, {}};
                                      }
                                      return _asked.call == "NcKeeper.0" ? Reply{PCode::Outcome::Rejected, {}} : Reply{};
                                    });
    Assert::IsTrue(run.outcome == PCode::Outcome::Rejected);
  }

  TEST_METHOD(TheMergeObjectSaysHowAKeptPostEnded)
  {
    std::vector<std::uint8_t> message = Number(5);
    Append(message, 1, 4);
    Append(message, 0, 4);
    const Demonstrated run = RunApp("Tally", "NcKept", 0, message, [](const Asked&) -> Reply { return {}; });
    Assert::AreEqual(std::string("tally: the kept post of 5 ended with outcome 1, detail 0\n"), run.console);
  }

  TEST_METHOD(APostAddsToTheLedgersValueAndSaysSo)
  {
    const Demonstrated run = RunApp("Ledger", "Ledger", 0, Number(5),
                                    [](const Asked& _asked) -> Reply
                                    {
                                      if (_asked.call != "NcValue.0")
                                      {
                                        return {};
                                      }
                                      std::vector<std::uint8_t> value = Number(8, 4);
                                      Append(value, 2, 8);
                                      return {PCode::Outcome::Done, value};
                                    });
    Assert::AreEqual(std::string("NcValue.0;NcValue.1;"), Calls(run));
    Assert::AreEqual(std::uint64_t{7}, ReadLittle(run.answer, 0, 8));
    Assert::AreEqual(std::string("ledger: posted 5, total 7\n"), run.console);
  }
};

} // namespace Neuron::NccCoreTests
