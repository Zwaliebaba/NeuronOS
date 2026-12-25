// Tests/RuntimeServiceCoreTests/LookUpTests.cpp
//
// Looking an outcome up (Design/Failure.md, "Looking an outcome up"; ADR-116; AGENTS.md R22). First what a receiver
// answers, one condition at a time, and what a caller makes of it. Then a program that records an amount, and looks its
// record up when nobody can say, against every fault of a stated set and every pair of them:
//
//   - a lookup starts nothing;
//   - no two answers contradict: what was said never to happen never does, also not when every copy of the request
//     comes again after a restart and with the clock put back;
//   - the program records the amount again only when it was told that, so it takes effect at most once.
//
// The faults: the installation ends and starts again before any one record is handed over, a call to the object is served
// and its answer lost, a call to the object arrives long after its caller gave up, the answer to a post on the other
// machine is lost or there is no way to it, and a write to the store is made without an answer or only long after. The
// bound: any two of them in one run, at any two places.
#include "pch.h"

#include "RuntimeServiceCore/ContentSeal.h"
#include "RuntimeServiceCore/RuntimeRecords.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <algorithm>
#include <array>
#include <limits>
#include <map>
#include <set>
#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

constexpr std::uint64_t END_SECONDS = 30;
constexpr std::uint64_t SKEW_SECONDS = 20;
/// How long a record stays after its end and the skew. Every test here runs with forgetting on: a second after each
/// start and every twenty minutes from then the runtime looks for what may go (ADR-115). The searches below run for some
/// forty minutes of their own time, so a run has a few looks, and each look is a place for a fault.
constexpr std::uint64_t KEEP_SECONDS = 40;
constexpr std::uint64_t FORGET_EVERY_SECONDS = 1200;

[[nodiscard]] RuntimeServiceCore::RuntimeSettings ShortSettings() noexcept
{
  RuntimeServiceCore::RuntimeSettings settings;
  settings.skewSeconds = SKEW_SECONDS;
  settings.programEndNanoseconds = END_SECONDS * ONE_SECOND;
  settings.keepRecordsSeconds = KEEP_SECONDS;
  settings.forgetFirstNanoseconds = ONE_SECOND;
  settings.forgetEveryNanoseconds = FORGET_EVERY_SECONDS * ONE_SECOND;
  return settings;
}

[[nodiscard]] bool IsNever(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  return _outcome == PCode::Outcome::NotCommitted && _detail == static_cast<std::uint32_t>(PCode::Detail::NeverHappened);
}

[[nodiscard]] bool IsStillUnknown(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  return _outcome == PCode::Outcome::NeedsChecking && _detail == static_cast<std::uint32_t>(PCode::Detail::StillUnknown);
}

/// A receiver, and one intent it may have been sent.
struct Asked
{
  World world;
  Rig rig;
  std::uint64_t endsAtNanoseconds;

  explicit Asked(const App& _app = TallyApp, const RuntimeServiceCore::RuntimeSettings& _settings = ShortSettings())
    : world(),
      rig(world, _settings),
      endsAtNanoseconds(rig.WallNanoseconds() + END_SECONDS * ONE_SECOND)
  {
    world.tallyApp = _app;
  }

  [[nodiscard]] CallerAnswer Ask(const Encoding::ServeCall& _call)
  {
    const std::uint64_t call = rig.Serve(_call, 10 * ONE_SECOND);
    rig.Run(12 * ONE_SECOND);
    const CallerAnswer* const answer = rig.AnswerOf(call);
    Assert::IsTrue(answer != nullptr, L"every call is answered by its deadline");
    return *answer;
  }
  [[nodiscard]] Encoding::ServeCall Call(const Encoding::CallPurpose& _purpose) const
  {
    return CallFor(TALLY, TALLY_INTERFACE, RECORD, _purpose, Bytes64(static_cast<std::uint64_t>(AMOUNT)));
  }
  [[nodiscard]] Encoding::ServeCall FirstCall() const
  {
    return Call(Encoding::FirstSend{.intent = INTENT, .endsAtNanoseconds = endsAtNanoseconds});
  }
  [[nodiscard]] Encoding::ServeCall LookUpCall() const
  {
    return Call(Encoding::LookUp{.intent = INTENT, .endsAtNanoseconds = endsAtNanoseconds, .boundTo = EDGE});
  }
  [[nodiscard]] CallerAnswer LookUp()
  {
    const std::size_t startedBefore = world.started.size();
    const CallerAnswer answer = Ask(LookUpCall());
    Assert::AreEqual(startedBefore, world.started.size(), L"a lookup starts no instance");
    return answer;
  }
  /// Past the end and the skew, and not yet if `_seconds` is negative.
  void PassTheEnd(std::int64_t _seconds = 2)
  {
    const std::uint64_t until =
      endsAtNanoseconds + static_cast<std::uint64_t>(static_cast<std::int64_t>(SKEW_SECONDS) + _seconds) * ONE_SECOND;
    if (rig.WallNanoseconds() < until)
    {
      rig.PassQuietly(until - rig.WallNanoseconds());
    }
  }
  [[nodiscard]] bool HasRecord() const
  {
    return world.kept.contains(RuntimeServiceCore::ActivationRecordName(INTENT));
  }
};

