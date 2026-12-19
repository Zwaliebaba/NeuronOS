// Tests/RuntimeTests/ControlInstructionTests.cpp
//
// Known answers for jumps, calls, returns and the two ways an app stops itself (Design/Components.md, "The
// instructions", Jumps, calls and stopping): what each does when it goes well, and each case in which a call stops
// the instance — a frame that does not fit, and a pointer that names no function or one of another shape.
#include "pch.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Tests/RuntimeTests/RunHelpers.h"

#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

namespace
{

using PCode::FaultKind;

constexpr std::string_view START = ".version 1\n.memory 4096\n.frames 64\n";

std::string WithFrames(std::uint32_t _frameSlotCount, std::string_view _functions)
{
  return ".version 1\n.frames " + std::to_string(_frameSlotCount) + "\n" + std::string(_functions);
}

// Function 1 returns 222 when its jump is taken and 111 when it is not.
std::string JumpText(std::string_view _jump)
{
  return OneFunction("returns params 1 slots 2",
                     std::string(_jump) + " s0, taken\nconst32 s1, 111\nret s1\ntaken:\nconst32 s1, 222\nret s1");
}

constexpr std::string_view SUM = R"pasm(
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

// Six instructions, of which the call is at index 5. Each call that has not returned holds three slots.
constexpr std::string_view FACTORIAL = R"pasm(
.function Factorial returns params 1 slots 3
    jnz     s0, more
    const32 s1, 1
    ret     s1
more:
    mov     s1, s0
    addi64  s1, -1
    call    Factorial, s1, s2
    mul64   s2, s2, s0
    ret     s2
.end
)pasm";

// Function 1 calls, through the pointer it is handed, a function of two parameters that returns a value. Function 6
// does the same for one that returns nothing.
constexpr std::string_view POINTERS = R"pasm(
.function ThroughPointer returns params 3 slots 4
    callp   s0, 2, s3
    ret     s3
.end
.function Add returns params 2 slots 3
    add64   s2, s0, s1
    ret     s2
.end
.function Negate returns params 1 slots 1
    const32 s0, 0
    ret     s0
.end
.function Store params 2 slots 2
    st64    s0, s1, 0
    retv
.end
.function Nothing returns params 0 slots 1
    const32 s0, 99
    ret     s0
.end
.function ThroughPointerForNothing returns params 3 slots 4
    callpv  s0, 2
    const32 s3, 77
    ret     s3
.end
.function ThroughPointerWithNothing returns params 1 slots 2
    callp   s0, 0, s1
    ret     s1
.end
)pasm";

constexpr std::uint32_t THROUGH_POINTER = 1;
constexpr std::uint32_t ADD = 2;
constexpr std::uint32_t NEGATE = 3;
constexpr std::uint32_t STORE = 4;
constexpr std::uint32_t NOTHING = 5;
constexpr std::uint32_t THROUGH_POINTER_FOR_NOTHING = 6;
constexpr std::uint32_t THROUGH_POINTER_WITH_NOTHING = 7;
constexpr std::uint32_t FUNCTION_COUNT = 7;

} // namespace

