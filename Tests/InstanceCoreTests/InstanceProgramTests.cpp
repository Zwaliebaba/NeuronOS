// Tests/InstanceCoreTests/InstanceProgramTests.cpp
//
// The instance's program on the simulated port, with a stand-in for the runtime (ADR-058).
#include "pch.h"

#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Tests/InstanceCoreTests/FakeRuntime.h"
#include "Tests/InstanceCoreTests/Requests.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::InstanceCoreTests
{

namespace
{

using Encoding::RuntimeToInstanceAnswer;
using PCode::Outcome;

constexpr std::uint64_t SIMULATED_WAIT_NANOSECONDS = 60'000'000'000;

/// Runs a script against an instance on one simulated machine, until the stand-in ends.
void Simulate(Script& _script, std::uint64_t _seed = 1)
{
  SimulatedPlatform::SeededChoices choices(_seed);
  SimulatedPlatform::Simulation simulation(choices);
  simulation.AddProgram(InstanceCore::INSTANCE_PROGRAM_NAME,
                        [](Platform::Port& _port) { return std::make_unique<InstanceCore::InstanceProgram>(_port); });
  simulation.AddProgram("Runtime", [&_script](Platform::Port& _port) { return std::make_unique<FakeRuntime>(_port, _script, "home"); });
  const std::array<Platform::UdpAddress, 1> addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
  const auto machine = simulation.AddMachine(addresses);
  simulation.AddInstallation(machine, "home");
  const auto runtime = simulation.Launch(machine, "Runtime", "");
  Assert::IsTrue(simulation.RunUntil([&] { return simulation.ExitStatus(runtime).has_value(); }, SIMULATED_WAIT_NANOSECONDS),
                 L"the run did not end");
  Assert::IsFalse(_script.hasTimedOut, L"the instance did not answer in time");
  Assert::IsTrue(_script.instanceExit.has_value(), L"the instance did not end");
}

const RuntimeToInstanceAnswer& Answer(const Script& _script, std::size_t _index)
{
  Assert::IsTrue(_index < _script.answers.size(), L"an answer is missing");
  const auto* answer = std::get_if<RuntimeToInstanceAnswer>(&_script.answers[_index]);
  Assert::IsNotNull(answer, L"the call ended without an answer");
  return *answer;
}

/// How the operation of an answered EnterInstance ended.
template <typename T> const T& Ending(const Script& _script, std::size_t _index)
{
  const RuntimeToInstanceAnswer& answer = Answer(_script, _index);
  Assert::IsTrue(answer.outcome == Outcome::Done, L"the operation was not entered");
  const auto* entered = std::get_if<Encoding::InstanceEntered>(answer.results ? &*answer.results : nullptr);
  Assert::IsNotNull(entered, L"the answer has no results");
  const auto* end = std::get_if<T>(&entered->end);
  Assert::IsNotNull(end, L"the operation ended another way");
  return *end;
}

void ExpectExit(InstanceCore::InstanceExit _expected, const Script& _script)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), _script.instanceExit.value_or(UINT32_MAX));
}

} // namespace

