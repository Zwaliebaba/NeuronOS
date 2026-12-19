// Tests/RuntimeTests/InstanceTests.cpp
//
// Starting an instance and entering a function from outside (Runtime/Instance.h): what is refused and why, and what
// state an instance is in after each thing that can happen to it.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "PCode/Fault.h"
#include "Runtime/Component.h"
#include "Runtime/Instance.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using Runtime::EnterStatus;
using Runtime::InstanceState;
using Runtime::RunStatus;
using Runtime::StartFault;

// A count kept in the memory: function 1 adds to it and returns it, function 2 takes two parameters, and function 3
// has a frame of 40 slots.
constexpr std::string_view COUNTER = R"pasm(
.version 1
.memory 256
.frames 32
.rodata
        .bytes "count:"
.data
        .align 8
count:  .u64 100

.function Bump returns params 1 slots 3
    const32 s1, count
    ld64    s2, s1, 0
    add64   s2, s2, s0
    st64    s2, s1, 0
    ret     s2
.end
.function Two returns params 2 slots 2
    ret     s1
.end
.function Wide params 0 slots 40
    retv
.end
.function Fail params 0 slots 1
    stop    3
.end
.function Leave params 0 slots 1
    const32 s0, 4
    end     s0
.end
)pasm";

constexpr std::uint32_t BUMP = 1;
constexpr std::uint32_t TWO = 2;
constexpr std::uint32_t WIDE = 3;
constexpr std::uint32_t FAIL = 4;
constexpr std::uint32_t LEAVE = 5;

StartFault StartFaultOf(const Runtime::Component& _component, std::size_t _memoryBytes, std::uint64_t _frameSlotCountMax)
{
  std::vector<std::uint8_t> memory(_memoryBytes);
  const auto started = StartAlone(_component, memory, _frameSlotCountMax);
  return started.has_value() ? StartFault::None : started.error();
}

void ExpectEnter(EnterStatus _expected, Program& _program, std::uint32_t _functionNumber, std::initializer_list<std::uint64_t> _arguments)
{
  const std::span<const std::uint64_t> arguments(_arguments.begin(), _arguments.size());
  Assert::AreEqual(static_cast<std::uint32_t>(_expected),
                   static_cast<std::uint32_t>(_program.Instance().Enter(0, _functionNumber, arguments)));
}

void ExpectState(InstanceState _expected, Program& _program)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_program.Instance().State()));
}

} // namespace

