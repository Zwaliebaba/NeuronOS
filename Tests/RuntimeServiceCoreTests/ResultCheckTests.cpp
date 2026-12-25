// Tests/RuntimeServiceCoreTests/ResultCheckTests.cpp
//
// Running a component again to check a result (ADR-092). The instance is the real interpreter, given what the runtime
// sends an instance's process and nothing else.
#include "pch.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "PCode/ComponentShape.h"
#include "Runtime/Component.h"
#include "Runtime/ComponentShape.h"
#include "Runtime/Instance.h"
#include "RuntimeServiceCore/RuntimeCore.h"
#include "Tests/RuntimeServiceCoreTests/World.h"
#include "Tools/Assembler/Assembler.h"
#include "Tools/OutsideMock/ConfinedRun.h"
#include "Tools/OutsideMock/SampleJob.h"

#include <array>
#include <deque>
#include <memory>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Encoding::CheckResult;
using Encoding::RecordedAnswer;
using PCode::Outcome;
using RuntimeServiceCore::Neighbor;

constexpr std::uint64_t SECOND = 1'000'000'000;
constexpr std::uint64_t START = 5 * SECOND;

[[nodiscard]] std::vector<std::uint8_t> TwoNumbers(std::uint64_t _first, std::uint64_t _second)
{
  std::vector<std::uint8_t> bytes = Bytes64(_first);
  const std::vector<std::uint8_t> second = Bytes64(_second);
  bytes.insert(bytes.end(), second.begin(), second.end());
  return bytes;
}

/// The interpreter as an instance's process has it.
struct Interpreter
{
  std::vector<Runtime::Component> components;
  std::vector<std::uint8_t> memory;
  std::vector<Runtime::ImportBinding> imports;
  std::unique_ptr<Runtime::Instance> instance;
  std::uint64_t enterTag = 0;
  std::uint64_t lastCall = 0;
};

/// A runtime of which only the checks are asked. It has an answer for every neighbor that a check may turn to, and
/// notes when it turns to another.
class Checker
{
public:
  Checker()
  {
    const auto assembled = Assembler::Assemble(OutsideMock::JOB_TEXT);
    Assert::IsTrue(assembled.has_value());
    component = *assembled;
    const auto verified = Runtime::Component::Verify(component);
    Assert::IsTrue(verified.has_value());
    model = verified->Interfaces()[0].hash;
    job = verified->Interfaces()[1].hash;
    shape = Runtime::ShapeOf(*verified);
    // Whatever the runtime stands behind for an app, the component imports it: were a check served as an app's call is,
    // it would reach the console, a counter, a value or another object here.
    RuntimeServiceCore::RuntimeSettings settings;
    settings.interfaces.console = model;
    settings.interfaces.counter = model;
    settings.interfaces.value = model;
    settings.interfaces.keeper = model;
    settings.interfaces.watch = model;
    m_core = std::make_unique<RuntimeServiceCore::RuntimeCore>(settings);
  }

  [[nodiscard]] CheckResult Adding(std::uint64_t _first, std::uint64_t _second, std::uint64_t _sum) const
  {
    return {.component = component,
            .shape = shape,
            .interfaceHash = job,
            .operation = OutsideMock::ADD,
            .values = TwoNumbers(_first, _second),
            .answers = {},
            .outcome = Outcome::Done,
            .detail = 0,
            .result = Bytes64(_sum)};
  }
  /// The component asks the machine about a number, and gives its answer.
  [[nodiscard]] CheckResult Asking(std::uint64_t _question, std::uint64_t _answer) const
  {
    return {.component = component,
            .shape = shape,
            .interfaceHash = job,
            .operation = OutsideMock::ASK,
            .values = Bytes64(_question),
            .answers = {{.interfaceHash = model,
                         .operation = 0,
                         .values = Bytes64(_question),
                         .outcome = Outcome::Done,
                         .detail = 0,
                         .results = Bytes64(_answer)}},
            .outcome = Outcome::Done,
            .detail = 0,
            .result = Bytes64(_answer)};
  }

