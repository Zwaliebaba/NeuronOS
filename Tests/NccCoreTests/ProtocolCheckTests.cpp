// Tests/NccCoreTests/ProtocolCheckTests.cpp
//
// The compiler's check of a call against its handle's protocol (ADR-026): what it reports, which is a call that no state
// its import's handle can be in where it stands allows, and what it leaves to the runtime. The programs are only
// compiled, since what the runtime does with a call is the verifier's and the interpreter's tests.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// Five interfaces. A Vault is shut, opened, read and closed for good: a close, done or not, leaves it closed. A Door is
/// the same, but a close that is not done leaves it open. A Lamp has one state. An Oddity has a state no call reaches. A
/// Safe is a Vault across a splittable link, so its writes can be
/// retried, with a state no call reaches.
constexpr std::string_view HEAD = R"C(#include "Nc/Nc.h"
typedef enum VaultState : uint32_t { VaultStateShut, VaultStateOpen } VaultState;
struct NC_INTERFACE(NC_FUSED) NC_STATES(VaultState) Vault;
typedef struct Vault Vault;
NcResult VaultOpen(Vault* _vault) NC_WRITE NC_PROTOCOL(VaultStateShut, VaultStateOpen, VaultStateShut);
NcResult VaultRead(Vault* _vault) NC_READ NC_PROTOCOL(VaultStateOpen, VaultStateOpen, VaultStateOpen);
NcResult VaultClose(Vault* _vault) NC_WRITE NC_PROTOCOL(VaultStateOpen, NC_STATE_CLOSED, NC_STATE_CLOSED);
typedef enum DoorState : uint32_t { DoorStateShut, DoorStateOpen } DoorState;
struct NC_INTERFACE(NC_FUSED) NC_STATES(DoorState) Door;
typedef struct Door Door;
NcResult DoorOpen(Door* _door) NC_WRITE NC_PROTOCOL(DoorStateShut, DoorStateOpen, DoorStateShut);
NcResult DoorRead(Door* _door) NC_READ NC_PROTOCOL(DoorStateOpen, DoorStateOpen, DoorStateOpen);
NcResult DoorClose(Door* _door) NC_WRITE NC_PROTOCOL(DoorStateOpen, NC_STATE_CLOSED, DoorStateOpen);
struct NC_INTERFACE(NC_FUSED) Lamp;
typedef struct Lamp Lamp;
NcResult LampFlash(Lamp* _lamp) NC_WRITE;
typedef enum OddityState : uint32_t { OddityStateA, OddityStateB, OddityStateHidden } OddityState;
struct NC_INTERFACE(NC_FUSED) NC_STATES(OddityState) Oddity;
typedef struct Oddity Oddity;
NcResult OddityGo(Oddity* _oddity) NC_WRITE NC_PROTOCOL(OddityStateA, OddityStateB, OddityStateA) NC_PROTOCOL(OddityStateB, OddityStateA, OddityStateA);
NcResult OddityHidden(Oddity* _oddity) NC_WRITE NC_PROTOCOL(OddityStateHidden, OddityStateHidden, OddityStateHidden);
typedef enum SafeState : uint32_t { SafeStateShut, SafeStateOpen, SafeStateBroken } SafeState;
struct NC_INTERFACE(NC_SPLITTABLE) NC_STATES(SafeState) Safe;
typedef struct Safe Safe;
NcResult SafeOpen(Safe* _safe, uint64_t _waitNanoseconds) NC_WRITE NC_PROTOCOL(SafeStateShut, SafeStateOpen, SafeStateShut);
NcResult SafeRead(Safe* _safe, uint64_t _waitNanoseconds) NC_READ NC_PROTOCOL(SafeStateOpen, SafeStateOpen, SafeStateOpen);
NcResult SafeClose(Safe* _safe, uint64_t _waitNanoseconds) NC_WRITE NC_PROTOCOL(SafeStateOpen, NC_STATE_CLOSED, NC_STATE_CLOSED);
NcResult SafeSeal(Safe* _safe, uint64_t _waitNanoseconds) NC_WRITE NC_PROTOCOL(SafeStateShut, NC_STATE_CLOSED, NC_STATE_CLOSED) NC_PROTOCOL(SafeStateOpen, NC_STATE_CLOSED, NC_STATE_CLOSED);
NcResult SafeBreak(Safe* _safe, uint64_t _waitNanoseconds) NC_WRITE NC_PROTOCOL(SafeStateBroken, SafeStateBroken, SafeStateBroken);
#define S (NC_IMPORT(Safe))
#define V (NC_IMPORT(Vault))
#define D (NC_IMPORT(Door))
#define L (NC_IMPORT(Lamp))
#define O (NC_IMPORT(Oddity))
)C";

