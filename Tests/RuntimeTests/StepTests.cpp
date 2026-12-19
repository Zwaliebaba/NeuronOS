// Tests/RuntimeTests/StepTests.cpp
//
// The step counter and the pause (Design/Components.md, "Counting steps"). The counter is an exact count of the
// instructions an instance has run, with the length of every block an instruction worked on added, so each number
// here is counted by hand from the program's text. And an instance can't tell that it was paused: the same program
// run a step at a time ends with the same result, the same memory and the same count.
#include "pch.h"
#include "PCode/Fault.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using Runtime::RunStatus;

// With a count of n: `const32`, `jz`, three instructions n times, and `ret`.
constexpr std::string_view SUM = R"pasm(
.version 1
.frames 8
.function Sum returns params 1 slots 2
    const32 s1, 0
    jz      s0, done
again:
    add64   s1, s1, s0
    addi64  s0, -1
    jnz     s0, again
done:
    ret     s1
.end
)pasm";

// A program that does a little of everything a pause could land in: a loop, a call through a pointer, a block of
// memory moved, loads and stores.
constexpr std::string_view WORKLOAD = R"pasm(
.version 1
.memory 4096
.frames 64
.data
buffer: .bytes "0123456789abcdef"

.function Main returns params 1 slots 6
    const32 s1, 0
again:
    jz      s0, done
    const32 s2, Mix
    mov     s3, s0
    mov     s4, s1
    callp   s2, 2, s1
    addi64  s0, -1
    jmp     again
done:
    ret     s1
.end

.function Mix returns params 2 slots 6
    const32 s2, buffer
    mov     s3, s2
    addi64  s3, 1
    const32 s4, 15
    copy    s3, s2, s4
    ld8u    s5, s2, 15
    add64   s5, s5, s0
    st8     s5, s2, 0
    mul64   s1, s1, s5
    add64   s1, s1, s0
    ret     s1
.end
)pasm";

void ExpectStatus(RunStatus _expected, const Runtime::RunResult& _result)
{
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(_result.status));
}

void Enter(Program& _program, std::uint32_t _functionNumber, std::initializer_list<std::uint64_t> _arguments)
{
  const std::span<const std::uint64_t> arguments(_arguments.begin(), _arguments.size());
  Assert::AreEqual(static_cast<std::uint32_t>(Runtime::EnterStatus::Entered),
                   static_cast<std::uint32_t>(_program.Instance().Enter(0, _functionNumber, arguments)));
}

// The steps one call of function 1 counts.
std::uint64_t StepsOf(std::string_view _text, std::initializer_list<std::uint64_t> _arguments)
{
  Program program(_text);
  (void)program.Call(1, _arguments);
  return program.Instance().StepCount();
}

std::string Block(std::string_view _signature, std::string_view _lines)
{
  return OneFunction(_signature, _lines);
}

} // namespace