  std::uint64_t Ask(const CheckResult& _asked, std::uint64_t _deadline = START + 30 * SECOND)
  {
    const auto record = Encoding::WriteBrokerToRuntime(Encoding::BrokerToRuntime{_asked});
    Assert::IsTrue(record.has_value());
    m_core->OnCall(Neighbor::Broker, 0, ++m_lastCall, _deadline, *record, Now());
    return m_lastCall;
  }
  /// Takes one step. False when there is nothing to do.
  bool Step()
  {
    for (RuntimeServiceCore::Output& output : m_core->TakeOutputs())
    {
      m_outputs.push_back(std::move(output));
    }
    if (m_outputs.empty())
    {
      return false;
    }
    const RuntimeServiceCore::Output output = std::move(m_outputs.front());
    m_outputs.pop_front();
    Take(output);
    return true;
  }
  void Run()
  {
    while (Step())
    {
    }
  }
  /// Checks one result to its end. None where the runtime says that it could not.
  [[nodiscard]] std::optional<bool> Check(const CheckResult& _asked)
  {
    const std::uint64_t call = Ask(_asked);
    Run();
    return VerdictOf(call);
  }
  [[nodiscard]] std::optional<bool> VerdictOf(std::uint64_t _call) const
  {
    Assert::IsTrue(verdicts.contains(_call), L"the broker got no answer");
    return verdicts.at(_call);
  }
  void PassTime(std::uint64_t _nanoseconds)
  {
    m_now += _nanoseconds;
    m_core->OnTime(Now());
  }
  void LoseInstances()
  {
    for (const std::uint64_t number : std::exchange(running, {}))
    {
      m_core->OnInstanceGone(number, Now());
    }
  }

  std::vector<std::uint8_t> component;
  PCode::ComponentShape shape; // as the manifest of its app would say it
  Crypto::Hash256 model{};
  Crypto::Hash256 job{};
  std::map<std::uint64_t, std::optional<bool>> verdicts;
  std::set<std::uint64_t> running; // the numbers of the instances
  std::size_t launchCount = 0;
  bool hasRoom = true;        // for an instance
  bool isNumberTaken = false; // once

private:
  [[nodiscard]] RuntimeServiceCore::Moment Now() const
  {
    return {.monotonicNanoseconds = m_now, .wallNanoseconds = 1};
  }