TEST_CLASS(InstanceTests)
{
public:
  TEST_METHOD(AnInstanceStartsOnMemoryOfExactlyTheDeclaredSize)
  {
    const std::unique_ptr<Runtime::Component> component = VerifiedComponent(COUNTER);
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::None), static_cast<std::uint32_t>(StartFaultOf(*component, 256, 32)));
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::MemoryWrongSize),
                     static_cast<std::uint32_t>(StartFaultOf(*component, 255, 32)));
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::MemoryWrongSize),
                     static_cast<std::uint32_t>(StartFaultOf(*component, 257, 32)));
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::MemoryWrongSize), static_cast<std::uint32_t>(StartFaultOf(*component, 0, 32)));
  }

  TEST_METHOD(AComponentThatDeclaresMoreFrameSlotsThanTheMachineAllowsIsNotStarted)
  {
    const std::unique_ptr<Runtime::Component> component = VerifiedComponent(COUNTER);
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::None), static_cast<std::uint32_t>(StartFaultOf(*component, 256, 32)));
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::FrameSlotsOverLimit),
                     static_cast<std::uint32_t>(StartFaultOf(*component, 256, 31)));
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::FrameSlotsOverLimit),
                     static_cast<std::uint32_t>(StartFaultOf(*component, 256, 0)));
  }

  TEST_METHOD(AComponentThatDeclaresAnAbsurdNumberOfFrameSlotsIsRefusedBeforeAnythingIsSetAside)
  {
    // The header can say any number. It is held against the machine's ceiling, and nothing is sized by it first.
    const std::unique_ptr<Runtime::Component> component =
      VerifiedComponent(".version 1\n.frames 0xFFFFFFFFFFFFFFFF\n.function F params 0 slots 1\n  retv\n.end\n");
    Assert::AreEqual(static_cast<std::uint32_t>(StartFault::FrameSlotsOverLimit),
                     static_cast<std::uint32_t>(StartFaultOf(*component, 0, TEST_FRAME_SLOT_COUNT_MAX)));
  }

  TEST_METHOD(StartingWritesTheMemoryImageAndNothingElse)
  {
    Program program(COUNTER);
    const std::vector<std::uint8_t>& memory = program.Memory();
    const std::vector<std::uint8_t> image{'c', 'o', 'u', 'n', 't', ':', 0, 0, 100, 0, 0, 0, 0, 0, 0, 0};
    Assert::IsTrue(std::vector<std::uint8_t>(memory.begin(), memory.begin() + 16) == image);
    for (std::size_t index = 16; index < memory.size(); ++index)
    {
      Assert::AreEqual(std::uint32_t{0}, std::uint32_t{memory[index]});
    }
    ExpectState(InstanceState::Idle, program);
  }

  TEST_METHOD(TheMemoryLastsFromOneCallToTheNext)
  {
    Program program(COUNTER);
    Assert::AreEqual(std::uint64_t{101}, program.Returns(BUMP, {1}));
    Assert::AreEqual(std::uint64_t{111}, program.Returns(BUMP, {10}));
    Assert::AreEqual(std::uint64_t{111}, program.Returns(BUMP, {0}));
    ExpectState(InstanceState::Idle, program);
  }

  TEST_METHOD(TwoInstancesOfOneComponentShareNothing)
  {
    const std::unique_ptr<Runtime::Component> component = VerifiedComponent(COUNTER);
    std::vector<std::uint8_t> firstMemory(256);
    std::vector<std::uint8_t> secondMemory(256);
    auto first = StartAlone(*component, firstMemory, 32);
    auto second = StartAlone(*component, secondMemory, 32);
    Assert::IsTrue(first.has_value() && second.has_value());

    const std::uint64_t five = 5;
    Assert::AreEqual(static_cast<std::uint32_t>(EnterStatus::Entered),
                     static_cast<std::uint32_t>(first->Enter(0, BUMP, std::span<const std::uint64_t>(&five, 1))));
    Assert::AreEqual(std::uint64_t{105}, first->Run(NO_BUDGET).value);
    Assert::AreEqual(static_cast<std::uint32_t>(EnterStatus::Entered),
                     static_cast<std::uint32_t>(second->Enter(0, BUMP, std::span<const std::uint64_t>(&five, 1))));
    Assert::AreEqual(std::uint64_t{105}, second->Run(NO_BUDGET).value);
    // Five instructions in a frame of three slots, each for itself.
    Assert::AreEqual(std::uint64_t{8}, first->StepCount());
    Assert::AreEqual(std::uint64_t{8}, second->StepCount());
  }

  TEST_METHOD(EnteringNamesAFunctionOfTheTable)
  {
    Program program(COUNTER);
    ExpectEnter(EnterStatus::NoSuchFunction, program, 0, {});
    ExpectEnter(EnterStatus::NoSuchFunction, program, 6, {});
    ExpectEnter(EnterStatus::NoSuchFunction, program, 0xFFFFFFFFu, {});
    ExpectState(InstanceState::Idle, program);
    // And a component of the instance, of which this one has one.
    const auto enterIn = [&program](std::uint32_t _componentIndex)
    { return static_cast<std::uint32_t>(program.Instance().Enter(_componentIndex, LEAVE, {})); };
    Assert::AreEqual(static_cast<std::uint32_t>(EnterStatus::NoSuchComponent), enterIn(1));
    Assert::AreEqual(static_cast<std::uint32_t>(EnterStatus::NoSuchComponent), enterIn(0xFFFFFFFFu));
    ExpectState(InstanceState::Idle, program);
    ExpectEnter(EnterStatus::Entered, program, LEAVE, {});
  }

  TEST_METHOD(EnteringTakesAsManyArgumentsAsTheFunctionHasParameters)
  {
    Program program(COUNTER);
    ExpectEnter(EnterStatus::WrongArgumentCount, program, TWO, {});
    ExpectEnter(EnterStatus::WrongArgumentCount, program, TWO, {1});
    ExpectEnter(EnterStatus::WrongArgumentCount, program, TWO, {1, 2, 3});
    ExpectEnter(EnterStatus::WrongArgumentCount, program, FAIL, {1});
    ExpectState(InstanceState::Idle, program);
    Assert::AreEqual(std::uint64_t{2}, program.Returns(TWO, {1, 2}));
  }

  TEST_METHOD(NothingRunsUntilAFunctionIsEntered)
  {
    Program program(COUNTER);
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::NotInCall),
                     static_cast<std::uint32_t>(program.Instance().Run(NO_BUDGET).status));
    Assert::AreEqual(std::uint64_t{0}, program.Instance().StepCount());
    // And again once a call has returned.
    Assert::AreEqual(std::uint64_t{101}, program.Returns(BUMP, {1}));
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::NotInCall),
                     static_cast<std::uint32_t>(program.Instance().Run(NO_BUDGET).status));
  }

  TEST_METHOD(EnteringAFunctionWhoseFrameDoesNotFitStopsTheInstance)
  {
    Program program(COUNTER);
    ExpectEnter(EnterStatus::Faulted, program, WIDE, {});
    ExpectState(InstanceState::Faulted, program);
    ExpectFaultAt(program.Instance().Run(NO_BUDGET), PCode::FaultKind::FrameSlotsExceeded, WIDE, 0);
    Assert::AreEqual(std::uint64_t{0}, program.Instance().StepCount());
  }

  TEST_METHOD(AnInstanceThatFaultedStaysStopped)
  {
    Program program(COUNTER);
    ExpectFaultAt(program.Call(FAIL, {}), PCode::FaultKind::Stopped, FAIL, 0);
    ExpectState(InstanceState::Faulted, program);
    ExpectEnter(EnterStatus::NotIdle, program, BUMP, {1});
    const Runtime::RunResult again = program.Instance().Run(NO_BUDGET);
    ExpectFaultAt(again, PCode::FaultKind::Stopped, FAIL, 0);
    Assert::AreEqual(std::uint32_t{3}, again.fault.stopNumber);
    Assert::AreEqual(std::uint64_t{2}, program.Instance().StepCount());
  }

  TEST_METHOD(AnInstanceThatEndedStaysEnded)
  {
    Program program(COUNTER);
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Ended), static_cast<std::uint32_t>(program.Call(LEAVE, {}).status));
    ExpectState(InstanceState::Ended, program);
    ExpectEnter(EnterStatus::NotIdle, program, BUMP, {1});
    const Runtime::RunResult again = program.Instance().Run(NO_BUDGET);
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Ended), static_cast<std::uint32_t>(again.status));
    Assert::AreEqual(std::uint64_t{4}, again.value);
    Assert::AreEqual(std::uint64_t{3}, program.Instance().StepCount()); // the call, `const32` and `end`
  }

  TEST_METHOD(AFunctionThatReturnsNothingGivesZero)
  {
    Program program(".version 1\n.frames 4\n.function F params 1 slots 1\n  retv\n.end\n");
    Assert::AreEqual(std::uint64_t{0}, program.Returns(1, {0xFFFFFFFFFFFFFFFFu}));
  }
};

} // namespace Neuron::RuntimeTests
