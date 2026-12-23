// Tests/RuntimeTests/HandleValueTests.cpp
//
// Handles passed as values (Design/Components.md, "What a call carries"; ADR-046; AGENTS.md R19, R27): a handle that
// is lent ends with the call, one that is given changes hands when the call is done and not before, and a component
// can pass only what it holds. The programs try what no compiler would write, since the runtime's check is the only
// one there is.
#include "pch.h"
#include "PCode/ComponentFile.h"
#include "PCode/Fault.h"
#include "PCode/Outcome.h"
#include "Runtime/Instance.h"
#include "Tests/RuntimeTests/CallHelpers.h"
#include "Tests/RuntimeTests/RunHelpers.h"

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
using Runtime::RunStatus;

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint64_t BASE = PCode::MEMORY_BASE_ADDRESS;

// What is passed: `Token`, which the test provides. Use is allowed until Burn has closed it.
constexpr std::string_view TOKEN = R"pasm(
  .operation Use write
  .operation Burn write
    .protocol 0 closed 0
.end
)pasm";

constexpr std::uint32_t TOKEN_BURN = 1;

// Who it is passed to: `Keeper`, a component across a fused link.
[[nodiscard]] std::string KeeperInterface(bool _isExported)
{
  // By its place in the list, since the component that imports it twice has two of the name.
  const std::string token = _isExported ? "1" : "0";
  const auto operation = [_isExported](std::string_view _name, const std::string& _values)
  { return "  .operation " + std::string(_name) + " write\n" + _values + (_isExported ? "    .export " + std::string(_name) + "\n" : ""); };
  return std::string(".interface Keeper fused ") + (_isExported ? "export" : "import") + "\n" +
         operation("Borrow", "    .param value handle lend " + token + "\n    .param value u64\n") +
         operation("Take", "    .param value handle give " + token + "\n    .param value u64\n") +
         operation("GiveBack", "    .param value u64\n    .result array 8 { handle give " + token + "*1 @0 }\n") +
         operation("UseKept", "    .param value u64\n") +
         operation("Pair", "    .param block 16 { handle lend " + token + "*1 @0, handle give " + token + "*1 @8 }\n") + ".end\n";
}

// The number a component was given is what it finds in its slot, and the keeper writes every one it meets at its first
// address: a test reads it there, and the keeper uses it again when it is told to.
[[nodiscard]] std::string KeeperText()
{
  return ".version 1\n.memory 1024\n.frames 32\n.callarea 128\n.data\nkept: .u64 0\n" + KeeperInterface(true) +
         ".interface Token fused named" + std::string(TOKEN) + R"pasm(
; s1 the token, s2 which operation of it: 0 none, 1 Use, 2 Burn. Returns what that returned.
.function Borrow returns params 3 slots 7
    const32 s3, kept
    st64    s1, s3, 0
    call    Do, s1, s4
    ret     s4
.end

; s1 the token, s2 what to return
.function Take returns params 3 slots 5
    const32 s3, kept
    st64    s1, s3, 0
    ret     s2
.end

; s1 how many handles it says it returns, each the one it kept; s2 the room, s3 how much, s4 where the count goes
.function GiveBack returns params 5 slots 8
    const32 s5, kept
    ld64    s6, s5, 0
    st32    s1, s4, 0
next:
    st64    s6, s2, 0
    addi64  s2, 8
    addi64  s1, -1
    jnz     s1, next
    const32 s7, 1
    ret     s7
.end

; s1 which operation of the token it kept
.function UseKept returns params 2 slots 6
    const32 s2, kept
    ld64    s3, s2, 0
    mov     s4, s1
    call    Do, s3, s5
    ret     s5
.end

; s1 where the two are
.function Pair returns params 2 slots 4
    ld64    s2, s1, 0
    const32 s3, kept
    st64    s2, s3, 0
    ld64    s2, s1, 8
    st64    s2, s3, 8
    const32 s2, 1
    ret     s2
.end

; s0 a token, s1 which operation
.function Do returns params 2 slots 5
    const32 s2, 1
    jz      s1, done
    mov     s3, s0
    addi64  s1, -1
    jnz     s1, burn
    calli   s2, Token.Use
    ret     s2
burn:
    calli   s2, Token.Burn
done:
    ret     s2
.end
)pasm";
}