constexpr std::string_view MARK = "/*X*/";

/// The text of the program: the interfaces, then `_body`.
std::string Program(std::string_view _body)
{
  return std::string(HEAD) + std::string(_body);
}

/// The line the mark `/*X*/` is on, counted from 1, or 0 when there is none.
std::uint32_t MarkedLine(const std::string& _text)
{
  const std::size_t at = _text.find(MARK);
  if (at == std::string::npos)
  {
    return 0;
  }
  std::uint32_t line = 1;
  for (std::size_t index = 0; index < at; ++index)
  {
    line += _text[index] == '\n' ? 1u : 0u;
  }
  return line;
}

std::wstring Wide(const std::string& _text)
{
  return std::wstring(_text.begin(), _text.end());
}

/// The program is refused as a call out of order, at the line with the mark.
void AssertRefused(std::string_view _body)
{
  const std::string text = Program(_body);
  const auto compiled = CompileWithLibrary({{"Program.c", text}});
  Assert::IsFalse(compiled.has_value(), Wide("this must be refused: " + std::string(_body)).c_str());
  Assert::AreEqual(static_cast<std::uint32_t>(NccCore::CompileFault::CallOutOfOrder),
                   static_cast<std::uint32_t>(compiled.error().First().fault),
                   Wide(std::string(NccCore::Describe(compiled.error().First().fault)) + " for: " + std::string(_body)).c_str());
  Assert::AreEqual(MarkedLine(text), compiled.error().First().place.line, Wide("the line, for: " + std::string(_body)).c_str());
}

/// The program compiles.
void AssertAccepted(std::string_view _body)
{
  const auto compiled = CompileWithLibrary({{"Program.c", Program(_body)}});
  const std::string why = compiled.has_value() ? std::string()
                                               : std::string(NccCore::Describe(compiled.error().First().fault)) + " at line " +
                                                   std::to_string(compiled.error().First().place.line) + " for: " + std::string(_body);
  Assert::IsTrue(compiled.has_value(), Wide(why).c_str());
}

} // namespace