[[nodiscard]] AppStep CountOnly(std::uint32_t, std::uint32_t, std::span<const std::uint8_t> _values,
                                const std::vector<AppReply>& _replies) noexcept
{
  if (_replies.empty())
  {
    return AppCall{.handle = COUNTER_HANDLE, .operation = 0, .values = {_values.begin(), _values.end()}, .isSplittable = false};
  }
  return AppReturn{.outcome = _replies[0].outcome, .values = Bytes64(static_cast<std::uint64_t>(AMOUNT))};
}

// ── A program that looks its record up ──

constexpr std::size_t RECORDS_MAX = 2; // how many amounts it may record, one after the other
constexpr std::size_t ROUNDS_MAX = 24; // how often it asks again about one of them
constexpr std::uint64_t WATCH_WAIT_SECONDS = 20;

[[nodiscard]] AppStep ToTally(PCode::CallAttempt _attempt)
{
  return AppCall{.handle = CALLER_TALLY_HANDLE,
                 .operation = RECORD,
                 .values = Bytes64(static_cast<std::uint64_t>(AMOUNT)),
                 .isSplittable = true,
                 .attempt = _attempt};
}

[[nodiscard]] AppStep EndWith(std::uint8_t _status)
{
  return AppReturn{.outcome = PCode::Outcome::Done, .values = {_status, 0, 0, 0}};
}

constexpr std::uint8_t RECORDED = 0;
constexpr std::uint8_t LEFT_OPEN = 1; // it stopped asking, and says that it does not know
constexpr std::uint8_t REFUSED = 2;   // it was told that nothing happened, and not by a lookup

/// Records an amount. While nobody can say what became of it, the program asks again: marked as a retry for as long as
/// that is allowed, and as a lookup after *needs checking*. It waits between two questions. Told that the record never
/// happens, it makes it anew, which is another write.
[[nodiscard]] AppStep LookingUpCaller(const std::vector<AppReply>& _replies)
{
  std::size_t next = 0;
  for (std::size_t record = 0; record < RECORDS_MAX; ++record)
  {
    auto attempt = PCode::CallAttempt::First;
    bool isNever = false;
    for (std::size_t round = 0; round < ROUNDS_MAX && !isNever; ++round)
    {
      if (next == _replies.size())
      {
        return ToTally(attempt);
      }
      const AppReply& reply = _replies[next++];
      if (PCode::EffectOf(reply.outcome) == PCode::Effect::Done)
      {
        return EndWith(RECORDED);
      }
      if (IsNever(reply.outcome, reply.detail))
      {
        isNever = true;
        continue;
      }
      if (reply.outcome == PCode::Outcome::NeedsChecking)
      {
        attempt = PCode::CallAttempt::LookUp;
      }
      else if (reply.outcome == PCode::Outcome::TimedOut)
      {
        attempt = PCode::CallAttempt::Retry;
      }
      else if (reply.outcome != PCode::Outcome::Busy && reply.outcome != PCode::Outcome::Unreachable)
      {
        return EndWith(REFUSED);
      }
      // A watch for a version that never comes ends at its deadline, which is how a component waits.
      if (next == _replies.size())
      {
        return AppCall{
          .handle = WATCH_HANDLE, .operation = 0, .values = Bytes64(std::numeric_limits<std::uint64_t>::max()), .isSplittable = true};
      }
      ++next;
    }
    if (!isNever)
    {
      return EndWith(LEFT_OPEN);
    }
  }
  return EndWith(LEFT_OPEN);
}

enum class FaultKind : std::uint8_t
{
  Crash,
  LostReply, // of a call to the object here
  LateCall,
  LostPostReply, // of a post on the other machine
  NoWayForPost,
  LostWrite,
  LateWrite
};

struct Fault
{
  FaultKind kind = FaultKind::Crash;
  std::uint64_t place = 0; // the step, call, post or write, from 1

  auto operator<=>(const Fault&) const = default;
};

/// What stays the same over one search.
struct Setting
{
  App tallyApp;
  bool isRestartLast = false; // the installation is ended once more after the program, before the late copies
  std::uint64_t putBackAtCrashNanoseconds = 0;
  std::size_t pairStride = 1;
};

struct Run
{
  std::uint64_t stepCount = 0;
  std::uint64_t callCount = 0;
  std::uint64_t postCount = 0;
  std::uint64_t writeCount = 0;
  bool isRecorded = false;
  bool wasToldNever = false;
  bool wasLookedUp = false;
  std::wstring broken;
};

void Expect(Run& _run, bool _holds, const wchar_t* _promise)
{
  if (!_holds && _run.broken.empty())
  {
    _run.broken = _promise;
  }
}