// The component that holds the tokens at the start: handles 1 and 2, and handle 3 is the keeper.
[[nodiscard]] std::string HolderText()
{
  return ".version 1\n.memory 1024\n.frames 32\n.interface Token fused import" + std::string(TOKEN) + ".interface Token fused import" +
         std::string(TOKEN) + KeeperInterface(false) + Stub("CallUse", "0", 0) + Stub("CallBurn", "1", 0) +
         Stub("CallBorrow", "Keeper.Borrow", 2) + Stub("CallTake", "Keeper.Take", 2) + Stub("CallGiveBack", "Keeper.GiveBack", 4) +
         Stub("CallUseKept", "Keeper.UseKept", 1) + Stub("CallPair", "Keeper.Pair", 1);
}

constexpr std::uint32_t HOLDER = 0;
constexpr std::uint32_t KEEPER = 1;

constexpr std::uint32_t USE = 1;
constexpr std::uint32_t BURN = 2;
constexpr std::uint32_t BORROW = 3;
constexpr std::uint32_t TAKE = 4;
constexpr std::uint32_t GIVE_BACK = 5;
constexpr std::uint32_t USE_KEPT = 6;
constexpr std::uint32_t PAIR = 7;

constexpr std::uint64_t TOKEN_HANDLE = 1;
constexpr std::uint64_t OTHER_TOKEN = 2;
constexpr std::uint64_t KEEPER_HANDLE = 3;

constexpr std::uint64_t NOTHING = 0;
constexpr std::uint64_t DO_USE = 1;
constexpr std::uint64_t DO_BURN = 2;

// What the holder is told when the runtime refused the keeper's own call: a component hands on the outcome, and not a
// detail that is NeuronCore's to give (ADR-009).
constexpr std::uint64_t REFUSED_BELOW = PCode::MakeResultWord(Outcome::Rejected, 0);

constexpr std::uint64_t ROOM = BASE + 256;
constexpr std::uint64_t COUNT = BASE + 512;

// The two components, and the test behind the tokens: it answers *done* and notes each call.
class Pair
{
public:
  Pair()
    : m_holder(HolderText()),
      m_keeper(KeeperText()),
      m_group({{m_holder, {Runtime::ImportBinding{.tag = 100}, Runtime::ImportBinding{.tag = 200}, Group::ToComponent(KEEPER, 0)}},
               {m_keeper, {}}},
              {Group::Provides{.part = 0, .interfaceIndex = 0}})
  {
  }

  [[nodiscard]] Group& Whole()
  {
    return m_group;
  }

  [[nodiscard]] Runtime::RunResult Run(std::uint32_t _function, std::initializer_list<std::uint64_t> _arguments)
  {
    m_calls.clear();
    Runtime::RunResult result = m_group.Call(HOLDER, _function, _arguments);
    while (result.status == RunStatus::CallsOut)
    {
      const Runtime::OutgoingCall call = m_group.Instance().PendingCall();
      m_calls.push_back(Noted{.component = call.componentIndex, .number = call.handleNumber, .tag = call.tag, .operation = call.operation});
      Assert::IsTrue(m_group.Instance().AnswerPending(Outcome::Done, 0, {}) == AnswerStatus::Delivered);
      result = m_group.Instance().Run(NO_BUDGET);
    }
    return result;
  }

  [[nodiscard]] std::uint64_t Do(std::uint32_t _function, std::initializer_list<std::uint64_t> _arguments)
  {
    const Runtime::RunResult result = Run(_function, _arguments);
    Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Returned), static_cast<std::uint32_t>(result.status));
    return result.value;
  }

  // The last run made one call of a token: this component, under this number of its own, of this token.
  void ExpectOneCall(std::uint32_t _component, std::uint64_t _number, std::uint64_t _tag, std::uint32_t _operation = 0) const
  {
    Assert::AreEqual(std::size_t{1}, m_calls.size());
    Assert::AreEqual(_component, m_calls[0].component);
    Assert::AreEqual(_number, m_calls[0].number);
    Assert::AreEqual(_tag, m_calls[0].tag);
    Assert::AreEqual(_operation, m_calls[0].operation);
  }

  // The number the keeper was last given.
  [[nodiscard]] std::uint64_t Kept() const
  {
    return m_group.U64At(KEEPER, BASE);
  }

