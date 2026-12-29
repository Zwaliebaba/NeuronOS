// Tests/RulesTests/IntentHarnessTests.cpp
//
// The intent rules run against every ordering (Design/Failure.md, "Intents and safe retries"; ADR-032). One intent,
// its caller, the receiver it is bound to and the device that becomes that receiver's heir. The harness visits every state that the steps
// below can reach in any order: the caller sends, is told nothing left the device, restarts or learns of the heir;
// the network delivers any request any number of times, or never; each clock moves on, the receivers' clocks within
// the skew the freshness rule allows; a receiver forgets a record; a time floor is lowered; the receiver is removed
// and its heir takes over, from a start with or without the receiver's work. A caller that was told *needs checking*
// looks the outcome up, as often as it likes and at the heir too (Rules/LookUp.h; ADR-116). In every state the effect has
// happened at most once in the object's order, and what the caller was told about it is true. A failure prints the steps
// that led to it.
#include "pch.h"
#include "Tests/RulesTests/LogWorld.h"
#include "Rules/Intent.h"
#include "Rules/LookUp.h"

#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RulesTests
{

namespace
{

constexpr std::uint64_t END = 1;
constexpr std::uint64_t SKEW = 1;
constexpr std::uint64_t LAST_TICK = 3;
constexpr std::uint64_t LONGEST_END = 100;

enum class CallerStatus : std::uint8_t
{
  Running,
  GaveUp,
  NeedsChecking,
  Done,
  NeverHappened
};

enum class Handover : std::uint8_t
{
  None,
  WithTheWork,
  WithoutTheWork
};

// The requests that can be on the network. A request names the receiver its intent is bound to.
enum class Message : std::size_t
{
  FirstToBound,
  RetryToBound,
  FirstToHeirAsBound,
  RetryToHeirAsBound,
  RetryToHeirForBound,
  LookUpToBound,
  LookUpToHeirAsBound,
  LookUpToHeirForBound,
  MessageCount
};

using enum Message;

// Where a request stands in State::inFlight.
constexpr std::size_t SlotOf(Message _message)
{
  return static_cast<std::size_t>(_message);
}

struct Receiver
{
  std::uint8_t now = 0;
  bool isLowered = false;
  bool hasRecord = false;
  bool hasForgotten = false;
  bool isClosed = false; // its record says that the intent never happens
};

struct State
{
  std::uint8_t callerNow = 0;
  bool wasSent = false;
  CallerStatus status = CallerStatus::Running;
  bool knowsHeir = false;
  bool isBoundToHeir = false;
  std::array<Receiver, 2> receivers{};
  Handover handover = Handover::None;
  // How often the effect is in the object's order, and whether the bound receiver's own effect is one of them.
  std::uint8_t effects = 0;
  bool isBoundEffectCounted = false;
  bool wasTakenBack = false;
  // How often the effect has happened anywhere, held work included, and whether the heir has run an unmarked request
  // that was meant for the bound receiver.
  std::uint8_t runs = 0;
  bool hasHeirRunFirstSend = false;
  std::array<bool, static_cast<std::size_t>(Message::MessageCount)> inFlight{};
  bool isDoneInFlight = false;
  bool isCheckInFlight = false;
  bool isNeverInFlight = false;
  // The bound receiver said that it never happens when it had an heir already, and did not know.
  bool wasClosedAfterHandover = false;

  [[nodiscard]] std::uint64_t Pack() const noexcept
  {
    std::uint64_t bits = 0;
    const auto put = [&bits](std::uint64_t _value, unsigned _width) { bits = (bits << _width) | _value; };
    put(callerNow, 2);
    put(wasSent ? 1 : 0, 1);
    put(static_cast<std::uint64_t>(status), 3);
    put(knowsHeir ? 1 : 0, 1);
    put(isBoundToHeir ? 1 : 0, 1);
    for (const Receiver& receiver : receivers)
    {
      put(receiver.now, 2);
      put(receiver.isLowered ? 1 : 0, 1);
      put(receiver.hasRecord ? 1 : 0, 1);
      put(receiver.hasForgotten ? 1 : 0, 1);
      put(receiver.isClosed ? 1 : 0, 1);
    }
    put(static_cast<std::uint64_t>(handover), 2);
    put(effects, 2);
    put(isBoundEffectCounted ? 1 : 0, 1);
    put(wasTakenBack ? 1 : 0, 1);
    put(runs, 2);
    put(hasHeirRunFirstSend ? 1 : 0, 1);
    for (const bool isThere : inFlight)
    {
      put(isThere ? 1 : 0, 1);
    }
    put(isDoneInFlight ? 1 : 0, 1);
    put(isCheckInFlight ? 1 : 0, 1);
    put(isNeverInFlight ? 1 : 0, 1);
    put(wasClosedAfterHandover ? 1 : 0, 1);
    return bits;
  }
};

constexpr std::size_t BOUND = 0;
constexpr std::size_t HEIR = 1;

struct Model
{
  // Whether a receiver keeps the mark of what it has forgotten (ADR-032), and whether a time floor may be lowered.
  bool keepsMark = true;
  bool mayLower = true;
  // What a receiver holds to before it says that an intent never happens. Each can be taken away.
  bool keepsClosed = true;
  bool minsRole = true;
  std::uint64_t lookUpSkew = SKEW;

  struct Reached
  {
    std::uint64_t from;
    const char* step;
  };
  std::unordered_map<std::uint64_t, Reached> reached;
  std::vector<State> open;
  std::string failure;

  void Visit(const State& _from, const State& _to, const char* _step)
  {
    const std::uint64_t key = _to.Pack();
    if (reached.emplace(key, Reached{_from.Pack(), _step}).second)
    {
      open.push_back(_to);
    }
  }

  [[nodiscard]] std::string StepsTo(const State& _state) const
  {
    std::vector<const char*> steps;
    std::uint64_t key = _state.Pack();
    for (;;)
    {
      const Reached& how = reached.at(key);
      if (how.step == nullptr)
      {
        break;
      }
      steps.push_back(how.step);
      key = how.from;
    }
    std::string text;
    for (auto step = steps.rbegin(); step != steps.rend(); ++step)
    {
      text += "\n      ";
      text += *step;
    }
    return text;
  }

  void DeliverLookUp(const State& _from, Message _message, std::size_t _at, const char* _step)
  {
    State next = _from;
    Receiver& receiver = next.receivers[_at];
    const bool isBound = (_at == HEIR) == (_message == LookUpToHeirAsBound);
    const Rules::ReceiverRole role = isBound || !minsRole ? Rules::ReceiverRole::Bound : Rules::ReceiverRole::Heir;
    const Rules::IntentTrace trace{.record = {.isHeld = receiver.hasRecord || receiver.isClosed, .fingerprint = {}}, .isOpen = false};
    const Rules::ReceiverTime time{receiver.now, LONGEST_END, receiver.hasForgotten ? END : 0};
    switch (Rules::JudgeLookUp({.fingerprint = {}, .endSeconds = END}, trace, role, true, time, lookUpSkew))
    {
    case Rules::LookUpDecision::AnswerFromRecord:
      (receiver.isClosed ? next.isNeverInFlight : next.isDoneInFlight) = true;
      break;
    case Rules::LookUpDecision::CloseThenNever:
      receiver.isClosed = keepsClosed;
      next.isNeverInFlight = true;
      next.wasClosedAfterHandover = next.wasClosedAfterHandover || (_at == BOUND && _from.handover != Handover::None);
      break;
    case Rules::LookUpDecision::StillUnknown: // it needs checking as before
    case Rules::LookUpDecision::RejectCaller:
    case Rules::LookUpDecision::RejectDifferent:
      break;
    }
    Visit(_from, next, _step);
  }

  void Deliver(const State& _from, Message _message, std::size_t _at, const char* _step)
  {
    State next = _from;
    Receiver& receiver = next.receivers[_at];
    const bool namesHeir = _message == FirstToHeirAsBound || _message == RetryToHeirAsBound;
    Rules::ReceiverRole role = Rules::ReceiverRole::Other;
    if ((_at == HEIR) == namesHeir)
    {
      role = Rules::ReceiverRole::Bound;
    }
    else if (_at == HEIR && _from.handover != Handover::None)
    {
      role = Rules::ReceiverRole::Heir;
    }
    Rules::IntentRequest request;
    request.endSeconds = END;
    request.isMarkedRetry = _message == RetryToBound || _message == RetryToHeirAsBound || _message == RetryToHeirForBound;
    const Rules::IntentRecord record{receiver.hasRecord || receiver.isClosed, {}};
    const Rules::ReceiverTime receiverTime{receiver.now, LONGEST_END, receiver.hasForgotten ? END : 0};
    switch (Rules::JudgeRequest(request, record, role, true, receiverTime))
    {
    case Rules::IntentDecision::Start:
      receiver.hasRecord = true;
      next.runs = static_cast<std::uint8_t>(next.runs < 2 ? next.runs + 1 : 2);
      next.hasHeirRunFirstSend = next.hasHeirRunFirstSend || (role == Rules::ReceiverRole::Heir && !request.isMarkedRetry);
      // What a removed device does after its heir's start is held and is in no order (Objects.md).
      if (_at == HEIR || _from.handover == Handover::None)
      {
        next.effects = static_cast<std::uint8_t>(next.effects + 1);
        next.isBoundEffectCounted = next.isBoundEffectCounted || _at == BOUND;
      }
      else
      {
        // Its done is the one the design says can be taken back.
        next.wasTakenBack = true;
      }
      next.isDoneInFlight = true;
      break;
    case Rules::IntentDecision::AnswerFromRecord:
      (receiver.isClosed ? next.isNeverInFlight : next.isDoneInFlight) = true;
      break;
    case Rules::IntentDecision::NeedsChecking:
      next.isCheckInFlight = true;
      break;
    case Rules::IntentDecision::RejectCaller:
    case Rules::IntentDecision::RejectDifferent:
    case Rules::IntentDecision::RejectEnd:
    case Rules::IntentDecision::RejectReceiver:
      break;
    }
    Visit(_from, next, _step);
  }

  void Expand(const State& _state)
  {
    // The caller.
    if (_state.callerNow < END + 1)
    {
      State next = _state;
      ++next.callerNow;
      Visit(_state, next, "the caller's clock moves on");
    }
    if (_state.status == CallerStatus::Running)
    {
      const Rules::IntentProgress progress{_state.wasSent};
      const Rules::CallerStep step = Rules::NextStep(progress, _state.callerNow, END);
      if (step == Rules::CallerStep::GiveUp || step == Rules::CallerStep::NeedsChecking)
      {
        State next = _state;
        next.status = step == Rules::CallerStep::GiveUp ? CallerStatus::GaveUp : CallerStatus::NeedsChecking;
        Visit(_state, next, step == Rules::CallerStep::GiveUp ? "the caller gives up" : "the caller reports needs checking");
      }
      else
      {
        // Before anything was sent the intent is free: it is bound to the receiver the caller now knows of.
        const bool toHeir = _state.wasSent ? (_state.isBoundToHeir || _state.knowsHeir) : _state.knowsHeir;
        const bool asBound = _state.wasSent ? _state.isBoundToHeir : toHeir;
        Message message = step == Rules::CallerStep::SendFirst ? FirstToBound : RetryToBound;
        if (toHeir)
        {
          message = step == Rules::CallerStep::SendFirst ? FirstToHeirAsBound : asBound ? RetryToHeirAsBound : RetryToHeirForBound;
        }
        State unreachable = _state;
        unreachable.wasSent = Rules::AfterAttempt(progress, Rules::AttemptEnd::Unreachable).wasSent;
        Visit(_state, unreachable, "the caller tries and nothing leaves the device");
        State sent = _state;
        sent.isBoundToHeir = asBound;
        sent.wasSent = Rules::AfterAttempt(progress, Rules::AttemptEnd::TimedOut).wasSent;
        sent.inFlight[SlotOf(message)] = true;
        Visit(_state, sent, step == Rules::CallerStep::SendFirst ? "the caller sends, unmarked" : "the caller sends a marked retry");
      }
      State restarted = _state;
      restarted.wasSent = Rules::AfterRestart(progress).wasSent;
      Visit(_state, restarted, "the caller restarts");
      if (_state.handover != Handover::None && !_state.knowsHeir)
      {
        State next = _state;
        next.knowsHeir = true;
        Visit(_state, next, "the caller learns of the heir");
      }
      if (_state.isDoneInFlight || _state.isCheckInFlight)
      {
        State next = _state;
        next.status = _state.isDoneInFlight ? CallerStatus::Done : CallerStatus::NeedsChecking;
        Visit(_state, next, _state.isDoneInFlight ? "the caller is answered done" : "the caller is answered needs checking");
        if (_state.isDoneInFlight && _state.isCheckInFlight)
        {
          next.status = CallerStatus::NeedsChecking;
          Visit(_state, next, "the caller is answered needs checking");
        }
      }
    }

    // A caller that was told *needs checking* asks what became of it. An answer to an earlier attempt is one too.
    if (_state.status == CallerStatus::NeedsChecking)
    {
      State asked = _state;
      asked.inFlight[SlotOf(_state.isBoundToHeir ? LookUpToHeirAsBound : LookUpToBound)] = true;
      Visit(_state, asked, "the caller looks it up at the receiver it is bound to");
      if (_state.knowsHeir && !_state.isBoundToHeir)
      {
        asked = _state;
        asked.inFlight[SlotOf(LookUpToHeirForBound)] = true;
        Visit(_state, asked, "the caller looks it up at the heir");
      }
      for (const bool isDone : {true, false})
      {
        if (isDone ? _state.isDoneInFlight : _state.isNeverInFlight)
        {
          State next = _state;
          next.status = isDone ? CallerStatus::Done : CallerStatus::NeverHappened;
          Visit(_state, next, isDone ? "the caller is told that it happened" : "the caller is told that it never happens");
        }
      }
    }

    // The network: a request arrives, once more or for the first time. One that is never delivered is lost.
    for (std::size_t slot = 0; slot < _state.inFlight.size(); ++slot)
    {
      if (!_state.inFlight[slot])
      {
        continue;
      }
      const Message message = static_cast<Message>(slot);
      if (message == LookUpToBound)
      {
        DeliverLookUp(_state, LookUpToBound, BOUND, "a lookup arrives at the bound receiver");
        continue;
      }
      if (message == LookUpToHeirAsBound || message == LookUpToHeirForBound)
      {
        DeliverLookUp(_state, message, HEIR, "a lookup arrives at the heir");
        continue;
      }
      const bool isForHeir = message != FirstToBound && message != RetryToBound;
      if (!isForHeir)
      {
        Deliver(_state, message, BOUND, "a request arrives at the bound receiver");
        Deliver(_state, message, HEIR,
                _state.handover != Handover::None ? "a request for the bound receiver arrives at its heir"
                                                  : "a request for the bound receiver arrives at another device");
      }
      else
      {
        Deliver(_state, message, HEIR, "a request arrives at the heir");
      }
    }

    // The receivers.
    for (std::size_t at = 0; at < _state.receivers.size(); ++at)
    {
      const Receiver& receiver = _state.receivers[at];
      const Receiver& other = _state.receivers[1 - at];
      const bool isWithinSkew = receiver.isLowered || other.isLowered || receiver.now < other.now + SKEW;
      if (receiver.now < LAST_TICK && isWithinSkew)
      {
        State next = _state;
        ++next.receivers[at].now;
        Visit(_state, next, at == BOUND ? "the bound receiver's clock moves on" : "the heir's clock moves on");
      }
      if ((receiver.hasRecord || receiver.isClosed) && Rules::MayForget(END, receiver.now, SKEW))
      {
        State next = _state;
        next.receivers[at].hasRecord = false;
        next.receivers[at].isClosed = false;
        next.receivers[at].hasForgotten = keepsMark && Rules::ForgottenThroughAfter(0, END) >= END;
        Visit(_state, next, at == BOUND ? "the bound receiver forgets its record" : "the heir forgets its record");
      }
      if (mayLower && !receiver.isLowered && receiver.now != 0)
      {
        State next = _state;
        next.receivers[at].isLowered = true;
        next.receivers[at].now = 0;
        Visit(_state, next, at == BOUND ? "the bound receiver's time floor is lowered" : "the heir's time floor is lowered");
      }
    }

    // The bound receiver is removed and its heir takes over. A start at or above the receiver's work hands over the
    // effect, its record and the mark of what was forgotten, which are one durable state. A start below it leaves
    // the receiver's work held for review, out of the order.
    if (_state.handover == Handover::None)
    {
      State with = _state;
      with.handover = Handover::WithTheWork;
      with.receivers[HEIR].hasRecord = with.receivers[HEIR].hasRecord || _state.receivers[BOUND].hasRecord;
      with.receivers[HEIR].isClosed =
        !with.receivers[HEIR].hasRecord && (with.receivers[HEIR].isClosed || _state.receivers[BOUND].isClosed);
      with.receivers[HEIR].hasForgotten = with.receivers[HEIR].hasForgotten || _state.receivers[BOUND].hasForgotten;
      Visit(_state, with, "the heir takes over, from a start with the bound receiver's work");
      State without = _state;
      without.handover = Handover::WithoutTheWork;
      if (_state.isBoundEffectCounted)
      {
        without.effects = static_cast<std::uint8_t>(without.effects - 1);
        without.isBoundEffectCounted = false;
        without.wasTakenBack = true;
      }
      Visit(_state, without, "the heir takes over, from a start below the bound receiver's work");
    }
  }

  // Visits every reachable state. Returns the first state in which `_isBroken` holds, if there is one.
  [[nodiscard]] bool Explore(bool (*_isBroken)(const State&), State& _outBroken)
  {
    const State first;
    reached.emplace(first.Pack(), Reached{0, nullptr});
    open.push_back(first);
    // First come, first served, so the steps to a broken state are as few as there are.
    for (std::size_t next = 0; next < open.size(); ++next)
    {
      const State state = open[next];
      if (_isBroken(state))
      {
        _outBroken = state;
        return true;
      }
      Expand(state);
    }
    return false;
  }
};

[[nodiscard]] bool HappenedTwice(const State& _state) noexcept
{
  return _state.effects > 1;
}

// Whether somebody was told that it never happens, and it did, work that is held for review included. Two times nobody can be held to that word. A receiver that
// has an heir and does not know it speaks for its own work alone, as with a done that is taken back. And an heir that
// starts without the receiver's work lacks the record too, so once a floor was lowered and no skew holds the two clocks
// together, it may start a late copy. Outside this model it never gets one: no receiver takes a call that was signed for
// another (Encoding/CallRecord.h, MachineRoute).
[[nodiscard]] bool WasDenied(const State& _state) noexcept
{
  const bool isExcused = _state.wasClosedAfterHandover || (_state.handover == Handover::WithoutTheWork &&
                                                           (_state.receivers[BOUND].isLowered || _state.receivers[HEIR].isLowered));
  return _state.isNeverInFlight && _state.runs != 0 && !isExcused;
}

// The effect is in the order at most once. Outside the order it has run a second time only where the heir ran an
// unmarked request meant for the bound receiver, which the heir cannot tell from a first send that never arrived:
// the other run is then held work of the removed device, and is in no order. And what the caller was told is true:
// it gives up only when nothing happened, and done means the effect is in the order once, except for the one done
// the design says can be taken back.
[[nodiscard]] bool IsBrokenByARequest(const State& _state) noexcept
{
  if (HappenedTwice(_state) || (_state.runs > 1 && !_state.hasHeirRunFirstSend))
  {
    return true;
  }
  if (_state.status == CallerStatus::GaveUp && _state.effects != 0)
  {
    return true;
  }
  return _state.status == CallerStatus::Done && _state.effects != 1 && !_state.wasTakenBack;
}

[[nodiscard]] bool IsBroken(const State& _state) noexcept
{
  return IsBrokenByARequest(_state) || WasDenied(_state);
}

void ExpectDenied(Model& _model, const char* _without)
{
  State broken;
  Assert::IsTrue(_model.Explore(&WasDenied, broken));
  const std::string steps = std::string(_without) + ", the word that it never happens is false:" + _model.StepsTo(broken);
  Logger::WriteMessage(steps.c_str());
}

} // namespace

TEST_CLASS(IntentHarnessTests)
{
public:
  TEST_METHOD(InEveryOrderingTheEffectHappensAtMostOnce)
  {
    Model model;
    State broken;
    const bool isBroken = model.Explore(&IsBroken, broken);
    const std::string summary = std::to_string(model.reached.size()) + " states visited";
    Logger::WriteMessage(summary.c_str());
    if (isBroken)
    {
      const std::string steps = "The steps:" + model.StepsTo(broken);
      Logger::WriteMessage(steps.c_str());
      Assert::Fail(L"The intent rules broke: the steps are in the test's output.");
    }
  }

  TEST_METHOD(TheEffectCanHappenAndTheCallerCanLearnOfIt)
  {
    // The other half of the test above, which rules that start nothing would pass: the plain case is reachable. So is
    // a retry that is answered from the record, and a first send that the heir runs.
    const auto isReached = [](bool (*_isIt)(const State&))
    {
      Model model;
      State found;
      return model.Explore(_isIt, found);
    };
    Assert::IsTrue(
      isReached([](const State& _state) { return _state.status == CallerStatus::Done && _state.effects == 1 && _state.runs == 1; }));
    Assert::IsTrue(isReached(
      [](const State& _state)
      {
        return _state.status == CallerStatus::Done && _state.runs == 1 && _state.inFlight[SlotOf(RetryToBound)] &&
               !_state.inFlight[SlotOf(FirstToBound)];
      }));
    Assert::IsTrue(isReached([](const State& _state) { return _state.hasHeirRunFirstSend && _state.effects == 1; }));
    // And a lookup ends in either answer.
    Assert::IsTrue(isReached([](const State& _state) { return _state.status == CallerStatus::NeverHappened && _state.runs == 0; }));
    Assert::IsTrue(
      isReached([](const State& _state)
                { return _state.status == CallerStatus::Done && _state.inFlight[SlotOf(LookUpToBound)] && _state.runs == 1; }));
  }

  // Each thing a receiver holds to before it says that an intent never happens, taken away alone: the answer is then
  // false in some ordering (ADR-116).
  TEST_METHOD(FindingAnEarlyWordThatItNeverHappensIsFalse)
  {
    Model model;
    model.lookUpSkew = 0;
    ExpectDenied(model, "Without the skew");
  }

  TEST_METHOD(FindingAWordThatIsNotKeptIsFalse)
  {
    Model model;
    model.keepsClosed = false;
    ExpectDenied(model, "Without a record that it never happens");
  }

  TEST_METHOD(FindingAnHeirsWordIsFalse)
  {
    Model model;
    model.minsRole = false;
    ExpectDenied(model, "Said by an heir");
  }

  TEST_METHOD(FindingAWordAboutWhatWasForgottenIsFalse)
  {
    Model model;
    model.keepsMark = false;
    model.mayLower = false;
    ExpectDenied(model, "Without the mark of what was forgotten");
  }

  TEST_METHOD(WithoutLoweringTheDesignsOwnRulesAreEnough)
  {
    // Failure.md as written, with no mark of what was forgotten, in a world where no time floor is ever lowered. A lookup
    // needs the mark there too, as the finding above it shows.
    Model model;
    model.keepsMark = false;
    model.mayLower = false;
    State broken;
    if (model.Explore(&IsBrokenByARequest, broken))
    {
      const std::string steps = "The steps:" + model.StepsTo(broken);
      Logger::WriteMessage(steps.c_str());
      Assert::Fail(L"The intent rules broke: the steps are in the test's output.");
    }
  }

  TEST_METHOD(FindingLoweringTheTimeFloorRunsAForgottenIntentAgain)
  {
    // ADR-032. Failure.md: "an intent is never forgotten while a request for it could still be started", because the
    // receiver's clock never runs behind its time floor. Identity.md lets a root key lower the floor. The harness
    // finds the steps: the receiver runs the request, forgets it once its end and the skew have passed, has its floor
    // lowered, and runs a second copy of the same request. The rules here close it with a mark the receiver keeps: the
    // latest end it has forgotten, at or below which it starts nothing it has no record of.
    Model model;
    model.keepsMark = false;
    State broken;
    Assert::IsTrue(model.Explore(&HappenedTwice, broken));
    const std::string steps = "Without the mark, the effect happens twice:" + model.StepsTo(broken);
    Logger::WriteMessage(steps.c_str());
  }
};

} // namespace Neuron::RulesTests