TEST_CLASS(InstanceProgramTests)
{
public:
  TEST_METHOD(PrintsThroughTheRuntimesConsole)
  {
    Script script;
    script.steps = {Step(StartRequest()), Enter(RUN)};
    script.serve = [](const Encoding::CallOut&) { return std::optional(Done()); };
    Simulate(script);

    Assert::IsTrue(Answer(script, 0).outcome == Outcome::Done);
    Assert::AreEqual(std::size_t{1}, script.calls.size());
    const Encoding::CallOut& call = script.calls.front();
    Assert::IsTrue(call.handle == CONSOLE_HANDLE);
    Assert::AreEqual(std::uint32_t{0}, call.operation);
    Assert::IsTrue(call.entryNumber == 0 && call.callNumber == 0 && call.attempt == PCode::CallAttempt::First,
                   L"a fused call is not counted");
    Assert::IsTrue(call.values.size() >= 5);
    Assert::AreEqual(std::string("hello"), std::string(call.values.end() - 5, call.values.end()));
    Assert::IsTrue(Ending<Encoding::OperationReturned>(script, 1).outcome == Outcome::Done);
    ExpectExit(InstanceCore::InstanceExit::Closed, script);
  }

  TEST_METHOD(AFaultIsReportedWithItsPlace)
  {
    Script script;
    script.steps = {Step(StartRequest()), Enter(CRASH), Enter(RUN)};
    Simulate(script);

    const Encoding::InstanceFaulted& fault = Ending<Encoding::InstanceFaulted>(script, 1);
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::FaultKind::Stopped), fault.kind);
    Assert::AreEqual(std::uint32_t{0}, fault.memberIndex);
    Assert::AreEqual(std::uint32_t{2}, fault.functionNumber);
    Assert::AreEqual(std::uint32_t{0}, fault.instructionIndex);
    Assert::AreEqual(std::uint32_t{7}, fault.stopNumber);
    // A faulted instance takes no further call.
    Assert::IsTrue(Answer(script, 2).outcome == Outcome::Rejected);
  }

  TEST_METHOD(AnAppThatEndsSaysWithWhichNumber)
  {
    Script script;
    script.steps = {Step(StartRequest()), Enter(QUIT)};
    Simulate(script);
    Assert::IsTrue(Ending<Encoding::InstanceEnded>(script, 1).number == 3);
  }

  TEST_METHOD(ALongCallIsRunInSlicesToItsEnd)
  {
    Script script;
    script.steps = {Step(StartRequest()), Enter(COUNT_DOWN)};
    Simulate(script);
    Assert::IsTrue(Ending<Encoding::OperationReturned>(script, 1).outcome == Outcome::Done);
  }

  TEST_METHOD(ASecondCallWhileOneRunsIsBusy)
  {
    Script script;
    // The second is sent while the first runs, which takes several turns.
    script.steps = {Step(StartRequest()), Enter(COUNT_DOWN, false), Enter(RUN)};
    Simulate(script);

    Assert::AreEqual(std::size_t{3}, script.answers.size());
    const auto* ended = std::get_if<Ipc::CallEnd>(&script.answers[1]);
    Assert::IsNotNull(ended, L"the second call is answered first");
    Assert::IsTrue(*ended == Ipc::CallEnd::NotStarted);
    Assert::IsTrue(script.calls.empty());
  }

  TEST_METHOD(AnEndlessLoopStillReadsItsChannel)
  {
    Script script;
    script.steps = {Step(StartRequest()), Enter(SPIN, false), Enter(RUN)};
    SimulatedPlatform::SeededChoices choices(1);
    SimulatedPlatform::Simulation simulation(choices);
    simulation.AddProgram(InstanceCore::INSTANCE_PROGRAM_NAME,
                          [](Platform::Port& _port) { return std::make_unique<InstanceCore::InstanceProgram>(_port); });
    simulation.AddProgram("Runtime", [&script](Platform::Port& _port) { return std::make_unique<FakeRuntime>(_port, script, "home"); });
    const std::array<Platform::UdpAddress, 1> addresses{Platform::Ipv4Address({10, 0, 0, 1}, 0)};
    const auto machine = simulation.AddMachine(addresses);
    simulation.AddInstallation(machine, "home");
    static_cast<void>(simulation.Launch(machine, "Runtime", ""));
    Assert::IsTrue(simulation.RunUntil([&] { return script.answers.size() >= 2; }, SIMULATED_WAIT_NANOSECONDS),
                   L"the second call was not turned away");
    const auto* ended = std::get_if<Ipc::CallEnd>(&script.answers[1]);
    Assert::IsNotNull(ended);
    Assert::IsTrue(*ended == Ipc::CallEnd::NotStarted);
    Assert::AreEqual(std::size_t{1}, simulation.Running(machine, InstanceCore::INSTANCE_PROGRAM_NAME).size());
  }

  TEST_METHOD(ACallAcrossASplittableLinkThatIsNotAnsweredTimesOut)
  {
    Script script;
    script.steps = {Step(StartRequest()), Enter(BOOK)};
    Simulate(script);

    Assert::AreEqual(std::size_t{1}, script.calls.size());
    Assert::IsTrue(script.calls.front().handle == JOURNAL_HANDLE);
    Assert::IsTrue(script.calls.front().entryNumber == 1 && script.calls.front().callNumber == 0);
    // The app ends with the low half of what the call left it: the outcome.
    Assert::IsTrue(Ending<Encoding::InstanceEnded>(script, 1).number == static_cast<std::uint64_t>(Outcome::TimedOut));
  }

  TEST_METHOD(ALentHandleIsCalledByTheRuntimesNumber)
  {
    Script script;
    script.steps = {Step(StartRequest()), Step(Encoding::EnterInstance{.memberIndex = 0,
                                                                       .interfaceIndex = 2,
                                                                       .operation = LEND,
                                                                       .handles = {{.providedIndex = 2, .handle = TOKEN_HANDLE}},
                                                                       .values = {}})};
    script.serve = [](const Encoding::CallOut&) { return std::optional(Done()); };
    Simulate(script);

    Assert::AreEqual(std::size_t{1}, script.calls.size());
    Assert::IsTrue(script.calls.front().handle == TOKEN_HANDLE);
    Assert::IsTrue(Ending<Encoding::OperationReturned>(script, 1).outcome == Outcome::Done);
  }

  TEST_METHOD(WhatCannotStartIsRejectedAndTakesNoSecondStart)
  {
    Encoding::StartInstance tooLittleMemory = StartRequest();
    tooLittleMemory.memoryBytesMax = 1023;
    Script script;
    script.steps = {Enter(RUN), Step(tooLittleMemory), Step(StartRequest()), Enter(RUN)};
    Simulate(script);

    for (std::size_t index = 0; index < 4; ++index)
      Assert::IsTrue(Answer(script, index).outcome == Outcome::Rejected);
  }

  TEST_METHOD(AComponentThatDoesNotVerifyIsNotStarted)
  {
    Encoding::StartInstance broken = StartRequest();
    broken.members.front().component.front() ^= 1u;
    Script script;
    script.steps = {Step(broken)};
    Simulate(script);
    Assert::IsTrue(Answer(script, 0).outcome == Outcome::Rejected);
  }

  TEST_METHOD(AComponentThatIsNotOfItsShapeIsNotStarted)
  {
    // What the runtime went by is what the manifest says, and nobody else has looked (ADR-142).
    const auto expect = [](const auto& _lie, const wchar_t* _message)
    {
      Encoding::StartInstance start = StartRequest();
      _lie(start.members.front().shape);
      Script script;
      script.steps = {Step(start), Enter(RUN)};
      Simulate(script);
      Assert::IsTrue(Answer(script, 0).outcome == Outcome::Rejected, _message);
      Assert::AreEqual(static_cast<std::uint32_t>(Encoding::ServiceDetail::ShapeDiffers), Answer(script, 0).detail, _message);
      Assert::IsTrue(Answer(script, 1).outcome == Outcome::Rejected, L"nothing of it can be entered");
    };
    expect([](PCode::ComponentShape& _shape) { ++_shape.memoryBytes; }, L"its memory");
    expect([](PCode::ComponentShape& _shape) { ++_shape.frameSlotCount; }, L"its frame slots");
    expect([](PCode::ComponentShape& _shape) { _shape.interfaces.pop_back(); }, L"an interface that is not told");
    expect([](PCode::ComponentShape& _shape) { std::swap(_shape.interfaces[0], _shape.interfaces[1]); }, L"their order");
    expect([](PCode::ComponentShape& _shape) { _shape.interfaces[0].role = PCode::InterfaceRole::Exported; }, L"a role");
    expect([](PCode::ComponentShape& _shape) { _shape.interfaces[0].hash[31] ^= 1U; }, L"a name");
    expect([](PCode::ComponentShape& _shape) { _shape.interfaces[0].linkKind = PCode::LinkKind::Splittable; }, L"the kind of a link");
    expect([](PCode::ComponentShape& _shape) { _shape.interfaces[2].operations[0] = PCode::OperationKind::Read; },
           L"a write that is called a read");
  }

  TEST_METHOD(ARuntimeThatBreaksTheContractEndsTheProcess)
  {
    Script script;
    script.steps = {Script::Step{.record = {1, 2, 3}}};
    Simulate(script);
    ExpectExit(InstanceCore::InstanceExit::BrokenRuntime, script);
  }

  TEST_METHOD(EverySeedGivesTheSameEnding)
  {
    for (std::uint64_t seed = 1; seed <= 50; ++seed)
    {
      Script script;
      script.steps = {Step(StartRequest()), Enter(RUN)};
      script.serve = [](const Encoding::CallOut&) { return std::optional(Done()); };
      Simulate(script, seed);
      Assert::IsTrue(Ending<Encoding::OperationReturned>(script, 1).outcome == Outcome::Done);
    }
  }
};

} // namespace Neuron::InstanceCoreTests