private:
  struct Noted
  {
    std::uint32_t component = 0;
    std::uint64_t number = 0;
    std::uint64_t tag = 0;
    std::uint32_t operation = 0;
  };

  std::string m_holder;
  std::string m_keeper;
  Group m_group;
  std::vector<Noted> m_calls;
};

// An app across a splittable link, whose tokens are splittable too, and the test behind both.
constexpr std::string_view FAR_APP = R"pasm(
.version 1
.memory 1024
.frames 64
.interface Pass splittable import
  .states 2
  .operation Turn write
    .protocol 0 1 0
.end
.interface Pass splittable import
  .states 2
  .operation Turn write
    .protocol 0 1 0
.end
.interface Far splittable import
  .operation Send write
    .param value handle lend 0
    .param value handle give 0
    .result value handle give 0
  .operation Look read
    .param value handle give 0
.end
)pasm";

[[nodiscard]] std::string FarText()
{
  return std::string(FAR_APP) + Stub("CallTurn", "0", 1) + Stub("CallSend", "Far.Send", 4) + Stub("RetrySend", "Far.Send", 4, "retryi") +
         Stub("CallLook", "Far.Look", 2);
}

constexpr std::uint32_t TURN = 1;
constexpr std::uint32_t SEND = 2;
constexpr std::uint32_t RETRY_SEND = 3;
constexpr std::uint32_t LOOK = 4;

constexpr std::uint64_t FIRST_PASS = 1;
constexpr std::uint64_t SECOND_PASS = 2;
constexpr std::uint64_t FAR_HANDLE = 3;
constexpr std::uint64_t WAIT = 1000;

[[nodiscard]] Group FarApp()
{
  static const std::string APP_TEXT = FarText();
  return Group({{APP_TEXT, {Runtime::ImportBinding{.tag = 1}, Runtime::ImportBinding{.tag = 2}, Group::ToProvided(1)}}},
               {Group::Provides{.part = 0, .interfaceIndex = 0}, Group::Provides{.part = 0, .interfaceIndex = 2}});
}

void CallsOut(Group& _group, std::uint32_t _function, std::initializer_list<std::uint64_t> _arguments)
{
  Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::CallsOut),
                   static_cast<std::uint32_t>(_group.Call(0, _function, _arguments).status));
}

[[nodiscard]] std::uint64_t Answer(Group& _group, Outcome _outcome, std::span<const Runtime::PassedHandle> _handles = {})
{
  Assert::AreEqual(static_cast<std::uint32_t>(AnswerStatus::Delivered),
                   static_cast<std::uint32_t>(_group.Instance().AnswerPending(_outcome, 0, {}, _handles)));
  const Runtime::RunResult result = _group.Instance().Run(NO_BUDGET);
  Assert::AreEqual(static_cast<std::uint32_t>(RunStatus::Returned), static_cast<std::uint32_t>(result.status));
  return result.value;
}

[[nodiscard]] std::uint64_t Word(Outcome _outcome)
{
  return PCode::MakeResultWord(_outcome, 0);
}

} // namespace