/// What each write of the program's was said to have come to, against what the world holds.
void CheckAnswers(Run& _run, const World& _world)
{
  std::map<Crypto::Hash256, bool> askedIntents;
  std::int64_t effectCount = 0;
  for (const Encoding::ServeCall& call : _world.localCalls)
  {
    if (const auto* first = std::get_if<Encoding::FirstSend>(&call.purpose))
    {
      askedIntents.emplace(first->intent, false);
    }
  }
  for (const auto& [intent, unused] : askedIntents)
  {
    const std::size_t versionCount = _world.VersionCount(TALLY, intent);
    Expect(_run, versionCount <= 1, L"one intent was committed twice");
    effectCount += static_cast<std::int64_t>(versionCount);
  }
  Expect(_run, effectCount <= 1, L"the amount was recorded twice");
  Expect(_run, _world.ledger.total <= AMOUNT, L"the amount was posted twice");
  Expect(_run, _world.recordEnterCount <= _world.startingCallCount, L"a lookup started the work");
  std::set<Crypto::Hash256> ended; // of every write that the program was told happened or never does
  for (const auto& [callNumber, replies] : _world.toldToCaller)
  {
    std::optional<std::vector<std::uint8_t>> done;
    bool isNever = false;
    for (const AppReply& reply : replies)
    {
      if (reply.values.size() == 16)
      {
        continue; // a watch's
      }
      if (PCode::EffectOf(reply.outcome) == PCode::Effect::Done)
      {
        Expect(_run, !done || *done == reply.values, L"two answers say it happened, with other replies");
        done = reply.values;
      }
      isNever = isNever || IsNever(reply.outcome, reply.detail);
    }
    Expect(_run, !done || !isNever, L"one answer says that it happened and another that it never does");
    _run.wasToldNever = _run.wasToldNever || isNever;
    const auto entry = std::ranges::find_if(askedIntents, [&_world, callNumber](const auto& _asked)
                                            { return _asked.first == Encoding::DeriveIntent(_world.programIntent, callNumber); });
    if (entry == askedIntents.end())
    {
      continue;
    }
    const Crypto::Hash256& intent = entry->first;
    Expect(_run, !done || _world.VersionCount(TALLY, intent) == 1, L"it was said to have happened and it is not there");
    Expect(_run, !isNever || (_world.VersionCount(TALLY, intent) == 0 && !_world.served.contains(intent)),
           L"it was said never to happen and it is there");
    Expect(_run, !isNever || !_world.ledger.posts.contains(Encoding::DeriveIntent(intent, 0)),
           L"it was said never to happen and its post was made");
  }
}

[[nodiscard]] Run RunOnce(const Setting& _setting, std::span<const Fault> _faults)
{
  World world;
  world.tallyApp = _setting.tallyApp;
  world.callerApp = [](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>& _replies)
  { return LookingUpCaller(_replies); };
  world.StartCaller();
  for (const Fault& fault : _faults)
  {
    switch (fault.kind)
    {
    case FaultKind::Crash:
      break;
    case FaultKind::LostReply:
      world.lostLocalReplies.insert(fault.place);
      break;
    case FaultKind::LateCall:
      world.lateLocalSends.insert(fault.place);
      break;
    case FaultKind::LostPostReply:
      world.lostReplies.insert(fault.place);
      break;
    case FaultKind::NoWayForPost:
      world.downSends.insert(fault.place);
      break;
    case FaultKind::LostWrite:
      world.lostWrites.insert(fault.place);
      break;
    case FaultKind::LateWrite:
      world.lateWrites.insert(fault.place);
      break;
    }
  }
  Rig rig(world, ShortSettings());
  rig.instanceWaitNanoseconds = WATCH_WAIT_SECONDS * ONE_SECOND;
  rig.putBackAtCrashNanoseconds = _setting.putBackAtCrashNanoseconds;
  for (const Fault& fault : _faults)
  {
    if (fault.kind == FaultKind::Crash)
    {
      rig.crashSteps.insert(fault.place);
    }
  }
  rig.PassQuietly(2000 * ONE_SECOND);
  Run run{.stepCount = rig.stepCount,
          .callCount = world.localSendCount,
          .postCount = world.sendCount,
          .writeCount = world.writeCount,
          .broken = {}};
  Expect(run, world.instances.empty(), L"an instance was left running");
  const auto record = OpenedRecord(world.kept, RuntimeServiceCore::ActivationRecordName(world.programIntent));
  const auto* const program = record ? std::get_if<RuntimeServiceCore::ActivationRecord>(&*record) : nullptr;
  const bool isEnded = program != nullptr && program->answer.has_value();
  Expect(run, isEnded, L"the program never ended");
  run.isRecorded = isEnded && program->answer->values == std::vector<std::uint8_t>{RECORDED, 0, 0, 0};
  CheckAnswers(run, world);
  run.wasLookedUp = std::ranges::any_of(world.localCalls, [](const Encoding::ServeCall& _call)
                                        { return std::holds_alternative<Encoding::LookUp>(_call.purpose); });

  // Every request the program ever sent arrives once more, after the clock was put back to before all of them ended.
  if (_setting.isRestartLast)
  {
    rig.Crash();
  }
  rig.PutClockBack(rig.WallNanoseconds() - Rig::WALL_START);
  const std::vector<Encoding::ServeCall> copies = world.localCalls;
  for (const Encoding::ServeCall& copy : copies)
  {
    Disregard(rig.Serve(copy, 10 * ONE_SECOND));
    rig.Run(12 * ONE_SECOND);
  }
  rig.PassQuietly(400 * ONE_SECOND);
  CheckAnswers(run, world);
  return run;
}