  void Take(const RuntimeServiceCore::Output& _output)
  {
    if (const auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&_output))
    {
      if (call->to == Neighbor::Launcher)
      {
        ToLauncher(*call);
        return;
      }
      Assert::IsTrue(call->to == Neighbor::Instance, L"a check turned to another service");
      ToInstance(*call);
      return;
    }
    if (const auto* answer = std::get_if<RuntimeServiceCore::OutgoingAnswer>(&_output))
    {
      if (answer->to == Neighbor::Broker)
      {
        const auto read = Encoding::ReadBrokerToRuntimeAnswer(answer->record);
        Assert::IsTrue(read.has_value());
        const auto* checked = read->results ? std::get_if<Encoding::ResultChecked>(&*read->results) : nullptr;
        Assert::AreEqual(read->outcome == Outcome::Done, checked != nullptr);
        Assert::IsTrue(verdicts.emplace(answer->call, checked != nullptr ? std::optional(checked->isSame) : std::nullopt).second,
                       L"the broker was answered twice");
        return;
      }
      Assert::IsTrue(answer->to == Neighbor::Instance);
      Interpreter& of = m_interpreters.at(answer->instance);
      const auto read = Encoding::ReadInstanceToRuntimeAnswer(answer->record);
      Assert::IsTrue(read.has_value());
      const auto* results = read->results ? std::get_if<Encoding::CallOutResults>(&*read->results) : nullptr;
      Assert::IsTrue(
        of.instance->AnswerPending(read->outcome, read->detail, results != nullptr ? results->values : std::vector<std::uint8_t>{}) ==
        Runtime::AnswerStatus::Delivered);
      GoOn(answer->instance);
      return;
    }
    Assert::IsTrue(std::holds_alternative<RuntimeServiceCore::InstanceDropped>(_output), L"a check had an effect");
  }

  void ToLauncher(const RuntimeServiceCore::OutgoingCall& _call)
  {
    const auto read = Encoding::ReadLauncherCall(_call.record);
    Assert::IsTrue(read.has_value());
    auto said = Encoding::LauncherAnswer::Done;
    if (const auto* launch = std::get_if<Encoding::LaunchInstance>(&*read))
    {
      ++launchCount;
      said = !hasRoom                              ? Encoding::LauncherAnswer::NotStarted
             : std::exchange(isNumberTaken, false) ? Encoding::LauncherAnswer::NumberInUse
                                                   : Encoding::LauncherAnswer::Done;
      if (said == Encoding::LauncherAnswer::Done)
      {
        running.insert(launch->instance);
        m_core->OnInstanceChannel(launch->instance, Now());
      }
    }
    else if (const auto* end = std::get_if<Encoding::EndInstance>(&*read))
    {
      said = running.erase(end->instance) != 0 ? Encoding::LauncherAnswer::Done : Encoding::LauncherAnswer::NoSuchInstance;
    }
    m_core->OnAnswer(_call.tag, *Encoding::WriteLauncherAnswer(said), Now());
  }

  void ToInstance(const RuntimeServiceCore::OutgoingCall& _call)
  {
    auto read = Encoding::ReadRuntimeToInstance(_call.record);
    Assert::IsTrue(read.has_value());
    Interpreter& of = m_interpreters[_call.instance];
    if (const auto* start = std::get_if<Encoding::StartInstance>(&*read))
    {
      Assert::AreEqual(std::size_t{1}, start->members.size());
      // As an instance's process does it (InstanceCore/InstanceProgram.cpp).
      auto verified = Runtime::Component::Verify(start->members[0].component);
      if (!verified || Runtime::ShapeOf(*verified) != start->members[0].shape)
      {
        Reply(_call.tag, {.outcome = Outcome::Rejected, .detail = 0, .results = std::nullopt});
        return;
      }
      of.components.push_back(std::move(*verified));
      of.memory.resize(static_cast<std::size_t>(of.components[0].Header().memoryBytes));
      for (const Encoding::InstanceImport& entry : start->members[0].imports)
      {
        const auto& given = std::get<Encoding::ProvidedImport>(entry);
        of.imports.push_back(
          {.target = Runtime::ImportTarget::Provided, .index = given.providedIndex, .interfaceIndex = 0, .tag = given.handle});
      }
      std::vector<Runtime::ProvidedInterface> provided;
      provided.reserve(start->provided.size());
      for (const Encoding::InstanceProvision& provision : start->provided)
      {
        provided.push_back({.hash = provision.interfaceHash, .messageBytesMax = provision.messageBytesMax});
      }
      const Runtime::InstanceComponent part{.component = of.components.data(), .memory = of.memory, .imports = of.imports};
      auto instance = Runtime::Instance::Start(
        {&part, 1}, provided, {.frameSlotCountMax = start->frameSlotCountMax, .receivedHandleCountMax = start->receivedHandleCountMax});
      Assert::IsTrue(instance.has_value());
      of.instance = std::make_unique<Runtime::Instance>(std::move(*instance));
      Reply(_call.tag, {.results = Encoding::InstanceStarted{}});
      return;
    }
    const auto& enter = std::get<Encoding::EnterInstance>(*read);
    PCode::Detail detail = PCode::Detail::None;
    if (of.instance->Call(enter.memberIndex, enter.interfaceIndex, enter.operation, enter.values, detail,
                          {.deadlineNanoseconds = _call.deadlineNanoseconds, .handles = {}}) != Runtime::EnterStatus::Entered)
    {
      Reply(_call.tag, {.outcome = Outcome::Rejected, .detail = static_cast<std::uint32_t>(detail), .results = std::nullopt});
      return;
    }
    of.enterTag = _call.tag;
    GoOn(_call.instance);
  }

  void GoOn(std::uint64_t _number)
  {
    Interpreter& of = m_interpreters.at(_number);
    const Runtime::RunResult result = of.instance->Run(1'000'000);
    if (result.status == Runtime::RunStatus::CallsOut)
    {
      const Runtime::OutgoingCall pending = of.instance->PendingCall();
      const auto record = Encoding::WriteInstanceToRuntime(Encoding::CallOut{.handle = pending.tag,
                                                                             .operation = pending.operation,
                                                                             .attempt = pending.attempt,
                                                                             .entryNumber = pending.entryNumber,
                                                                             .callNumber = pending.callNumber,
                                                                             .passedHandles = {},
                                                                             .values = {pending.message.begin(), pending.message.end()}});
      m_core->OnCall(Neighbor::Instance, _number, ++of.lastCall, m_now + SECOND, *record, Now());
      return;
    }
    Encoding::InstanceEntered entered{.end = Encoding::InstanceFaulted{.kind = 1}};
    if (result.status == Runtime::RunStatus::Returned)
    {
      entered.end = Encoding::OperationReturned{.outcome = static_cast<Outcome>(result.value & 0xFFFF'FFFFu),
                                                .detail = static_cast<std::uint32_t>(result.value >> 32u),
                                                .handles = {},
                                                .values = {of.instance->AnswerBytes().begin(), of.instance->AnswerBytes().end()}};
    }
    Reply(of.enterTag, {.results = std::move(entered)});
  }

  void Reply(std::uint64_t _tag, const Encoding::RuntimeToInstanceAnswer& _answer)
  {
    m_core->OnAnswer(_tag, *Encoding::WriteRuntimeToInstanceAnswer(_answer), Now());
  }

  std::unique_ptr<RuntimeServiceCore::RuntimeCore> m_core;
  std::deque<RuntimeServiceCore::Output> m_outputs;
  std::map<std::uint64_t, Interpreter> m_interpreters;
  std::uint64_t m_lastCall = 0;
  std::uint64_t m_now = START;
};

} // namespace