TEST_CLASS(HandleValueTests)
{
public:
  TEST_METHOD(ALentHandleIsTheReceiversUntilTheCallReturns)
  {
    Pair pair;
    Assert::AreEqual(DONE, pair.Do(BORROW, {KEEPER_HANDLE, OTHER_TOKEN, DO_USE}));
    // The keeper has a number of its own for it, and it leads to the holder's second token.
    pair.ExpectOneCall(KEEPER, 1, 200);
    // It wrote the number down, which names nothing now. The holder's is as it was.
    Assert::AreEqual(REFUSED_BELOW, pair.Do(USE_KEPT, {KEEPER_HANDLE, DO_USE}));
    Assert::AreEqual(DONE, pair.Do(USE, {OTHER_TOKEN}));
    pair.ExpectOneCall(HOLDER, 2, 200);
    // The next has another number: none is used twice.
    Assert::AreEqual(DONE, pair.Do(BORROW, {KEEPER_HANDLE, OTHER_TOKEN, NOTHING}));
    Assert::AreEqual(std::uint64_t{2}, pair.Kept());
  }

  TEST_METHOD(WhatIsDoneThroughALentHandleIsSeenByItsOwner)
  {
    Pair pair;
    Assert::AreEqual(DONE, pair.Do(BORROW, {KEEPER_HANDLE, TOKEN_HANDLE, DO_BURN}));
    pair.ExpectOneCall(KEEPER, 1, 100, TOKEN_BURN);
    Assert::AreEqual(RejectedFor(Detail::Closed), pair.Do(USE, {TOKEN_HANDLE}));
    Assert::AreEqual(RejectedFor(Detail::Closed), pair.Do(BORROW, {KEEPER_HANDLE, TOKEN_HANDLE, NOTHING}));
    Assert::AreEqual(DONE, pair.Do(USE, {OTHER_TOKEN}));
  }

  TEST_METHOD(AGivenHandleChangesHandsWhenTheCallIsDone)
  {
    Pair pair;
    Assert::AreEqual(DONE, pair.Do(TAKE, {KEEPER_HANDLE, TOKEN_HANDLE, DONE}));
    Assert::AreEqual(RejectedFor(Detail::Closed), pair.Do(USE, {TOKEN_HANDLE}));
    Assert::AreEqual(DONE, pair.Do(USE_KEPT, {KEEPER_HANDLE, DO_USE}));
    pair.ExpectOneCall(KEEPER, 1, 100);

    // And back, as a result: a number the holder has not had before.
    Assert::AreEqual(DONE, pair.Do(GIVE_BACK, {KEEPER_HANDLE, 1, ROOM, 1, COUNT}));
    Assert::AreEqual(std::uint64_t{4}, pair.Whole().U64At(HOLDER, ROOM));
    Assert::AreEqual(DONE, pair.Do(USE, {4}));
    pair.ExpectOneCall(HOLDER, 4, 100);
    Assert::AreEqual(REFUSED_BELOW, pair.Do(USE_KEPT, {KEEPER_HANDLE, DO_USE}));
  }

  TEST_METHOD(AGivenHandleStaysWhereItWasWhenNothingHappened)
  {
    Pair pair;
    const std::uint64_t busy = Word(Outcome::Busy);
    Assert::AreEqual(busy, pair.Do(TAKE, {KEEPER_HANDLE, TOKEN_HANDLE, busy}));
    Assert::AreEqual(REFUSED_BELOW, pair.Do(USE_KEPT, {KEEPER_HANDLE, DO_USE}));
    Assert::AreEqual(DONE, pair.Do(USE, {TOKEN_HANDLE}));
    pair.ExpectOneCall(HOLDER, 1, 100);
  }

  TEST_METHOD(OnlyAHandleThatIsHeldCanBePassed)
  {
    Pair pair;
    for (const std::uint32_t operation : {BORROW, TAKE})
    {
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), pair.Do(operation, {KEEPER_HANDLE, 0, DONE}));
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), pair.Do(operation, {KEEPER_HANDLE, 4, DONE}));
      Assert::AreEqual(RejectedFor(Detail::NoSuchHandle), pair.Do(operation, {KEEPER_HANDLE, 0x100000001u, DONE}));
      Assert::AreEqual(RejectedFor(Detail::WrongInterface), pair.Do(operation, {KEEPER_HANDLE, KEEPER_HANDLE, DONE}));
    }
    Assert::AreEqual(std::uint64_t{0}, pair.Kept(), L"the keeper was never entered");
    Assert::AreEqual(DONE, pair.Do(BURN, {TOKEN_HANDLE}));
    Assert::AreEqual(RejectedFor(Detail::Closed), pair.Do(TAKE, {KEEPER_HANDLE, TOKEN_HANDLE, DONE}));
  }

  TEST_METHOD(AHandleIsGivenOnceAndNotLentBesides)
  {
    Pair pair;
    std::vector<std::uint8_t>& memory = pair.Whole().Memory(HOLDER);
    memory[0] = 1;
    memory[8] = 1;
    Assert::AreEqual(RejectedFor(Detail::BadValue), pair.Do(PAIR, {KEEPER_HANDLE, BASE}));
    Assert::AreEqual(DONE, pair.Do(USE, {TOKEN_HANDLE}));
    memory[8] = 2;
    Assert::AreEqual(DONE, pair.Do(PAIR, {KEEPER_HANDLE, BASE}));
    Assert::AreEqual(std::uint64_t{1}, pair.Kept());
    Assert::AreEqual(std::uint64_t{2}, pair.Whole().U64At(KEEPER, BASE + 8));
    Assert::AreEqual(DONE, pair.Do(USE, {TOKEN_HANDLE}));
    Assert::AreEqual(RejectedFor(Detail::Closed), pair.Do(USE, {OTHER_TOKEN}));
  }

  TEST_METHOD(AResultThatIsNotTheComponentsToGiveStopsTheInstance)
  {
    const auto expectBadAnswer = [](Pair& _pair, std::uint64_t _count)
    { ExpectFaultIn(_pair.Run(GIVE_BACK, {KEEPER_HANDLE, _count, ROOM, 2, COUNT}), KEEPER, FaultKind::BadAnswer, 3, 8); };
    Pair nothing; // zero is no handle
    expectBadAnswer(nothing, 1);
    Pair lent; // it was, for a call that is over
    Assert::AreEqual(DONE, lent.Do(BORROW, {KEEPER_HANDLE, TOKEN_HANDLE, NOTHING}));
    expectBadAnswer(lent, 1);
    Pair twice;
    Assert::AreEqual(DONE, twice.Do(TAKE, {KEEPER_HANDLE, TOKEN_HANDLE, DONE}));
    expectBadAnswer(twice, 2);
    Pair burned;
    Assert::AreEqual(DONE, burned.Do(TAKE, {KEEPER_HANDLE, TOKEN_HANDLE, DONE}));
    Assert::AreEqual(DONE, burned.Do(USE_KEPT, {KEEPER_HANDLE, DO_BURN}));
    expectBadAnswer(burned, 1);
  }

  TEST_METHOD(ATableThatIsFullRefusesTheCallBeforeItIsMade)
  {
    // Each component may hold four beside its imports. Room for five coming back is refused, whatever would come.
    Pair pair;
    Assert::AreEqual(DONE, pair.Do(TAKE, {KEEPER_HANDLE, TOKEN_HANDLE, DONE}));
    Assert::AreEqual(RejectedFor(Detail::TooLarge), pair.Do(GIVE_BACK, {KEEPER_HANDLE, 1, ROOM, 5, COUNT}));
    Assert::AreEqual(DONE, pair.Do(GIVE_BACK, {KEEPER_HANDLE, 1, ROOM, 4, COUNT}));
    // The one it holds now takes one of the four places, and giving it away frees it.
    Assert::AreEqual(RejectedFor(Detail::TooLarge), pair.Do(GIVE_BACK, {KEEPER_HANDLE, 1, ROOM, 4, COUNT}));
    Assert::AreEqual(DONE, pair.Do(TAKE, {KEEPER_HANDLE, 4, DONE}));
    Assert::AreEqual(DONE, pair.Do(GIVE_BACK, {KEEPER_HANDLE, 1, ROOM, 4, COUNT}));
    // So does closing it. Lending never fills a table, however often.
    Assert::AreEqual(DONE, pair.Do(BURN, {5}));
    Assert::AreEqual(RejectedFor(Detail::Closed), pair.Do(USE, {5}));
    for (int index = 0; index < 10; ++index)
    {
      Assert::AreEqual(DONE, pair.Do(BORROW, {KEEPER_HANDLE, OTHER_TOKEN, DO_USE}));
    }
  }

  TEST_METHOD(EachHandleCostsItsNumber)
  {
    Pair pair;
    static_cast<void>(pair.Do(BORROW, {KEEPER_HANDLE, OTHER_TOKEN, NOTHING}));
    // The holder: a frame of 7, three `mov`, the `calli`, the `ret`. The message is the number of 8 bytes and the
    // handle's 8. The keeper: a frame of 7, two instructions, a call into a frame of 5, two, a `jz`, and two `ret`.
    Assert::AreEqual(std::uint64_t{7 + 5 + 16 + 7 + 3 + 5 + 3 + 1}, pair.Whole().Instance().StepCount());
  }

  TEST_METHOD(HandlesGoOutWithACallAndComeBackWithItsAnswer)
  {
    Group app = FarApp();
    CallsOut(app, TURN, {FIRST_PASS, WAIT});
    Assert::AreEqual(DONE, Answer(app, Outcome::Done));
    CallsOut(app, SEND, {FAR_HANDLE, WAIT, FIRST_PASS, SECOND_PASS, ROOM});
    const std::span<const Runtime::PassedHandle> sent = app.Instance().PendingCall().handles;
    Assert::IsTrue(app.Instance().PendingCall().message.empty());
    Assert::AreEqual(std::size_t{2}, sent.size());
    Assert::AreEqual(std::uint64_t{1}, sent[0].binding.tag);
    Assert::AreEqual(std::uint32_t{1}, std::uint32_t{sent[0].state}, L"it was turned");
    Assert::AreEqual(std::uint64_t{2}, sent[1].binding.tag);
    Assert::AreEqual(std::uint32_t{0}, std::uint32_t{sent[1].state});

    // An answer that does not bring back exactly one handle of the interface is not taken.
    const Runtime::PassedHandle good{.binding = Runtime::ImportBinding{.index = 0, .tag = 9}, .state = 0};
    const Runtime::PassedHandle two[2] = {good, good};
    const auto expectBad = [&app](std::span<const Runtime::PassedHandle> _handles)
    { Assert::IsTrue(app.Instance().AnswerPending(Outcome::Done, 0, {}, _handles) == AnswerStatus::BadAnswer); };
    expectBad({});
    expectBad(two);
    for (const Runtime::PassedHandle& bad :
         {Runtime::PassedHandle{.binding = Runtime::ImportBinding{.index = 1}, .state = 0}, // of another interface
          Runtime::PassedHandle{.binding = Runtime::ImportBinding{.index = 2}, .state = 0}, // of none
          Runtime::PassedHandle{.binding = Runtime::ImportBinding{.index = 0}, .state = 2}, // in no state it has
          Runtime::PassedHandle{.binding = Group::ToComponent(0, 0), .state = 0}})          // of no export
    {
      expectBad(std::span<const Runtime::PassedHandle>(&bad, 1));
    }
    Assert::IsTrue(app.Instance().AnswerPending(Outcome::Busy, 0, {}, std::span<const Runtime::PassedHandle>(&good, 1)) ==
                   AnswerStatus::BadAnswer);

    Assert::AreEqual(DONE, Answer(app, Outcome::Done, std::span<const Runtime::PassedHandle>(&good, 1)));
    Assert::AreEqual(std::uint64_t{4}, app.U64At(0, ROOM));
    CallsOut(app, TURN, {4, WAIT});
    Assert::AreEqual(std::uint64_t{9}, app.Instance().PendingCall().tag);
    Assert::AreEqual(DONE, Answer(app, Outcome::Done));
    Assert::AreEqual(RejectedFor(Detail::Closed), app.Returns(0, TURN, {SECOND_PASS, WAIT}), L"it was given");
  }

  TEST_METHOD(AWriteOfUnknownOutcomeHoldsTheHandlesItPassed)
  {
    const Runtime::PassedHandle back{.binding = Runtime::ImportBinding{.index = 0, .tag = 9}, .state = 0};
    for (const Outcome outcome : {Outcome::Done, Outcome::Conflict})
    {
      Group app = FarApp();
      CallsOut(app, SEND, {FAR_HANDLE, WAIT, FIRST_PASS, SECOND_PASS, ROOM});
      Assert::AreEqual(Word(Outcome::TimedOut), Answer(app, Outcome::TimedOut));
      // Neither can be used, and neither can go with another call.
      Assert::AreEqual(RejectedFor(Detail::Unresolved), app.Returns(0, TURN, {FIRST_PASS, WAIT}));
      Assert::AreEqual(RejectedFor(Detail::Unresolved), app.Returns(0, TURN, {SECOND_PASS, WAIT}));
      // A retry passes the same two in the same places, though the message has no bytes to tell them by.
      Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Returns(0, RETRY_SEND, {FAR_HANDLE, WAIT, SECOND_PASS, FIRST_PASS, ROOM}));
      Assert::AreEqual(RejectedFor(Detail::RetryDiffers), app.Returns(0, RETRY_SEND, {FAR_HANDLE, WAIT, FIRST_PASS, 0, ROOM}));
      CallsOut(app, RETRY_SEND, {FAR_HANDLE, WAIT, FIRST_PASS, SECOND_PASS, ROOM});
      Assert::AreEqual(std::size_t{2}, app.Instance().PendingCall().handles.size());
      const bool isDone = outcome == Outcome::Done;
      Assert::AreEqual(
        Word(outcome),
        Answer(app, outcome, isDone ? std::span<const Runtime::PassedHandle>(&back, 1) : std::span<const Runtime::PassedHandle>()));
      // The lent one is free again. The given one is gone, or the app's as before.
      CallsOut(app, TURN, {FIRST_PASS, WAIT});
      Assert::AreEqual(DONE, Answer(app, Outcome::Done));
      if (isDone)
      {
        Assert::AreEqual(RejectedFor(Detail::Closed), app.Returns(0, TURN, {SECOND_PASS, WAIT}));
      }
      else
      {
        CallsOut(app, TURN, {SECOND_PASS, WAIT});
        Assert::AreEqual(DONE, Answer(app, Outcome::Done));
      }
    }
  }

  TEST_METHOD(AHandleWithAnUnresolvedWriteCannotBePassed)
  {
    Group app = FarApp();
    CallsOut(app, TURN, {FIRST_PASS, WAIT});
    Assert::AreEqual(Word(Outcome::TimedOut), Answer(app, Outcome::TimedOut));
    Assert::AreEqual(RejectedFor(Detail::Unresolved), app.Returns(0, SEND, {FAR_HANDLE, WAIT, FIRST_PASS, SECOND_PASS, ROOM}));
    Assert::AreEqual(RejectedFor(Detail::Unresolved), app.Returns(0, SEND, {FAR_HANDLE, WAIT, SECOND_PASS, FIRST_PASS, ROOM}));
  }

  TEST_METHOD(AWriteLeftUnresolvedThroughALentHandleIsTheOwnersToRetry)
  {
    // The app lends its pass to a component across a fused link, which turns it, is not answered, and says it is done.
    constexpr std::string_view PASS = R"pasm(
  .operation Turn write
.end
)pasm";
    const std::string app = ".version 1\n.memory 64\n.frames 32\n.interface Pass splittable import" + std::string(PASS) +
                            ".interface Turner fused import\n  .operation Borrow write\n    .param value handle lend Pass\n.end\n" +
                            Stub("CallTurn", "Pass.Turn", 1) + Stub("RetryTurn", "Pass.Turn", 1, "retryi") +
                            Stub("CallBorrow", "Turner.Borrow", 1);
    const std::string turner = ".version 1\n.memory 64\n.frames 32\n.interface Turner fused export\n  .operation Borrow write\n"
                               "    .param value handle lend Pass\n    .export Borrow\n.end\n.interface Pass splittable named" +
                               std::string(PASS) + R"pasm(