[[nodiscard]] std::wstring Describe(std::span<const Fault> _faults, const Run& _run)
{
  constexpr std::array<const wchar_t*, 7> NAMES{L" crash before step ", L" lost answer of call ",  L" late call ", L" lost answer of post ",
                                                L" no way for post ",   L" lost answer of write ", L" late write "};
  std::wstring text = _run.broken + L" (faults:";
  for (const Fault& fault : _faults)
  {
    text += NAMES[static_cast<std::size_t>(fault.kind)] + std::to_wstring(fault.place);
  }
  return text + L")";
}

// Every pair is tried where the work sends a write on, which has every kind of fault. The other two scenarios try every
// fault alone and a third of their pairs, unless a build asks for all of them, which is done by hand. Under
// AddressSanitizer each tries fewer.
#if defined(NEURON_LOOK_UP_ALL_PAIRS)
constexpr std::size_t PAIR_STRIDE = 1;
constexpr std::size_t OTHER_PAIR_STRIDE = 1;
#elif defined(__SANITIZE_ADDRESS__)
constexpr std::size_t PAIR_STRIDE = 7;
constexpr std::size_t OTHER_PAIR_STRIDE = 11;
#else
constexpr std::size_t PAIR_STRIDE = 1;
constexpr std::size_t OTHER_PAIR_STRIDE = 3;
#endif

struct Totals
{
  std::uint64_t runCount = 0;
  std::uint64_t recordedCount = 0;
  std::uint64_t neverCount = 0;
  std::uint64_t lookedUpCount = 0;
};

/// Every place a fault can hit in this run, before the late copies come.
[[nodiscard]] std::vector<Fault> PlacesIn(const Run& _run)
{
  std::vector<Fault> faults;
  const auto add = [&faults](FaultKind _kind, std::uint64_t _count)
  {
    for (std::uint64_t place = 1; place <= _count; ++place)
    {
      faults.push_back({.kind = _kind, .place = place});
    }
  };
  add(FaultKind::LostReply, _run.callCount);
  add(FaultKind::LateCall, _run.callCount);
  add(FaultKind::LostPostReply, _run.postCount);
  add(FaultKind::NoWayForPost, _run.postCount);
  add(FaultKind::LostWrite, _run.writeCount);
  add(FaultKind::LateWrite, _run.writeCount);
  add(FaultKind::Crash, _run.stepCount);
  return faults;
}

/// The first fault of a pair hits at a place of the run without faults, and the second at a place of the run with the
/// first alone, however much longer that one made it. So with a stride of 1 these are all the pairs there are, each tried once.
void TryEveryPair(const Setting& _setting)
{
  Totals totals;
  const auto attempt = [&_setting, &totals](std::span<const Fault> _faults)
  {
    Run run = RunOnce(_setting, _faults);
    if (!run.broken.empty())
    {
      Assert::Fail(Describe(_faults, run).c_str());
    }
    ++totals.runCount;
    totals.recordedCount += run.isRecorded ? 1 : 0;
    totals.neverCount += run.wasToldNever ? 1 : 0;
    totals.lookedUpCount += run.wasLookedUp ? 1 : 0;
    return run;
  };
  const Run quiet = attempt({});
  Assert::IsTrue(quiet.isRecorded, L"without a fault the amount is recorded");
  std::set<std::pair<Fault, Fault>> tried;
  for (const Fault& first : PlacesIn(quiet))
  {
    const std::vector<Fault> seconds = PlacesIn(attempt({&first, 1}));
    for (std::size_t index = 0; index < seconds.size(); index += _setting.pairStride)
    {
      const Fault& second = seconds[index];
      if (second != first && tried.insert(std::minmax(first, second)).second)
      {
        const std::array pair{first, second};
        Disregard(attempt(pair));
      }
    }
  }
  Assert::IsTrue(totals.neverCount != 0 && totals.lookedUpCount > totals.neverCount, L"the search meets what it is about");
  Assert::IsTrue(totals.recordedCount * 10 > totals.runCount * 9, L"and the program nearly always gets its amount recorded");
}

} // namespace