TEST_CLASS(ProtocolCheckTests)
{
public:
  TEST_METHOD(ADescriptionIsInWords)
  {
    Assert::AreEqual(std::string("a call that its handle's protocol never allows where it stands"),
                     std::string(NccCore::Describe(NccCore::CompileFault::CallOutOfOrder)));
  }

  TEST_METHOD(AReadRightAfterACloseIsRefused)
  {
    AssertRefused(R"C(int main(void)
{
  (void)VaultOpen(V);
  (void)VaultClose(V);
  (void)VaultRead(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ACloseTwiceInARowIsRefused)
  {
    AssertRefused(R"C(int main(void)
{
  (void)VaultClose(V);
  (void)VaultClose(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ACallNoReachableStateAllowsIsRefusedAtTheFirstCall)
  {
    AssertRefused(R"C(int main(void)
{
  (void)OddityHidden(O); /*X*/
  (void)OddityHidden(O);
  return 0;
}
)C");
  }

  TEST_METHOD(ACallAfterACloseOnEveryBranchIsRefused)
  {
    AssertRefused(R"C(int main(int _argumentCount, char** _arguments)
{
  if (_argumentCount > 1)
  {
    (void)VaultClose(V);
  }
  else
  {
    (void)VaultClose(V);
  }
  (void)VaultRead(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ACallInALoopAfterACloseBeforeItIsRefused)
  {
    AssertRefused(R"C(int main(int _argumentCount, char** _arguments)
{
  (void)VaultClose(V);
  while (_argumentCount > 1)
  {
    (void)VaultRead(V); /*X*/
    --_argumentCount;
  }
  return 0;
}
)C");
  }

  TEST_METHOD(ACallInTheConditionOfAnIfAfterACloseIsRefused)
  {
    AssertRefused(R"C(int main(void)
{
  (void)VaultClose(V);
  if (VaultRead(V).outcome == NcOutcomeDone) /*X*/
  {
    return 1;
  }
  return 0;
}
)C");
  }

  TEST_METHOD(ACallTheOtherSideOfAConditionalIsRefused)
  {
    AssertRefused(R"C(int main(int _argumentCount, char** _arguments)
{
  (void)VaultClose(V);
  return _argumentCount > 1 ? 1 : (int)VaultRead(V).outcome; /*X*/
}
)C");
  }

  TEST_METHOD(AnOperationAtEntryThatSomeReachableStateAllowsIsAccepted)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)VaultRead(V);
  (void)VaultClose(V);
  return 0;
}
)C");
  }

  TEST_METHOD(AReadAfterAnOpenIsAccepted)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)VaultOpen(V);
  (void)VaultRead(V);
  (void)VaultClose(V);
  return 0;
}
)C");
  }

  TEST_METHOD(AReadAfterACloseOnOneBranchOnlyIsAccepted)
  {
    AssertAccepted(R"C(int main(int _argumentCount, char** _arguments)
{
  if (_argumentCount > 1)
  {
    (void)VaultClose(V);
  }
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(ALoopThatReopensThroughAHelperIsAccepted)
  {
    AssertAccepted(R"C(static void Reopen(void)
{
  (void)VaultOpen(V);
}
int main(int _argumentCount, char** _arguments)
{
  (void)VaultClose(V);
  while (_argumentCount > 1)
  {
    Reopen();
    (void)VaultRead(V);
    (void)VaultClose(V);
    --_argumentCount;
  }
  return 0;
}
)C");
  }

  TEST_METHOD(ACallInAForLoopAfterACloseInItsInitializationIsRefused)
  {
    AssertRefused(R"C(int main(int _argumentCount, char** _arguments)
{
  for (int count = (int)VaultClose(V).outcome; count < _argumentCount; ++count)
  {
    (void)VaultRead(V); /*X*/
  }
  return 0;
}
)C");
  }

  TEST_METHOD(ACallAfterADoWhileThatClosesIsRefused)
  {
    AssertRefused(R"C(int main(int _argumentCount, char** _arguments)
{
  do
  {
    (void)VaultClose(V);
  } while (--_argumentCount > 1);
  (void)VaultRead(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ALoopThatReadsAndClosesFromEntryIsAccepted)
  {
    AssertAccepted(R"C(int main(int _argumentCount, char** _arguments)
{
  while (_argumentCount > 1)
  {
    (void)VaultRead(V);
    (void)VaultClose(V);
    --_argumentCount;
  }
  return 0;
}
)C");
  }

  TEST_METHOD(ACallAfterAHelperThatOpensIsAccepted)
  {
    AssertAccepted(R"C(static void Reopen(void)
{
  (void)VaultOpen(V);
}
int main(void)
{
  (void)VaultClose(V);
  Reopen();
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(ACallAfterAHelperThatCallsOneThatOpensIsAccepted)
  {
    AssertAccepted(R"C(static void Reopen(void)
{
  (void)VaultOpen(V);
}
static void Again(int _count)
{
  if (_count > 0)
  {
    Again(_count - 1);
  }
  else
  {
    Reopen();
  }
}
int main(void)
{
  (void)VaultClose(V);
  Again(3);
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(AHelperThatCallsAnotherInterfaceLeavesThisOneAlone)
  {
    AssertRefused(R"C(static void Flash(void)
{
  (void)LampFlash(L);
}
int main(void)
{
  (void)VaultClose(V);
  Flash();
  (void)VaultRead(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ACallAfterACallThroughAPointerIsAccepted)
  {
    AssertAccepted(R"C(static void Reopen(void)
{
  (void)VaultOpen(V);
}
int main(void)
{
  void (*function)(void) = Reopen;
  (void)VaultClose(V);
  function();
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(ACallOfAnOperationWithAHandleInAVariableIsNotFollowed)
  {
    AssertAccepted(R"C(int main(void)
{
  Vault* vault = V;
  (void)VaultClose(V);
  (void)VaultClose(vault);
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(ACallAfterAReturnIsNotReached)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)VaultClose(V);
  return 0;
  (void)VaultRead(V);
}
)C");
  }

  TEST_METHOD(AGotoBackToBeforeAnOpenIsAccepted)
  {
    AssertAccepted(R"C(int main(int _argumentCount, char** _arguments)
{
  (void)VaultClose(V);
again:
  (void)VaultOpen(V);
  (void)VaultRead(V);
  if (_argumentCount-- > 1)
  {
    (void)VaultClose(V);
    goto again;
  }
  return 0;
}
)C");
  }

  TEST_METHOD(AGotoForwardPastAnOpenIsRefused)
  {
    AssertRefused(R"C(int main(void)
{
  (void)VaultClose(V);
  goto skip;
  (void)VaultOpen(V);
skip:
  (void)VaultRead(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ASwitchWithACaseThatReopensIsAccepted)
  {
    AssertAccepted(R"C(int main(int _argumentCount, char** _arguments)
{
  (void)VaultClose(V);
  switch (_argumentCount)
  {
  case 1:
    break;
  case 2:
    (void)VaultOpen(V);
    break;
  }
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(ASwitchWhoseEveryCaseClosesIsRefused)
  {
    AssertRefused(R"C(int main(int _argumentCount, char** _arguments)
{
  switch (_argumentCount)
  {
  case 1:
    (void)VaultClose(V);
    break;
  default:
    (void)VaultClose(V);
    break;
  }
  (void)VaultRead(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ASwitchCaseThatFallsThroughIsFollowed)
  {
    AssertRefused(R"C(int main(int _argumentCount, char** _arguments)
{
  (void)VaultClose(V);
  switch (_argumentCount)
  {
  case 1:
    (void)VaultClose(V); /*X*/
  case 2:
    break;
  default:
    (void)VaultOpen(V);
  }
  return 0;
}
)C");
  }

  TEST_METHOD(AnAndWhoseRightSideReopensIsAccepted)
  {
    AssertAccepted(R"C(int main(int _argumentCount, char** _arguments)
{
  (void)VaultClose(V);
  if (_argumentCount > 1 && VaultOpen(V).outcome == NcOutcomeDone)
  {
    return 1;
  }
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(AnOrWhoseRightSideClosesStillLeavesTheLeftSidePath)
  {
    AssertAccepted(R"C(int main(int _argumentCount, char** _arguments)
{
  if (_argumentCount > 1 || VaultClose(V).outcome == NcOutcomeDone)
  {
    return 1;
  }
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(ACloseThatWhenNotDoneLeavesTheHandleOpenIsFollowedByARead)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)DoorOpen(D);
  (void)DoorClose(D);
  (void)DoorRead(D);
  return 0;
}
)C");
  }

  TEST_METHOD(ACloseThatWhenNotDoneLeavesTheHandleOpenIsFollowedByAClose)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)DoorClose(D);
  (void)DoorClose(D);
  return 0;
}
)C");
  }

  TEST_METHOD(AnInterfaceWithOneStateAllowsEveryCall)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)LampFlash(L);
  (void)LampFlash(L);
  return 0;
}
)C");
  }

  TEST_METHOD(AStateTheProtocolReachesByEitherEffectIsReachable)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)OddityGo(O);
  (void)OddityGo(O);
  (void)OddityGo(O);
  return 0;
}
)C");
  }

  TEST_METHOD(ACallOfAnotherInterfacesOperationWithTheHandleOfThisOneIsNotFollowed)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)VaultClose(V);
  (void)VaultClose((Vault*)D);
  (void)VaultRead(V);
  return 0;
}
)C");
  }

  TEST_METHOD(TheFunctionWithTheLowerNumberIsTheOneReported)
  {
    // Each function is refused on its own; main calls the later one first, and the earlier is the one named.
    AssertRefused(R"C(static void First(void)
{
  (void)VaultClose(V);
  (void)VaultClose(V); /*X*/
}
static void Second(void)
{
  (void)VaultClose(V);
  (void)VaultClose(V);
}
int main(void)
{
  Second();
  First();
  return 0;
}
)C");
  }

  TEST_METHOD(InOneFunctionTheFirstCallInEvaluationOrderIsTheOneReported)
  {
    AssertRefused(R"C(int main(void)
{
  (void)VaultClose(V);
  return (int)VaultRead(V).outcome /*X*/
       + (int)VaultRead(V).outcome;
}
)C");
  }

  TEST_METHOD(ACallInAFunctionDefinedAfterMainIsReported)
  {
    AssertRefused(R"C(static int Late(void);
int main(void)
{
  return Late();
}
static int Late(void)
{
  (void)VaultClose(V);
  (void)VaultClose(V); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ACloseOnASplittableLinkIsFollowedAsAnyOther)
  {
    AssertRefused(R"C(int main(void)
{
  (void)SafeClose(S, 1);
  (void)SafeRead(S, 1); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ARetryRightAfterItsWriteIsAccepted)
  {
    // The write is allowed in none of the states it leads to, and the retry still repeats it.
    AssertAccepted(R"C(int main(void)
{
  NcResult result = SafeClose(S, 1);
  while (result.outcome == NcOutcomeTimedOut)
  {
    result = NC_RETRY(SafeClose(S, 1));
  }
  return 0;
}
)C");
  }

  TEST_METHOD(AReadAfterARetriedCloseIsRefused)
  {
    AssertRefused(R"C(int main(void)
{
  (void)SafeClose(S, 1);
  (void)NC_RETRY(SafeClose(S, 1));
  (void)SafeRead(S, 1); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ARetryAfterACallRefusedAsUnresolvedMayStillResolveTheWrite)
  {
    // The open times out, the seal is refused because the open is not resolved, and the retry finds the safe open. A
    // check that took the seal at its word would call the retry, or the read, out of order.
    AssertAccepted(R"C(int main(void)
{
  (void)SafeOpen(S, 1);
  (void)SafeSeal(S, 1);
  (void)NC_RETRY(SafeOpen(S, 1));
  (void)SafeRead(S, 1);
  return 0;
}
)C");
  }

  TEST_METHOD(ARetryInAHelperLeavesTheHandleInAnyState)
  {
    AssertAccepted(R"C(static void Resolve(void)
{
  (void)NC_RETRY(SafeOpen(S, 1));
}
int main(void)
{
  (void)SafeClose(S, 1);
  Resolve();
  (void)SafeRead(S, 1);
  return 0;
}
)C");
  }

  TEST_METHOD(ALookUpLeavesTheHandleWhereItsWriteLeads)
  {
    AssertAccepted(R"C(int main(void)
{
  (void)SafeOpen(S, 1);
  (void)NC_LOOK_UP(SafeOpen(S, 1));
  (void)SafeRead(S, 1);
  return 0;
}
)C");
    AssertRefused(R"C(int main(void)
{
  (void)NC_LOOK_UP(SafeBreak(S, 1)); /*X*/
  return 0;
}
)C");
  }

  TEST_METHOD(ARetryOfAWriteNoReachableStateAllowsIsRefused)
  {
    AssertRefused(R"C(int main(void)
{
  (void)NC_RETRY(SafeBreak(S, 1)); /*X*/
  return 0;
}
)C");
  }
};

} // namespace Neuron::NccCoreTests