.function Borrow returns params 2 slots 5
    mov     s3, s1
    const32 s4, 100
    calli   s2, Pass.Turn
    const32 s2, 1
    ret     s2
.end
)pasm";
    Group group({{app, {Group::ToProvided(0), Group::ToComponent(1, 0)}}, {turner, {}}}, {Group::Provides{.part = 0, .interfaceIndex = 0}});
    CallsOut(group, 3, {2, 1});
    Assert::AreEqual(std::uint32_t{1}, group.Instance().PendingCall().componentIndex);
    Assert::AreEqual(DONE, Answer(group, Outcome::TimedOut));
    Assert::AreEqual(RejectedFor(Detail::Unresolved), group.Returns(0, 1, {1, WAIT}));
    Assert::AreEqual(RejectedFor(Detail::Unresolved), group.Returns(0, 3, {2, 1}));
    CallsOut(group, 2, {1, WAIT});
    const Runtime::OutgoingCall again = group.Instance().PendingCall();
    Assert::IsTrue(again.attempt == PCode::CallAttempt::Retry);
    Assert::AreEqual(std::uint32_t{0}, again.componentIndex);
    Assert::AreEqual(std::uint64_t{1}, again.entryNumber);
    Assert::AreEqual(DONE, Answer(group, Outcome::Done));
    CallsOut(group, 1, {1, WAIT});
    Assert::AreEqual(DONE, Answer(group, Outcome::Done));
  }

  TEST_METHOD(AReadThatIsNotAnsweredGivesNothingAway)
  {
    Group app = FarApp();
    CallsOut(app, LOOK, {FAR_HANDLE, WAIT, FIRST_PASS});
    Assert::AreEqual(Word(Outcome::TimedOut), Answer(app, Outcome::TimedOut));
    CallsOut(app, TURN, {FIRST_PASS, WAIT});
    Assert::AreEqual(DONE, Answer(app, Outcome::Done));
  }

  TEST_METHOD(ACallFromOutsideBringsHandlesAndTakesThemBack)
  {
    // The keeper alone, called by the test.
    const std::string keeper = KeeperText();
    Group group({{keeper, {}}}, {Group::Provides{.part = 0, .interfaceIndex = 1}, Group::Provides{.part = 0, .interfaceIndex = 0}});
    const auto call =
      [&group](std::uint32_t _operation, const Bytes& _message, const std::vector<Runtime::PassedHandle>& _handles, Detail& _outDetail)
    {
      return group.Instance().Call(0, 0, _operation, _message, _outDetail,
                                   Runtime::CallTerms{.deadlineNanoseconds = Runtime::DEADLINE_NONE, .handles = _handles});
    };
    const Runtime::PassedHandle token{.binding = Runtime::ImportBinding{.index = 0, .tag = 55}, .state = 0};
    const Bytes done = {1, 0, 0, 0, 0, 0, 0, 0};
    Detail detail = Detail::None;
    Assert::IsTrue(call(1, done, {}, detail) == EnterStatus::Rejected);
    Assert::IsTrue(detail == Detail::BadValue);
    Assert::IsTrue(call(1, done, {token, token}, detail) == EnterStatus::Rejected);
    Assert::IsTrue(call(1, done, {{.binding = Runtime::ImportBinding{.index = 1}, .state = 0}}, detail) == EnterStatus::Rejected);
    Assert::IsTrue(detail == Detail::WrongInterface);
    Assert::IsTrue(call(1, done, {{.binding = Runtime::ImportBinding{.index = 9}, .state = 0}}, detail) == EnterStatus::Rejected);
    Assert::IsTrue(detail == Detail::NoSuchHandle);
    Assert::AreEqual(std::uint64_t{0}, group.Instance().StepCount());

    // Given: it stays with the keeper, which gives it back when it is asked to.
    Assert::IsTrue(call(1, done, {token}, detail) == EnterStatus::Entered);
    Assert::AreEqual(DONE, group.Instance().Run(NO_BUDGET).value);
    Assert::IsTrue(group.Instance().AnswerHandles().empty());
    Assert::IsTrue(call(2, {1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0}, {}, detail) == EnterStatus::Entered);
    Assert::AreEqual(DONE, group.Instance().Run(NO_BUDGET).value);
    Assert::AreEqual(std::size_t{1}, group.Instance().AnswerHandles().size());
    Assert::AreEqual(std::uint64_t{55}, group.Instance().AnswerHandles()[0].binding.tag);
    // It is the test's now, and a call that is refused leaves the answer in hand.
    Assert::IsTrue(call(1, done, {}, detail) == EnterStatus::Rejected);
    Assert::AreEqual(std::size_t{1}, group.Instance().AnswerHandles().size());
    Assert::IsTrue(call(3, done, {}, detail) == EnterStatus::Entered);
    Assert::AreEqual(REFUSED_BELOW, group.Instance().Run(NO_BUDGET).value);
  }
};

} // namespace Neuron::RuntimeTests