TEST_CLASS(StepTests)
{
public:
  TEST_METHOD(AnInstanceStartsWithNoSteps)
  {
    Program program(SUM);
    Assert::AreEqual(std::uint64_t{0}, program.Instance().StepCount());
  }

  TEST_METHOD(EveryInstructionIsOneStep)
  {
    Assert::AreEqual(std::uint64_t{4},
                     StepsOf(OneFunction("returns params 0 slots 1", "const32 s0, 1\nconst32 s0, 2\nconst32 s0, 3\nret s0"), {}));
    Assert::AreEqual(std::uint64_t{1}, StepsOf(OneFunction("params 0 slots 1", "retv"), {}));
  }

  TEST_METHOD(ALoopCountsEveryTimeRound)
  {
    Assert::AreEqual(std::uint64_t{3}, StepsOf(SUM, {0}));
    Assert::AreEqual(std::uint64_t{6}, StepsOf(SUM, {1}));
    Assert::AreEqual(std::uint64_t{33}, StepsOf(SUM, {10}));
    Assert::AreEqual(std::uint64_t{3003}, StepsOf(SUM, {1000}));
  }

  TEST_METHOD(ACallAndItsReturnAreAStepEach)
  {
    // `call`, the two instructions of the function called, and `ret`.
    Assert::AreEqual(std::uint64_t{4},
                     StepsOf(".version 1\n.frames 8\n.function Main returns params 2 slots 3\n  call Add, s0, s2\n  ret s2\n.end\n"
                             ".function Add returns params 2 slots 3\n  add64 s2, s0, s1\n  ret s2\n.end\n",
                             {1, 2}));
  }

  TEST_METHOD(ABlockInstructionAddsItsLength)
  {
    constexpr std::uint64_t BASE = 65536;
    // The instruction, its length, and `retv`.
    Assert::AreEqual(std::uint64_t{102}, StepsOf(Block("params 3 slots 3", "copy s0, s1, s2\nretv"), {BASE, BASE + 200, 100}));
    Assert::AreEqual(std::uint64_t{9}, StepsOf(Block("params 3 slots 3", "fill s0, s1, s2\nretv"), {BASE, 0xFF, 7}));
    Assert::AreEqual(std::uint64_t{4098}, StepsOf(Block("params 3 slots 3", "fill s0, s1, s2\nretv"), {BASE, 0, 4096}));
    // `compare` adds its whole length, wherever the first difference lies: it is the same count on every machine.
    Assert::AreEqual(std::uint64_t{10}, StepsOf(Block("returns params 3 slots 5", "compare s4, s0, s2\nret s4"), {BASE, BASE + 8, 8}));
    Assert::AreEqual(std::uint64_t{10}, StepsOf(".version 1\n.memory 4096\n.frames 8\n.data\n.u8 1\n"
                                                ".function F returns params 3 slots 5\ncompare s4, s0, s2\nret s4\n.end\n",
                                                {BASE, BASE + 8, 8}));
  }

  TEST_METHOD(ABlockOfNoBytesAddsNothing)
  {
    Assert::AreEqual(std::uint64_t{2}, StepsOf(Block("params 3 slots 3", "copy s0, s1, s2\nretv"), {0, 0, 0}));
    Assert::AreEqual(std::uint64_t{2}, StepsOf(Block("params 3 slots 3", "fill s0, s1, s2\nretv"), {0, 0, 0}));
    Assert::AreEqual(std::uint64_t{2}, StepsOf(Block("returns params 3 slots 5", "compare s4, s0, s2\nret s4"), {0, 0, 0}));
  }

  TEST_METHOD(AnInstructionThatStopsTheInstanceIsCountedAndAddsNoLength)
  {
    Assert::AreEqual(std::uint64_t{2}, StepsOf(BinaryText("divu32"), {1, 0}));
    Assert::AreEqual(std::uint64_t{1}, StepsOf(Block("params 3 slots 3", "copy s0, s1, s2\nretv"), {0, 65536, 100}));
    Assert::AreEqual(std::uint64_t{2}, StepsOf(OneFunction("params 0 slots 1", "const32 s0, 1\nstop 9"), {}));
    Assert::AreEqual(std::uint64_t{2}, StepsOf(OneFunction("params 0 slots 1", "const32 s0, 1\nend 9"), {}));
  }

  TEST_METHOD(StepsAddUpOverCalls)
  {
    Program program(SUM);
    Assert::AreEqual(std::uint64_t{55}, program.Returns(1, {10}));
    Assert::AreEqual(std::uint64_t{33}, program.Instance().StepCount());
    Assert::AreEqual(std::uint64_t{1}, program.Returns(1, {1}));
    Assert::AreEqual(std::uint64_t{39}, program.Instance().StepCount());
  }

  TEST_METHOD(ABudgetOfZeroRunsNothing)
  {
    Program program(SUM);
    Enter(program, 1, {10});
    ExpectStatus(RunStatus::Paused, program.Instance().Run(0));
    Assert::AreEqual(std::uint64_t{0}, program.Instance().StepCount());
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::InstanceState::InCall), static_cast<std::uint32_t>(program.Instance().State()));
  }

  TEST_METHOD(ARunPausesAtTheFirstChargeAtOrPastItsBudget)
  {
    // Steps are charged at the `jz`, which is step 2, and at each `jnz`: steps 5, 8, 11 and so on.
    Program program(SUM);
    Enter(program, 1, {1000});
    ExpectStatus(RunStatus::Paused, program.Instance().Run(1));
    Assert::AreEqual(std::uint64_t{2}, program.Instance().StepCount());
    ExpectStatus(RunStatus::Paused, program.Instance().Run(1));
    Assert::AreEqual(std::uint64_t{5}, program.Instance().StepCount());
    ExpectStatus(RunStatus::Paused, program.Instance().Run(3));
    Assert::AreEqual(std::uint64_t{8}, program.Instance().StepCount());
    ExpectStatus(RunStatus::Paused, program.Instance().Run(4));
    Assert::AreEqual(std::uint64_t{14}, program.Instance().StepCount());
    ExpectStatus(RunStatus::Paused, program.Instance().Run(100));
    Assert::AreEqual(std::uint64_t{116}, program.Instance().StepCount());

    const Runtime::RunResult result = program.Instance().Run(NO_BUDGET);
    ExpectStatus(RunStatus::Returned, result);
    Assert::AreEqual(std::uint64_t{500500}, result.value);
    Assert::AreEqual(std::uint64_t{3003}, program.Instance().StepCount());
  }

  TEST_METHOD(ACodeWithoutAJumpIsNotPausedBeforeItReturns)
  {
    Program program(OneFunction("returns params 0 slots 1", "const32 s0, 1\nconst32 s0, 2\nconst32 s0, 3\nret s0"));
    Enter(program, 1, {});
    const Runtime::RunResult result = program.Instance().Run(1);
    ExpectStatus(RunStatus::Returned, result);
    Assert::AreEqual(std::uint64_t{3}, result.value);
  }

  TEST_METHOD(ABlockInstructionIsAPlaceToPause)
  {
    Program program(OneFunction("params 3 slots 3", "fill s0, s1, s2\nconst32 s0, 0\nretv"));
    Enter(program, 1, {65536, 0xAA, 64});
    ExpectStatus(RunStatus::Paused, program.Instance().Run(10));
    Assert::AreEqual(std::uint64_t{65}, program.Instance().StepCount());
    Assert::AreEqual(std::uint32_t{0xAA}, program.ByteAt(65536 + 63));
    ExpectStatus(RunStatus::Returned, program.Instance().Run(NO_BUDGET));
    Assert::AreEqual(std::uint64_t{67}, program.Instance().StepCount());
  }

  TEST_METHOD(EveryInstructionThatChargesIsAPlaceToPause)
  {
    // After each of these a run with a budget of one step is paused, with exactly the steps counted so far.
    const auto expectPausedAfter =
      [](std::string_view _text, std::initializer_list<std::uint64_t> _arguments, std::initializer_list<std::uint64_t> _stepsAtEachPause)
    {
      Program program(_text);
      Enter(program, 1, _arguments);
      for (const std::uint64_t steps : _stepsAtEachPause)
      {
        ExpectStatus(RunStatus::Paused, program.Instance().Run(1));
        Assert::AreEqual(steps, program.Instance().StepCount(), Wide(_text).c_str());
      }
      ExpectStatus(RunStatus::Returned, program.Instance().Run(1));
    };
    constexpr std::uint64_t BASE = 65536;

    expectPausedAfter(OneFunction("params 0 slots 1", "jmp on\non:\nconst32 s0, 1\nretv"), {}, {1});
    expectPausedAfter(OneFunction("params 1 slots 1", "jz s0, on\non:\nconst32 s0, 1\nretv"), {1}, {1});
    expectPausedAfter(OneFunction("params 1 slots 1", "jnz s0, on\non:\nconst32 s0, 1\nretv"), {0}, {1});
    // The call, and then the return from the function called.
    expectPausedAfter(".version 1\n.frames 8\n.function Main params 0 slots 1\n  call Other, s0, s0\n  const32 s0, 1\n  retv\n.end\n"
                      ".function Other params 0 slots 1\n  const32 s0, 1\n  retv\n.end\n",
                      {}, {1, 3});
    expectPausedAfter(".version 1\n.frames 8\n.function Main params 0 slots 2\n  const32 s0, Other\n  callp s0, 0, s1\n  retv\n.end\n"
                      ".function Other returns params 0 slots 1\n  const32 s0, 1\n  ret s0\n.end\n",
                      {}, {2, 4});
    expectPausedAfter(".version 1\n.frames 8\n.function Main params 0 slots 1\n  const32 s0, Other\n  callpv s0, 0\n  retv\n.end\n"
                      ".function Other params 0 slots 1\n  const32 s0, 1\n  retv\n.end\n",
                      {}, {2, 4});
    expectPausedAfter(".version 1\n.frames 8\n.interface Log fused import\n  .operation Write write\n    .param value u64\n.end\n"
                      ".function Main params 0 slots 3\n  calli s0, Log.Write\n  const32 s0, 1\n  retv\n.end\n",
                      {}, {1});
    expectPausedAfter(".version 1\n.frames 8\n.interface Log fused import\n  .operation Write write\n    .param value u64\n.end\n"
                      ".function Main params 0 slots 3\n  retryi s0, Log.Write\n  const32 s0, 1\n  retv\n.end\n",
                      {}, {1});
    expectPausedAfter(OneFunction("params 3 slots 3", "copy s0, s1, s2\nconst32 s0, 1\nretv"), {BASE, BASE + 64, 8}, {9});
    expectPausedAfter(OneFunction("params 3 slots 3", "fill s0, s1, s2\nconst32 s0, 1\nretv"), {BASE, 0, 8}, {9});
    expectPausedAfter(OneFunction("params 3 slots 5", "compare s4, s0, s2\nconst32 s0, 1\nretv"), {BASE, BASE + 64, 8}, {9});
    // A block of no bytes is a place to pause all the same.
    expectPausedAfter(OneFunction("params 3 slots 3", "copy s0, s1, s2\nconst32 s0, 1\nretv"), {0, 0, 0}, {1});
  }

  TEST_METHOD(APausedInstanceCannotBeEnteredAgain)
  {
    Program program(SUM);
    Enter(program, 1, {10});
    ExpectStatus(RunStatus::Paused, program.Instance().Run(1));
    const std::uint64_t one = 1;
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::EnterStatus::NotIdle),
                     static_cast<std::uint32_t>(program.Instance().Enter(0, 1, std::span<const std::uint64_t>(&one, 1))));
    // And is none the worse for the attempt.
    const Runtime::RunResult result = program.Instance().Run(NO_BUDGET);
    ExpectStatus(RunStatus::Returned, result);
    Assert::AreEqual(std::uint64_t{55}, result.value);
  }

  TEST_METHOD(AnInstanceCannotTellThatItWasPaused)
  {
    Program whole(WORKLOAD);
    const Runtime::RunResult expected = whole.Call(1, {40});
    ExpectStatus(RunStatus::Returned, expected);

    for (const std::uint64_t budget : {std::uint64_t{1}, std::uint64_t{2}, std::uint64_t{7}, std::uint64_t{16}, std::uint64_t{1000}})
    {
      Program paused(WORKLOAD);
      Enter(paused, 1, {40});
      Runtime::RunResult result = paused.Instance().Run(budget);
      std::uint64_t pauseCount = 0;
      while (result.status == RunStatus::Paused)
      {
        ++pauseCount;
        result = paused.Instance().Run(budget);
      }
      ExpectStatus(RunStatus::Returned, result);
      Assert::AreEqual(expected.value, result.value);
      Assert::AreEqual(whole.Instance().StepCount(), paused.Instance().StepCount());
      Assert::IsTrue(whole.Memory() == paused.Memory(), L"the memory must be the same, paused or not");
      Assert::IsTrue(budget >= 1000 || pauseCount > 10, L"a small budget must pause the run many times");
    }
  }

  TEST_METHOD(AFaultIsTheSameAfterAnyNumberOfPauses)
  {
    // Factorial of 11 in room for ten calls: the fault comes at the same place, after the same steps.
    constexpr std::string_view TEXT = ".version 1\n.frames 30\n.function Factorial returns params 1 slots 3\n"
                                      "  jnz s0, more\n  const32 s1, 1\n  ret s1\nmore:\n  mov s1, s0\n  addi64 s1, -1\n"
                                      "  call Factorial, s1, s2\n  mul64 s2, s2, s0\n  ret s2\n.end\n";
    Program whole(TEXT);
    const Runtime::RunResult expected = whole.Call(1, {11});
    ExpectFaultAt(expected, PCode::FaultKind::FrameSlotsExceeded, 1, 5);

    Program paused(TEXT);
    Enter(paused, 1, {11});
    Runtime::RunResult result = paused.Instance().Run(1);
    while (result.status == RunStatus::Paused)
    {
      result = paused.Instance().Run(1);
    }
    ExpectFaultAt(result, PCode::FaultKind::FrameSlotsExceeded, 1, 5);
    Assert::AreEqual(whole.Instance().StepCount(), paused.Instance().StepCount());
  }
};

} // namespace Neuron::RuntimeTests