TEST_CLASS(LookUpTests)
{
public:
  TEST_METHOD(WhatHappenedIsAnsweredWithItsReply)
  {
    Asked asked;
    const CallerAnswer first = asked.Ask(asked.FirstCall());
    Assert::IsTrue(first.outcome == PCode::Outcome::Done, L"the write is done");
    const CallerAnswer lookedUp = asked.LookUp();
    Assert::IsTrue(lookedUp.outcome == PCode::Outcome::Done && lookedUp.values == first.values, L"the reply, before the end");
    asked.PassTheEnd();
    asked.rig.Crash();
    const CallerAnswer later = asked.LookUp();
    Assert::IsTrue(later.outcome == PCode::Outcome::Done && later.values == first.values, L"and after it, by the next run");
    Assert::IsTrue(asked.world.VersionCount(TALLY) == 1, L"and nothing was done again");
  }

  TEST_METHOD(ItNeverHappensOnlyOnceTheEndAndTheSkewHavePassed)
  {
    Asked asked;
    CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsStillUnknown(answer.outcome, answer.detail), L"before the end a copy may still come");
    asked.PassTheEnd(-15);
    answer = asked.LookUp();
    Assert::IsTrue(IsStillUnknown(answer.outcome, answer.detail), L"and until the skew has passed another clock may be behind");
    Assert::IsFalse(asked.HasRecord(), L"nothing is stored for a question that was not answered");
    asked.PassTheEnd();
    answer = asked.LookUp();
    Assert::IsTrue(IsNever(answer.outcome, answer.detail), L"it did not happen and never will");
    Assert::IsTrue(asked.HasRecord(), L"and that is stored");
  }

  TEST_METHOD(ThatItNeverHappensOutlivesARestartAndAClockThatIsPutBack)
  {
    Asked asked;
    asked.PassTheEnd();
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsNever(answer.outcome, answer.detail), L"it never will");
    // A root key may lower the time floor, and a copy of the request may have been on its way all this time.
    asked.rig.Crash();
    asked.rig.PutClockBack(300 * ONE_SECOND);
    const CallerAnswer late = asked.Ask(asked.FirstCall());
    Assert::IsTrue(IsNever(late.outcome, late.detail), L"the late copy is told the same");
    const CallerAnswer retry =
      asked.Ask(asked.Call(Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = asked.endsAtNanoseconds, .boundTo = EDGE}));
    Assert::IsTrue(IsNever(retry.outcome, retry.detail), L"and so is a retry");
    const CallerAnswer again = asked.LookUp();
    Assert::IsTrue(IsNever(again.outcome, again.detail), L"and a lookup before the end, as the clock now has it");
    Assert::IsTrue(asked.world.started.empty() && asked.world.VersionCount(TALLY) == 0, L"nothing was ever started");
  }

  TEST_METHOD(WithoutARecordTheSameLateCopyWouldBeCarriedOut)
  {
    // The test above rests on the record alone: with it taken away, the same steps start the work.
    Asked asked;
    asked.PassTheEnd();
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsNever(answer.outcome, answer.detail), L"it never will");
    asked.world.kept.erase(RuntimeServiceCore::ActivationRecordName(INTENT));
    asked.rig.Crash();
    asked.rig.PutClockBack(300 * ONE_SECOND);
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::Done, L"the late copy is carried out");
  }

  TEST_METHOD(AnotherReceiverSaysOnlyWhatItHasARecordOf)
  {
    Asked asked;
    asked.PassTheEnd();
    Encoding::ServeCall elsewhere =
      asked.Call(Encoding::LookUp{.intent = INTENT, .endsAtNanoseconds = asked.endsAtNanoseconds, .boundTo = CENTRAL});
    elsewhere.isBoundHere = false;
    const CallerAnswer without = asked.Ask(elsewhere);
    Assert::IsTrue(IsStillUnknown(without.outcome, without.detail) && !asked.HasRecord(), L"without a record it can't tell");
    asked.rig.PutClockBack(100 * ONE_SECOND);
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::Done, L"the write is done");
    Assert::IsTrue(asked.Ask(elsewhere).outcome == PCode::Outcome::Done, L"with one it says what happened");
  }

  TEST_METHOD(ARetryThatWasFirstSentElsewhereIsNotRunWithoutARecord)
  {
    // The heir of a removed device decides its objects, and may lack what that device did.
    Asked asked;
    Encoding::ServeCall retry =
      asked.Call(Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = asked.endsAtNanoseconds, .boundTo = CENTRAL});
    retry.isBoundHere = false;
    Assert::IsTrue(asked.Ask(retry).outcome == PCode::Outcome::NeedsChecking, L"it may have been done there");
    Assert::IsTrue(asked.world.started.empty() && asked.world.VersionCount(TALLY) == 0, L"nothing was started");
    // One that was first sent to the heir itself, and got lost, is run.
    const CallerAnswer own =
      asked.Ask(asked.Call(Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = asked.endsAtNanoseconds, .boundTo = EDGE}));
    Assert::IsTrue(own.outcome == PCode::Outcome::Done, L"nobody else can have done it");
    Assert::IsTrue(asked.Ask(retry).outcome == PCode::Outcome::Done, L"with a record it answers any retry");
  }

  TEST_METHOD(WhatMayHaveBeenForgottenStaysUnknown)
  {
    RuntimeServiceCore::RuntimeSettings settings = ShortSettings();
    {
      const Asked asked(TallyApp, settings);
      settings.forgottenThroughSeconds = asked.endsAtNanoseconds / ONE_SECOND;
    }
    Asked asked(TallyApp, settings);
    asked.PassTheEnd();
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsStillUnknown(answer.outcome, answer.detail) && !asked.HasRecord(), L"it may have been done and forgotten");
  }

  TEST_METHOD(OtherContentsUnderTheIntentAreRefused)
  {
    Asked asked;
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::Done, L"the write is done");
    Encoding::ServeCall other = asked.LookUpCall();
    other.fingerprint = NameOf(11, 9);
    const CallerAnswer answer = asked.Ask(other);
    Assert::IsTrue(answer.outcome == PCode::Outcome::Rejected && answer.values.empty(), L"the reply is for whoever sent the request");
  }

  TEST_METHOD(AnActivationThatSentAWriteOnAndNeverAnsweredStaysUnknown)
  {
    Asked asked(FaultAfterPost);
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::NeedsChecking, L"the post was made and the component faulted");
    asked.PassTheEnd();
    asked.rig.Crash();
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsStillUnknown(answer.outcome, answer.detail), L"part of it happened");
    Assert::IsTrue(asked.world.ledger.total == AMOUNT, L"the ledger has the post");
  }

  TEST_METHOD(AnActivationThatSentNothingAndCommittedNothingNeverHappened)
  {
    Asked asked(FaultBeforePost);
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::NotCommitted, L"the component faulted first");
    asked.PassTheEnd();
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsNever(answer.outcome, answer.detail), L"nothing of it happened");
  }

  TEST_METHOD(ACommitThatMayStillArriveLeavesItUnknown)
  {
    Asked asked(CountOnly);
    asked.world.lateWrites.insert(1);
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::TimedOut, L"the commit got no answer");
    asked.PassTheEnd();
    const CallerAnswer during = asked.LookUp();
    Assert::IsTrue(IsStillUnknown(during.outcome, during.detail) && !asked.HasRecord(), L"the version may still be stored");
    asked.rig.Run(asked.rig.lateNanoseconds);
    Assert::IsTrue(asked.world.VersionCount(TALLY) == 1, L"and it was");
    Assert::IsTrue(asked.LookUp().outcome == PCode::Outcome::Done, L"which a lookup then says");
  }

  TEST_METHOD(ARestartSettlesWhatWasInDoubt)
  {
    Asked asked(CountOnly);
    asked.world.lateWrites.insert(1);
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::TimedOut, L"the commit got no answer");
    asked.PassTheEnd();
    asked.rig.Crash();
    // Every service ended together (ADR-057), and the commit that was still under way with them.
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsNever(answer.outcome, answer.detail), L"it can't arrive any more");
    asked.rig.Run(asked.rig.lateNanoseconds * 2);
    Assert::IsTrue(asked.world.VersionCount(TALLY) == 0, L"and it did not");
  }

  TEST_METHOD(ReceiverThatLostTrackSaysOfNoIntentThatItNeverHappens)
  {
    RuntimeServiceCore::RuntimeSettings settings = ShortSettings();
    settings.unsettledIntentsMax = 0;
    Asked asked(CountOnly, settings);
    asked.world.lateWrites.insert(1);
    Encoding::ServeCall another = asked.FirstCall();
    another.purpose = Encoding::FirstSend{.intent = NameOf(10, 7), .endsAtNanoseconds = asked.endsAtNanoseconds};
    Assert::IsTrue(asked.Ask(another).outcome == PCode::Outcome::TimedOut, L"the commit of another intent got no answer");
    asked.PassTheEnd();
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsStillUnknown(answer.outcome, answer.detail), L"it no longer knows which intents are in doubt");
  }

  TEST_METHOD(NothingIsSaidWhileTheRecordOfItIsInDoubt)
  {
    Asked asked;
    asked.PassTheEnd();
    asked.world.lateWrites.insert(1);
    const CallerAnswer answer = asked.LookUp();
    Assert::IsTrue(IsStillUnknown(answer.outcome, answer.detail) && !asked.HasRecord(), L"it is said only once it is stored");
    asked.rig.PutClockBack(100 * ONE_SECOND);
    const CallerAnswer copy = asked.Ask(asked.FirstCall());
    Assert::IsTrue(copy.outcome == PCode::Outcome::Busy && asked.world.started.empty(), L"and until then nothing is started under it");
    asked.rig.Run(asked.rig.lateNanoseconds);
    Assert::IsTrue(asked.HasRecord(), L"it was stored after all");
    const CallerAnswer later = asked.Ask(asked.FirstCall());
    Assert::IsTrue(IsNever(later.outcome, later.detail), L"and now everyone is told");
  }

  TEST_METHOD(AReplyThisDeviceCanNotOpenIsNoAnswer)
  {
    Asked asked;
    Assert::IsTrue(asked.Ask(asked.FirstCall()).outcome == PCode::Outcome::Done, L"the write is done");
    // As another device's runtime would have sealed it (ADR-073).
    asked.world.served[INTENT].reply[0] ^= 1u;
    asked.PassTheEnd();
    Assert::IsTrue(asked.LookUp().outcome == PCode::Outcome::NeedsChecking, L"it happened, and what was answered can't be read");
    const auto record = OpenedRecord(asked.world.kept, RuntimeServiceCore::ActivationRecordName(INTENT));
    const auto* const activation = record ? std::get_if<RuntimeServiceCore::ActivationRecord>(&*record) : nullptr;
    Assert::IsTrue(activation == nullptr || !activation->answer, L"and it is not said never to happen");
  }
};