TEST_CLASS(ControlInstructionTests)
{
public:
  TEST_METHOD(JzJumpsWhenAll64BitsAreZero)
  {
    Assert::AreEqual(std::uint64_t{222}, Program(JumpText("jz")).Returns(1, {0}));
    Assert::AreEqual(std::uint64_t{111}, Program(JumpText("jz")).Returns(1, {1}));
    Assert::AreEqual(std::uint64_t{111}, Program(JumpText("jz")).Returns(1, {0x100000000u}));
    Assert::AreEqual(std::uint64_t{111}, Program(JumpText("jz")).Returns(1, {0x8000000000000000u}));
  }

  TEST_METHOD(JnzJumpsWhenAnyBitIsOne)
  {
    Assert::AreEqual(std::uint64_t{111}, Program(JumpText("jnz")).Returns(1, {0}));
    Assert::AreEqual(std::uint64_t{222}, Program(JumpText("jnz")).Returns(1, {1}));
    Assert::AreEqual(std::uint64_t{222}, Program(JumpText("jnz")).Returns(1, {0x100000000u}));
    Assert::AreEqual(std::uint64_t{222}, Program(JumpText("jnz")).Returns(1, {0x8000000000000000u}));
  }

  TEST_METHOD(JmpGoesForwardsAndBackwards)
  {
    Program program(OneFunction("returns params 0 slots 1", "jmp forwards\nback:\nconst32 s0, 5\nret s0\nforwards:\njmp back"));
    Assert::AreEqual(std::uint64_t{5}, program.Returns(1, {}));
  }

  TEST_METHOD(ALoopRunsAsOftenAsItsCountSays)
  {
    const std::string text = std::string(START) + std::string(SUM);
    Assert::AreEqual(std::uint64_t{0}, Program(text).Returns(1, {0}));
    Assert::AreEqual(std::uint64_t{1}, Program(text).Returns(1, {1}));
    Assert::AreEqual(std::uint64_t{55}, Program(text).Returns(1, {10}));
    Assert::AreEqual(std::uint64_t{500500}, Program(text).Returns(1, {1000}));
  }

  TEST_METHOD(CallCopiesItsParametersInOrderAndBringsTheResultBack)
  {
    Program program(std::string(START) +
                    ".function Main returns params 3 slots 5\n  const64 s4, -1\n  call Subtract, s1, s4\n  ret s4\n.end\n"
                    ".function Subtract returns params 2 slots 3\n  sub64 s2, s0, s1\n  ret s2\n.end\n");
    Assert::AreEqual(std::uint64_t{7}, program.Returns(1, {1000, 10, 3}));
    // All 64 bits come back.
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFFFFFFFFFu}, program.Returns(1, {1000, 0, 1}));
  }

  TEST_METHOD(ACallWithoutParametersOrResultWritesNoSlot)
  {
    Program program(std::string(START) + ".function Main returns params 1 slots 1\n  call Quiet, s0, s0\n  ret s0\n.end\n"
                                         ".function Quiet params 0 slots 2\n  const64 s0, -1\n  const64 s1, -1\n  retv\n.end\n");
    Assert::AreEqual(std::uint64_t{0x1234}, program.Returns(1, {0x1234}));
  }

  TEST_METHOD(AFrameStartsAsZeroAtEveryCall)
  {
    // The function returns what its second slot began as and leaves ones in every slot. Called twice, and then from
    // outside again, it must find zero each time.
    Program program(std::string(START) + ".function Main returns params 0 slots 2\n  call Dirty, s0, s0\n  call Dirty, s0, s1\n"
                                         "  or64 s0, s0, s1\n  ret s0\n.end\n"
                                         ".function Dirty returns params 0 slots 3\n  mov s0, s1\n  or64 s0, s0, s2\n  const64 s1, -1\n"
                                         "  const64 s2, -1\n  ret s0\n.end\n");
    Assert::AreEqual(std::uint64_t{0}, program.Returns(1, {}));
    Assert::AreEqual(std::uint64_t{0}, program.Returns(1, {}));
    Assert::AreEqual(std::uint64_t{0}, program.Returns(2, {}));
  }

  TEST_METHOD(ACalledFunctionCannotTouchItsCallersSlots)
  {
    Program program(std::string(START) +
                    ".function Main returns params 1 slots 3\n  mov s1, s0\n  call Scribble, s0, s2\n  xor64 s0, s0, s1\n"
                    "  or64 s0, s0, s2\n  ret s0\n.end\n"
                    ".function Scribble returns params 1 slots 4\n  const64 s0, -1\n  const64 s1, -1\n  const64 s2, -1\n"
                    "  const32 s3, 0\n  ret s3\n.end\n");
    Assert::AreEqual(std::uint64_t{0}, program.Returns(1, {0x5555}));
  }

  TEST_METHOD(CallsNestAsDeepAsTheFrameSlotsAllow)
  {
    const std::string text = WithFrames(33, FACTORIAL);
    Assert::AreEqual(std::uint64_t{1}, Program(text).Returns(1, {0}));
    Assert::AreEqual(std::uint64_t{120}, Program(text).Returns(1, {5}));
    // Eleven calls of three slots each: exactly the 33 there are.
    Assert::AreEqual(std::uint64_t{3628800}, Program(text).Returns(1, {10}));
  }

  TEST_METHOD(ACallWhoseFrameDoesNotFitStopsTheInstance)
  {
    // One call more than the slots allow. It is the call that is reported, in the function that made it.
    Program program(WithFrames(33, FACTORIAL));
    ExpectFaultAt(program.Call(1, {11}), FaultKind::FrameSlotsExceeded, 1, 5);

    // Two slots short of a third frame.
    Program short2(WithFrames(7, FACTORIAL));
    ExpectFaultAt(short2.Call(1, {2}), FaultKind::FrameSlotsExceeded, 1, 5);
    Program fits(WithFrames(9, FACTORIAL));
    Assert::AreEqual(std::uint64_t{2}, fits.Returns(1, {2}));
  }

  TEST_METHOD(AFunctionThatCallsItselfForeverStops)
  {
    Program program(WithFrames(1000, ".function Forever params 0 slots 1\n  call Forever, s0, s0\n  retv\n.end\n"));
    ExpectFaultAt(program.Call(1, {}), FaultKind::FrameSlotsExceeded, 1, 0);
  }

  TEST_METHOD(CallPCallsTheFunctionItsSlotNames)
  {
    Program program(std::string(START) + std::string(POINTERS));
    Assert::AreEqual(std::uint64_t{11}, program.Returns(THROUGH_POINTER, {ADD, 5, 6}));
    Assert::AreEqual(std::uint64_t{99}, program.Returns(THROUGH_POINTER_WITH_NOTHING, {NOTHING}));
  }

  TEST_METHOD(CallPVCallsAFunctionThatReturnsNothing)
  {
    Program program(std::string(START) + std::string(POINTERS));
    Assert::AreEqual(std::uint64_t{77}, program.Returns(THROUGH_POINTER_FOR_NOTHING, {STORE, 0xABu, 65536 + 16}));
    Assert::AreEqual(std::uint32_t{0xAB}, program.ByteAt(65536 + 16));
  }

  TEST_METHOD(ACallThroughAPointerThatNamesNoFunctionStopsTheInstance)
  {
    for (const std::uint64_t pointer : {std::uint64_t{0}, std::uint64_t{FUNCTION_COUNT} + 1, std::uint64_t{0x100000002u},
                                        std::uint64_t{0xFFFFFFFFFFFFFFFFu}, std::uint64_t{0x8000000000000000u}})
    {
      Program program(std::string(START) + std::string(POINTERS));
      ExpectFaultAt(program.Call(THROUGH_POINTER, {pointer, 5, 6}), FaultKind::BadFunctionPointer, THROUGH_POINTER, 0);
      Program forNothing(std::string(START) + std::string(POINTERS));
      ExpectFaultAt(forNothing.Call(THROUGH_POINTER_FOR_NOTHING, {pointer, 5, 6}), FaultKind::BadFunctionPointer,
                    THROUGH_POINTER_FOR_NOTHING, 0);
    }
  }

  TEST_METHOD(ACallThroughAPointerToAFunctionOfAnotherShapeStopsTheInstance)
  {
    const std::string text = std::string(START) + std::string(POINTERS);
    // `callp` with two parameters: one that takes one, one that takes three, one that returns nothing.
    ExpectFaultAt(Program(text).Call(THROUGH_POINTER, {NEGATE, 5, 6}), FaultKind::BadFunctionPointer, THROUGH_POINTER, 0);
    ExpectFaultAt(Program(text).Call(THROUGH_POINTER, {THROUGH_POINTER, 5, 6}), FaultKind::BadFunctionPointer, THROUGH_POINTER, 0);
    ExpectFaultAt(Program(text).Call(THROUGH_POINTER, {STORE, 5, 65536}), FaultKind::BadFunctionPointer, THROUGH_POINTER, 0);
    ExpectFaultAt(Program(text).Call(THROUGH_POINTER, {NOTHING, 5, 6}), FaultKind::BadFunctionPointer, THROUGH_POINTER, 0);
    // `callpv` with two parameters: one that returns a value, and one that takes none.
    ExpectFaultAt(Program(text).Call(THROUGH_POINTER_FOR_NOTHING, {ADD, 5, 6}), FaultKind::BadFunctionPointer, THROUGH_POINTER_FOR_NOTHING,
                  0);
    ExpectFaultAt(Program(text).Call(THROUGH_POINTER_FOR_NOTHING, {NOTHING, 5, 6}), FaultKind::BadFunctionPointer,
                  THROUGH_POINTER_FOR_NOTHING, 0);
    // `callp` with none: one that takes two.
    ExpectFaultAt(Program(text).Call(THROUGH_POINTER_WITH_NOTHING, {ADD}), FaultKind::BadFunctionPointer, THROUGH_POINTER_WITH_NOTHING, 0);
  }

  TEST_METHOD(ACallThroughAPointerWhoseFrameDoesNotFitStopsTheInstance)
  {
    // The pointer is good, so it is the frame that is reported: four slots are in use and three more do not fit in 6.
    Program program(WithFrames(6, POINTERS));
    ExpectFaultAt(program.Call(THROUGH_POINTER, {ADD, 5, 6}), FaultKind::FrameSlotsExceeded, THROUGH_POINTER, 0);
    // A pointer that is bad is reported as that, whatever room there is.
    Program bad(WithFrames(4, POINTERS));
    ExpectFaultAt(bad.Call(THROUGH_POINTER, {0, 5, 6}), FaultKind::BadFunctionPointer, THROUGH_POINTER, 0);
  }

  TEST_METHOD(StopIsAFaultThatCarriesTheAppsOwnNumber)
  {
    Program program(OneFunction("params 0 slots 1", "const32 s0, 1\nstop 1234"));
    const Runtime::RunResult result = program.Call(1, {});
    ExpectFaultAt(result, FaultKind::Stopped, 1, 1);
    Assert::AreEqual(std::uint32_t{1234}, result.fault.stopNumber);

    Program largest(OneFunction("params 0 slots 1", "stop 0xFFFFFFFF"));
    Assert::AreEqual(std::uint32_t{0xFFFFFFFFu}, largest.Call(1, {}).fault.stopNumber);
  }

  TEST_METHOD(EveryOtherFaultCarriesNoNumber)
  {
    Program program(BinaryText("divu32"));
    Assert::AreEqual(std::uint32_t{0}, program.Call(1, {1, 0}).fault.stopNumber);
  }

  TEST_METHOD(EndEndsTheInstanceInGoodOrder)
  {
    Program program(OneFunction("params 0 slots 1", "const32 s0, 42\nend s0"));
    const Runtime::RunResult result = program.Call(1, {});
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Ended), static_cast<std::uint32_t>(result.status));
    Assert::AreEqual(std::uint64_t{42}, result.value);
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::FaultKind::None), static_cast<std::uint32_t>(result.fault.kind));
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::InstanceState::Ended), static_cast<std::uint32_t>(program.Instance().State()));
  }

  TEST_METHOD(EndInACalledFunctionEndsTheInstanceAndDoesNotReturn)
  {
    Program program(std::string(START) + ".function Main returns params 0 slots 1\n  call Leave, s0, s0\n  const32 s0, 5\n  ret s0\n.end\n"
                                         ".function Leave params 0 slots 1\n  const32 s0, 0xFFFFFFFF\n  end s0\n.end\n");
    const Runtime::RunResult result = program.Call(1, {});
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Ended), static_cast<std::uint32_t>(result.status));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFu}, result.value);
  }

  TEST_METHOD(EndReportsTheLowHalfOfItsSlot)
  {
    // Like every instruction that reads 32 bits of a slot, `end` ignores the upper half (ADR-014).
    Program allOnes(OneFunction("params 0 slots 1", "const64 s0, -1\nend s0"));
    Assert::AreEqual(std::uint64_t{0xFFFFFFFFu}, allOnes.Call(1, {}).value);
    Program fromParameter(OneFunction("params 1 slots 1", "end s0"));
    const Runtime::RunResult result = fromParameter.Call(1, {0x123456789ABCDEF0u});
    Assert::AreEqual(static_cast<std::uint32_t>(Runtime::RunStatus::Ended), static_cast<std::uint32_t>(result.status));
    Assert::AreEqual(std::uint64_t{0x9ABCDEF0u}, result.value);
  }

  TEST_METHOD(AFaultInACalledFunctionIsReportedThere)
  {
    Program program(std::string(START) +
                    ".function Main returns params 2 slots 3\n  call Divide, s0, s2\n  ret s2\n.end\n"
                    ".function Divide returns params 2 slots 3\n  const32 s2, 0\n  const32 s2, 1\n  divs64 s2, s0, s1\n"
                    "  ret s2\n.end\n");
    Assert::AreEqual(std::uint64_t{5}, program.Returns(1, {10, 2}));
    ExpectFaultAt(program.Call(1, {10, 0}), FaultKind::DivisionByZero, 2, 2);
  }

  TEST_METHOD(ACallOnANumberThatNamesNoHandleIsRefused)
  {
    // The component has one import, so its one handle is number 1. Any other number names none: the call is
    // rejected with that as its detail, and the instance carries on.
    constexpr std::string_view TEXT = R"pasm(
.version 1
.frames 8
.interface Log fused import
  .operation Write write
    .param value u64
.end
.function Main returns params 2 slots 4
    mov     s2, s1
    mov     s1, s0
    const64 s0, -1
    calli   s0, Log.Write
    ret     s0
.end
.function Again returns params 2 slots 4
    mov     s2, s1
    mov     s1, s0
    const64 s0, -1
    retryi  s0, Log.Write
    ret     s0
.end
)pasm";
    const std::uint64_t rejected = PCode::MakeResultWord(PCode::Outcome::Rejected, static_cast<std::uint32_t>(PCode::Detail::NoSuchHandle));
    Assert::AreEqual(std::uint64_t{0x000000010000000Au}, rejected);
    for (const std::uint64_t handle : {std::uint64_t{0}, std::uint64_t{2}, std::uint64_t{0x100000001u}, std::uint64_t{0xFFFFFFFFFFFFFFFFu}})
    {
      Program program(TEXT);
      Assert::AreEqual(rejected, program.Returns(1, {handle, 5}));
      Assert::AreEqual(rejected, program.Returns(2, {handle, 5}));
    }
  }
};

} // namespace Neuron::RuntimeTests