TEST_CLASS(ResultCheckTests)
{
public:
  TEST_METHOD(ARightResultIsTheSameAndAWrongOneIsNot)
  {
    Checker checker;
    Assert::IsTrue(checker.Check(checker.Adding(40, 2, 42)) == true);
    Assert::IsTrue(checker.Check(checker.Adding(40, 2, 43)) == false);
    CheckResult asked = checker.Adding(40, 2, 42);
    asked.outcome = Outcome::Rejected;
    asked.result.clear();
    Assert::IsTrue(checker.Check(asked) == false);
    asked = checker.Adding(40, 2, 42);
    asked.detail = 256;
    Assert::IsTrue(checker.Check(asked) == false);
    asked = checker.Adding(40, 2, 42);
    asked.values.pop_back(); // no values of the operation's
    Assert::IsTrue(checker.Check(asked) == false);
    Assert::IsTrue(checker.running.empty(), L"an instance was left running");
  }

  TEST_METHOD(AnOutcomeAndItsDetailAreComparedToo)
  {
    Checker checker;
    CheckResult asked = checker.Adding(0, 0, 0);
    asked.operation = OutsideMock::TELL;
    asked.values = Bytes64(PCode::MakeResultWord(Outcome::Rejected, 300));
    asked.outcome = Outcome::Rejected;
    asked.detail = 300;
    asked.result.clear();
    Assert::IsTrue(checker.Check(asked) == true);
    asked.detail = 301;
    Assert::IsTrue(checker.Check(asked) == false);
    // One of NeuronCore's own is no component's to give, so it is none on both sides.
    asked.values = Bytes64(PCode::MakeResultWord(Outcome::Rejected, 17));
    asked.detail = 0;
    Assert::IsTrue(checker.Check(asked) == true);
    // A component that says what is no outcome has faulted, and gives no result.
    asked.values = Bytes64(PCode::MakeResultWord(static_cast<Outcome>(99), 0));
    Assert::IsTrue(checker.Check(asked) == false);
  }

  /// The run gets the recorded answers, each for the very call it was recorded for, and all of them.
  TEST_METHOD(ACallIsAnsweredFromTheRecordOrNotAtAll)
  {
    Checker checker;
    const CheckResult honest = checker.Asking(7, 70);
    Assert::IsTrue(checker.Check(honest) == true);

    CheckResult asked = honest;
    asked.answers.clear();
    Assert::IsTrue(checker.Check(asked) == false, L"a call that is not in the record was answered");
    asked = honest;
    asked.answers.push_back(honest.answers.front());
    Assert::IsTrue(checker.Check(asked) == false, L"an answer that nobody asked for was passed over");
    asked = honest;
    asked.answers.front().values = Bytes64(8);
    Assert::IsTrue(checker.Check(asked) == false);
    asked = honest;
    asked.answers.front().operation = 1;
    Assert::IsTrue(checker.Check(asked) == false);
    asked = honest;
    asked.answers.front().interfaceHash = checker.job;
    Assert::IsTrue(checker.Check(asked) == false);
    asked = honest;
    asked.answers.front().results = Bytes64(71);
    Assert::IsTrue(checker.Check(asked) == false);
    // A recorded refusal is what the component gets, and hands on.
    asked = honest;
    asked.answers.front().outcome = Outcome::Rejected;
    asked.answers.front().detail = 400;
    asked.answers.front().results.clear();
    asked.outcome = Outcome::Rejected;
    asked.detail = 400;
    asked.result.clear();
    Assert::IsTrue(checker.Check(asked) == true);
    Assert::IsTrue(checker.running.empty());
  }

  TEST_METHOD(WhatIsNoSuchComponentGivesNoResult)
  {
    Checker checker;
    CheckResult asked = checker.Adding(1, 2, 3);
    asked.interfaceHash = checker.model; // which it imports
    Assert::IsTrue(checker.Check(asked) == false);
    asked = checker.Adding(1, 2, 3);
    asked.operation = 3;
    Assert::IsTrue(checker.Check(asked) == false);
    Assert::AreEqual(std::size_t{0}, checker.launchCount, L"a process was started for nothing");
  }

  /// The runtime holds the content keys, so it takes no component apart (ADR-142). It goes by the shape it is told, and what
  /// is not of that shape runs nowhere.
  TEST_METHOD(WhatIsNotOfItsShapeIsNotRun)
  {
    Checker checker;
    CheckResult asked = checker.Adding(1, 2, 3);
    asked.component.back() ^= 1U;
    Assert::IsFalse(checker.Check(asked).has_value(), L"what is no component gave a result");
    asked = checker.Adding(1, 2, 3);
    asked.shape.memoryBytes *= 2;
    Assert::IsFalse(checker.Check(asked).has_value());
    asked = checker.Adding(1, 2, 3);
    asked.shape.interfaces.front().hash = checker.job;
    Assert::IsFalse(checker.Check(asked).has_value());
    asked = checker.Adding(1, 2, 3);
    asked.shape.interfaces.back().operations.push_back(PCode::OperationKind::Read); // so that there is a fourth
    asked.operation = 3;
    Assert::IsFalse(checker.Check(asked).has_value());
    Assert::AreEqual(std::size_t{4}, checker.launchCount, L"only an instance can tell");
    Assert::IsTrue(checker.running.empty(), L"an instance was left running");
    Assert::IsTrue(checker.Check(checker.Adding(1, 2, 3)) == true);
  }

  TEST_METHOD(ACheckThatCouldNotBeMadeSaysSo)
  {
    Checker checker;
    const CheckResult asked = checker.Adding(1, 2, 3);
    checker.hasRoom = false;
    Assert::IsFalse(checker.Check(asked).has_value());
    checker.hasRoom = true;
    // A number that is still another instance's is no reason to give up.
    checker.isNumberTaken = true;
    Assert::IsTrue(checker.Check(asked) == true);

    // The process goes, the time runs out, and it does so before the check began.
    std::uint64_t call = checker.Ask(asked);
    while (checker.running.empty())
    {
      Assert::IsTrue(checker.Step());
    }
    checker.LoseInstances();
    checker.Run();
    Assert::IsFalse(checker.VerdictOf(call).has_value());

    call = checker.Ask(asked);
    while (checker.running.empty())
    {
      Assert::IsTrue(checker.Step());
    }
    checker.PassTime(31 * SECOND);
    checker.Run();
    Assert::IsFalse(checker.VerdictOf(call).has_value());
    Assert::IsTrue(checker.running.empty());
    Assert::IsFalse(checker.Check(asked).has_value(), L"its deadline had passed");
  }

  TEST_METHOD(OnlySoManyAreCheckedAtOnce)
  {
    Checker checker;
    std::vector<std::uint64_t> calls;
    calls.reserve(6);
    for (std::uint64_t number = 0; number < 6; ++number)
    {
      calls.push_back(checker.Ask(checker.Adding(number, 1, number + 1)));
    }
    checker.Run();
    for (std::size_t index = 0; index < calls.size(); ++index)
    {
      Assert::IsTrue(checker.VerdictOf(calls[index]) == (index < 4 ? std::optional(true) : std::nullopt));
    }
    Assert::IsTrue(checker.Check(checker.Adding(1, 1, 2)) == true);
  }

  /// What the mock ran is what the runtime finds, whatever the values.
  TEST_METHOD(TheRuntimeFindsWhatTheMockRan)
  {
    Checker checker;
    for (std::uint64_t number = 1; number <= 20; ++number)
    {
      const std::uint64_t first = number * 0x9E37'79B9'7F4A'7C15ULL;
      std::vector<RecordedAnswer> answers;
      const auto ran = OutsideMock::RunConfined(checker.component, checker.job, OutsideMock::ASK, Bytes64(first),
                                                [&](const OutsideMock::ConfinedCall& _call) -> std::optional<OutsideMock::ConfinedAnswer>
                                                {
                                                  answers.push_back({.interfaceHash = _call.interfaceHash,
                                                                     .operation = _call.operation,
                                                                     .values = {_call.values.begin(), _call.values.end()},
                                                                     .outcome = Outcome::Done,
                                                                     .detail = 0,
                                                                     .results = Bytes64(first ^ number)});
                                                  return OutsideMock::ConfinedAnswer{.values = Bytes64(first ^ number)};
                                                });
      if (!ran)
      {
        Assert::Fail(L"the mock ran nothing");
        return;
      }
      CheckResult asked{.component = checker.component,
                        .shape = checker.shape,
                        .interfaceHash = checker.job,
                        .operation = OutsideMock::ASK,
                        .values = Bytes64(first),
                        .answers = answers,
                        .outcome = ran->outcome,
                        .detail = ran->detail,
                        .result = ran->values};
      Assert::IsTrue(checker.Check(asked) == true);
      asked.result.front() ^= 1U;
      Assert::IsTrue(checker.Check(asked) == false);
    }
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