TEST_CLASS(LookUpCallerTests)
{
public:
  TEST_METHOD(OnlyAnAnswerAboutTheWriteFreesTheHandle)
  {
    struct Case
    {
      PCode::Outcome answer;
      std::uint32_t detail;
      PCode::Outcome toldOutcome;
      std::uint32_t toldDetail;
    };
    const auto number = [](PCode::Detail _detail) { return static_cast<std::uint32_t>(_detail); };
    const std::uint32_t unknown = number(PCode::Detail::StillUnknown);
    const std::uint32_t never = number(PCode::Detail::NeverHappened);
    const std::uint32_t revoked = number(PCode::Detail::CapabilityRevoked);
    const std::array<Case, 9> cases{{
      {PCode::Outcome::NotCommitted, never, PCode::Outcome::NotCommitted, never},
      // Everything else says something of the question, and the component must not take it for an answer.
      {PCode::Outcome::NotCommitted, 0, PCode::Outcome::NeedsChecking, unknown},
      {PCode::Outcome::Rejected, never, PCode::Outcome::NeedsChecking, unknown},
      {PCode::Outcome::Rejected, revoked, PCode::Outcome::NeedsChecking, revoked},
      {PCode::Outcome::Unreachable, 0, PCode::Outcome::NeedsChecking, unknown},
      {PCode::Outcome::Busy, 0, PCode::Outcome::NeedsChecking, unknown},
      {PCode::Outcome::TimedOut, 0, PCode::Outcome::NeedsChecking, unknown},
      {PCode::Outcome::Conflict, 0, PCode::Outcome::NeedsChecking, unknown},
      {PCode::Outcome::NeedsChecking, unknown, PCode::Outcome::NeedsChecking, unknown},
    }};
    for (const Case& tried : cases)
    {
      const std::vector<AppReply> told = Tell({.outcome = tried.answer, .detail = tried.detail, .values = {}});
      Assert::IsTrue(told.size() == 3 && told[0].outcome == PCode::Outcome::NeedsChecking, L"the post was in doubt and looked up");
      Assert::IsTrue(told[1].outcome == tried.toldOutcome && told[1].detail == tried.toldDetail, L"the component is told what it came to");
      Assert::IsTrue(told[2].outcome == PCode::Outcome::Rejected, L"a write that was looked up is not one to keep");
    }
  }

  TEST_METHOD(WhatTheServicesSayAmongThemselvesIsNotForAComponent)
  {
    struct Case
    {
      std::uint32_t detail;
      std::uint32_t toldDetail;
    };
    constexpr auto OF_NEURONCORE = static_cast<std::uint32_t>(PCode::Detail::CapabilityRevoked);
    constexpr auto OF_THE_SERVICES = static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceWasRemoved);
    constexpr std::uint32_t OF_AN_INTERFACE = PCode::DETAIL_FIRST_OF_AN_INTERFACE;
    const std::array<Case, 6> cases{{
      {OF_NEURONCORE, OF_NEURONCORE},
      {Encoding::SERVICE_DETAIL_FIRST - 1, Encoding::SERVICE_DETAIL_FIRST - 1},
      {Encoding::SERVICE_DETAIL_FIRST, 0},
      {OF_THE_SERVICES, 0},
      {OF_AN_INTERFACE - 1, 0},
      {OF_AN_INTERFACE, OF_AN_INTERFACE},
    }};
    for (const Case& tried : cases)
    {
      const AppReply refused{.outcome = PCode::Outcome::Rejected, .detail = tried.detail, .values = {}};
      const std::vector<AppReply> told = Tell(refused, refused);
      Assert::IsTrue(!told.empty() && told.front().outcome == PCode::Outcome::Rejected, L"the post was refused");
      Assert::AreEqual(tried.toldDetail, told.front().detail);
    }
  }

  TEST_METHOD(ALookupSaysWhatWasSentAndWhen)
  {
    // The first record is on its way for so long that the program has made it anew, with an end of its own.
    World world;
    world.tallyApp = CountOnly;
    world.callerApp = [](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>& _replies)
    { return LookingUpCaller(_replies); };
    world.StartCaller();
    world.lateLocalSends.insert(1);
    Rig rig(world, ShortSettings());
    rig.instanceWaitNanoseconds = WATCH_WAIT_SECONDS * ONE_SECOND;
    rig.PassQuietly(300 * ONE_SECOND);
    std::vector<Encoding::FirstSend> firsts;
    std::size_t askedCount = 0;
    for (const Encoding::ServeCall& call : world.localCalls)
    {
      if (const auto* first = std::get_if<Encoding::FirstSend>(&call.purpose))
      {
        firsts.push_back(*first);
      }
      else if (const auto* retry = std::get_if<Encoding::Retry>(&call.purpose))
      {
        Assert::IsTrue(retry->intent == firsts.back().intent && retry->endsAtNanoseconds == firsts.back().endsAtNanoseconds,
                       L"a retry has the end of the first send");
      }
      else if (const auto* lookUp = std::get_if<Encoding::LookUp>(&call.purpose))
      {
        Assert::IsTrue(lookUp->intent == firsts.back().intent && lookUp->endsAtNanoseconds == firsts.back().endsAtNanoseconds &&
                         lookUp->boundTo == EDGE,
                       L"and so has a lookup, which names the receiver too");
        ++askedCount;
      }
    }
    Assert::IsTrue(askedCount != 0 && firsts.size() == 2, L"it was looked up, and made anew");
    Assert::IsTrue(firsts[1].endsAtNanoseconds > firsts[0].endsAtNanoseconds + END_SECONDS * ONE_SECOND,
                   L"and the new write's end is counted from when it was sent");
    Assert::IsTrue(world.VersionCount(TALLY) == 1, L"the late copy of the first was not carried out");
  }

  TEST_METHOD(WhatAComponentWasToldStandsInTheNextRun)
  {
    // The first post finds no way and the component posts again, which is a new write. Then the installation ends. The
    // next run must not send the first post after all.
    World world;
    world.tallyApp = [](std::uint32_t, std::uint32_t, std::span<const std::uint8_t> _values,
                        const std::vector<AppReply>& _replies) -> AppStep
    {
      if (_replies.empty() || (_replies.size() == 1 && _replies[0].outcome == PCode::Outcome::Unreachable))
      {
        return AppCall{.handle = LEDGER_HANDLE, .operation = 0, .values = {_values.begin(), _values.end()}, .isSplittable = true};
      }
      return AppReturn{.outcome = _replies.back().outcome, .values = _replies.back().values};
    };
    world.downSends.insert(1);
    world.lostReplies.insert(2);
    Rig rig(world);
    const Settled settled = CallUntilSettled(rig, TALLY, TALLY_INTERFACE, INTENT, Bytes64(static_cast<std::uint64_t>(AMOUNT)));
    Assert::IsTrue(settled.answer && settled.answer->outcome == PCode::Outcome::Done, L"the second run is told what the ledger answered");
    Assert::AreEqual(AMOUNT, world.ledger.total, L"and the amount is posted once");
  }

private:
  /// What a component is told that posts, asks what became of it, and then tries to keep it, where the ledger answers the
  /// question with this, and the post with *needs checking* unless another answer is given.
  [[nodiscard]] static std::vector<AppReply>
  Tell(const AppReply& _answer, const AppReply& _toPost = {.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .values = {}})
  {
    World world;
    std::vector<AppReply> told;
    world.tallyApp = [&told](std::uint32_t, std::uint32_t, std::span<const std::uint8_t> _values,
                             const std::vector<AppReply>& _replies) -> AppStep
    {
      told = _replies;
      if (_replies.size() < 2)
      {
        return AppCall{.handle = LEDGER_HANDLE,
                       .operation = 0,
                       .values = {_values.begin(), _values.end()},
                       .isSplittable = true,
                       .attempt = _replies.empty() ? PCode::CallAttempt::First : PCode::CallAttempt::LookUp};
      }
      if (_replies.size() == 2)
      {
        return AppCall{.handle = KEEPER_HANDLE, .operation = 0, .values = std::vector<std::uint8_t>(16), .isSplittable = false};
      }
      return AppReturn{.outcome = PCode::Outcome::NeedsChecking, .values = {}};
    };
    world.sendAnswers[1] = _toPost;
    world.sendAnswers[2] = _answer;
    Rig rig(world);
    Disregard(rig.Serve(CallFor(TALLY, TALLY_INTERFACE, RECORD,
                                Encoding::FirstSend{.intent = INTENT, .endsAtNanoseconds = rig.WallNanoseconds() + 3600 * ONE_SECOND},
                                Bytes64(static_cast<std::uint64_t>(AMOUNT))),
                        10 * ONE_SECOND));
    rig.Run(12 * ONE_SECOND);
    Assert::IsTrue(world.ledger.posts.empty(), L"the ledger is asked and does nothing");
    return told;
  }
};

TEST_CLASS(LookUpSearchTests)
{
public:
  TEST_METHOD(ALookupNeverContradictsWhatHappenedUnderAnyTwoFaults)
  {
    TryEveryPair({.tallyApp = CountOnly, .pairStride = OTHER_PAIR_STRIDE});
  }

  TEST_METHOD(NorWhereTheWorkSendsAWriteOn)
  {
    TryEveryPair({.tallyApp = TallyApp, .isRestartLast = true, .pairStride = PAIR_STRIDE});
  }

  TEST_METHOD(NorWhereTheClockIsPutBackAtEveryRestart)
  {
    TryEveryPair(
      {.tallyApp = CountOnly, .isRestartLast = true, .putBackAtCrashNanoseconds = 90 * ONE_SECOND, .pairStride = OTHER_PAIR_STRIDE});
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
