// Tests/RuntimeServiceCoreTests/ServedCallTests.cpp
//
// One call at a time, with nothing going wrong that the test did not ask for: what a served call commits, what it
// answers, and what a second arrival of the same intent gets.
#include "pch.h"

#include "Ipc/Frame.h"
#include "RuntimeServiceCore/RuntimeRecords.h"
#include "Tests/RuntimeServiceCoreTests/Scenario.h"

#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

[[nodiscard]] Encoding::CallPurpose First(const Rig& _rig, const Crypto::Hash256& _intent = INTENT)
{
  return Encoding::FirstSend{.intent = _intent, .endsAtNanoseconds = _rig.WallNanoseconds() + 3600 * ONE_SECOND};
}

[[nodiscard]] CallerAnswer Ask(Rig& _rig, const Encoding::ServeCall& _call, std::uint64_t _waitNanoseconds = 10 * ONE_SECOND)
{
  const std::uint64_t call = _rig.Serve(_call, _waitNanoseconds);
  _rig.Run(20 * ONE_SECOND);
  const CallerAnswer* answer = _rig.AnswerOf(call);
  Assert::IsTrue(answer != nullptr, L"every call is answered by its deadline");
  return *answer;
}

} // namespace

TEST_CLASS(ServedCallTests)
{
public:
  TEST_METHOD(AWriteIsCommittedOnceWithItsAnswer)
  {
    World world;
    world.tallyApp = TallyApp;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done && !answer.isWorkOwed, L"the write is done");
    Assert::IsTrue(Number64(answer.values) == 5, L"the answer is the ledger's total");
    Assert::IsTrue(world.VersionCount(TALLY) == 1 && world.VersionCount(TALLY, INTENT) == 1, L"one version, under the intent");
    Assert::IsTrue(world.CounterValue(TALLY) == 5, L"the counter holds the amount");
    Assert::IsTrue(world.served.contains(INTENT), L"the intent's record is stored with the version");
    Assert::IsTrue(world.ledger.posts.size() == 1 && world.ledger.total == 5, L"the ledger was posted to once");
    Assert::IsTrue(world.ledger.posts.contains(Encoding::DeriveIntent(INTENT, 0)), L"under the intent derived for the first call out");
    Assert::IsTrue(world.instances.empty(), L"the instance is ended");
  }

  TEST_METHOD(TheStartIsStoredBeforeTheFirstCallOut)
  {
    World world;
    bool wasStored = false;
    world.tallyApp = [&world, &wasStored](std::uint32_t _exportIndex, std::uint32_t _operation, std::span<const std::uint8_t> _values,
                                          const std::vector<AppReply>& _replies)
    {
      if (_replies.size() == 1)
      {
        // The ledger has answered, so the call was sent: the record of the start and of the send is there.
        const auto record = OpenedRecord(world.kept, RuntimeServiceCore::ActivationRecordName(INTENT));
        const auto* activation = record ? std::get_if<RuntimeServiceCore::ActivationRecord>(&*record) : nullptr;
        wasStored = activation != nullptr && activation->sent.size() == 1 && activation->sent[0].receiver == CENTRAL;
      }
      return TallyApp(_exportIndex, _operation, _values, _replies);
    };
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done, L"the write is done");
    Assert::IsTrue(wasStored, L"the activation's record named the receiver before the ledger answered");
  }

  TEST_METHOD(TheStartIsStoredBeforeACallOutThatOnlyReads)
  {
    World world;
    bool wasStored = false;
    world.tallyApp =
      [&world, &wasStored](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>& _replies)
    {
      if (_replies.empty())
      {
        return AppStep{AppCall{.handle = LEDGER_HANDLE, .operation = READ, .values = {}, .isSplittable = true}};
      }
      // Nothing was sent that the broker would have stored the record with, so the runtime stored it itself.
      wasStored = world.kept.contains(RuntimeServiceCore::ActivationRecordName(INTENT));
      return AppStep{AppReturn{.outcome = _replies[0].outcome, .values = _replies[0].values}};
    };
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done && Number64(answer.values) == 0, L"the ledger's total was read");
    Assert::IsTrue(wasStored, L"where the activation started was stored before its first call out");
    Assert::IsTrue(world.ledger.posts.empty() && world.VersionCount(TALLY) == 0, L"and a read wrote nothing");
  }

  TEST_METHOD(ASecondArrivalIsAnsweredFromTheRecord)
  {
    World world;
    world.tallyApp = TallyApp;
    Rig rig(world);
    const Encoding::ServeCall call = CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5));
    const CallerAnswer first = Ask(rig, call);
    Encoding::ServeCall again = call;
    again.purpose = Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = rig.WallNanoseconds() + 3600 * ONE_SECOND, .boundTo = EDGE};
    const CallerAnswer second = Ask(rig, again);
    const CallerAnswer third = Ask(rig, call);
    Assert::IsTrue(second.outcome == PCode::Outcome::Done && second.values == first.values, L"a marked retry gets the first answer");
    Assert::IsTrue(third.outcome == PCode::Outcome::Done && third.values == first.values, L"and so does an unmarked duplicate");
    Assert::IsTrue(world.VersionCount(TALLY) == 1 && world.ledger.total == 5, L"and nothing is done a second time");
  }

  TEST_METHOD(OtherContentsUnderAKnownIntentAreRejected)
  {
    World world;
    world.tallyApp = TallyApp;
    Rig rig(world);
    (void)Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    const CallerAnswer other = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(6)));
    Assert::IsTrue(other.outcome == PCode::Outcome::Rejected && other.detail == static_cast<std::uint32_t>(PCode::Detail::RetryDiffers),
                   L"the same intent with other contents is rejected");
    Assert::IsTrue(world.CounterValue(TALLY) == 5 && world.ledger.total == 5, L"and changes nothing");
  }

  TEST_METHOD(AReadEntersNoOperationThatWrites)
  {
    World world;
    world.tallyApp = TallyApp;
    Rig rig(world);
    const CallerAnswer write = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, Encoding::ReadPurpose{}, Bytes64(5)));
    Assert::IsTrue(write.outcome == PCode::Outcome::Rejected, L"a call that says it is a read does not enter a write");
    Assert::IsTrue(world.VersionCount(TALLY) == 0 && world.ledger.posts.empty(), L"and nothing was done");
    (void)Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    (void)Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig, NameOf(10, 2)), Bytes64(7)));
    (void)Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig, NameOf(10, 3)), Bytes64(30)));
    const CallerAnswer read = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, READ, Encoding::ReadPurpose{}, {}));
    Assert::IsTrue(read.outcome == PCode::Outcome::Done && Number64(read.values) == 42, L"a read sees the sum of every version");
    Assert::IsTrue(world.VersionCount(TALLY) == 3, L"and writes none");
  }

  TEST_METHOD(ACallWithoutADeadlineIsNotEntered)
  {
    World world;
    world.tallyApp = TallyApp;
    Rig rig(world);
    const std::uint64_t call =
      rig.Serve(CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)), Ipc::NO_DEADLINE - rig.NowNanoseconds());
    rig.Run(ONE_SECOND);
    const CallerAnswer* answer = rig.AnswerOf(call);
    Assert::IsTrue(answer != nullptr && answer->outcome == PCode::Outcome::Rejected, L"no deadline, no activation");
    Assert::IsTrue(world.instances.empty() && world.kept.empty(), L"and nothing was started for it");
  }

  TEST_METHOD(AFaultBeforeAnyWriteWasSentIsNotCommitted)
  {
    World world;
    world.tallyApp = FaultBeforePost;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::NotCommitted && answer.detail == static_cast<std::uint32_t>(PCode::Detail::Faulted),
                   L"a faulted activation that sent no write is answered not committed");
    Assert::IsTrue(world.VersionCount(TALLY) == 0, L"what it staged is dropped");
  }

  TEST_METHOD(AFaultAfterAWriteWasSentNeedsChecking)
  {
    World world;
    world.tallyApp = FaultAfterPost;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::NeedsChecking && answer.detail == static_cast<std::uint32_t>(PCode::Detail::Faulted),
                   L"a faulted activation that sent a write is answered needs checking");
    Assert::IsTrue(world.VersionCount(TALLY) == 0 && world.ledger.total == 5, L"its own write is dropped, and the ledger's stands");
    // The caller asks again: the activation runs from the same start, sends the same post marked, and faults again.
    Encoding::ServeCall again = CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5));
    again.purpose = Encoding::Retry{.intent = INTENT, .endsAtNanoseconds = rig.WallNanoseconds() + 3600 * ONE_SECOND, .boundTo = EDGE};
    const CallerAnswer second = Ask(rig, again);
    Assert::IsTrue(second.outcome == PCode::Outcome::NeedsChecking, L"and is told the same again");
    Assert::IsTrue(world.ledger.total == 5 && world.ledger.posts.size() == 1, L"while the ledger is posted to once");
  }

  TEST_METHOD(AnUnreachableWriteIsKeptAndSentOnce)
  {
    World world;
    world.tallyApp = TallyApp;
    world.isLinkUp = false;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done && answer.isWorkOwed, L"done, with work owed");
    Assert::IsTrue(world.CounterValue(TALLY) == 5 && world.ledger.posts.empty(), L"the object's own write stands and the post waits");
    const Crypto::Hash256 keptName = RuntimeServiceCore::KeptIntentName(Encoding::DeriveIntent(INTENT, 0));
    Assert::IsTrue(world.kept.contains(keptName), L"the kept intent is stored with the version");
    rig.Run(300 * ONE_SECOND);
    Assert::IsTrue(world.ledger.posts.empty() && world.kept.contains(keptName), L"it stays kept while the machine is away");
    world.isLinkUp = true;
    rig.Run(300 * ONE_SECOND);
    Assert::IsTrue(world.ledger.posts.size() == 1 && world.ledger.total == 5, L"it is sent once the way is open");
    Assert::IsTrue(world.ledger.posts.contains(Encoding::DeriveIntent(INTENT, 0)), L"under the ID it was first asked under");
    Assert::IsTrue(world.CounterValue(TALLY) == 5 + RESOLVED_MARK && world.VersionCount(TALLY) == 2, L"and the object is told once");
    Assert::IsTrue(!world.kept.contains(keptName), L"after which the record is forgotten");
    rig.Run(300 * ONE_SECOND);
    Assert::IsTrue(world.ledger.total == 5 && world.VersionCount(TALLY) == 2, L"and nothing more happens");
  }

  TEST_METHOD(WhereNoHostFitsNothingIsSentAndTheKeptWriteWaits)
  {
    World world;
    world.tallyApp = TallyApp;
    world.isLinkUp = false;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done && answer.isWorkOwed, L"done, with work owed");
    world.placementRulesAllOut = true;
    world.isLinkUp = true;
    const std::uint64_t sendCount = world.sendCount;
    rig.Run(300 * ONE_SECOND);
    Assert::IsTrue(world.sendCount == sendCount && world.ledger.posts.empty(),
                   L"the hosting set's own order does not stand in for a refusal");
    world.placementRulesAllOut = false;
    rig.Run(300 * ONE_SECOND);
    Assert::IsTrue(world.ledger.posts.size() == 1 && world.ledger.total == 5, L"it is sent once a host fits again");
  }

  TEST_METHOD(ACallThatNoHostFitsIsRejected)
  {
    World world;
    world.tallyApp = [](std::uint32_t, std::uint32_t, std::span<const std::uint8_t>, const std::vector<AppReply>& _replies)
    {
      return _replies.empty() ? AppStep{AppCall{.handle = LEDGER_HANDLE, .operation = RECORD, .values = Bytes64(5), .isSplittable = true}}
                              : AppStep{AppReturn{.outcome = _replies[0].outcome, .values = {}}};
    };
    world.placementRulesAllOut = true;
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Rejected, L"the app is told that the call was rejected");
    Assert::IsTrue(world.sendCount == 0 && world.ledger.posts.empty(), L"and nothing was sent");
  }

  TEST_METHOD(PlacementIsToldWhetherTheTaskIsSensitive)
  {
    using Encoding::Fact;
    using Encoding::TaskSensitivity;
    for (const auto& [said, asked] : {std::pair{TaskSensitivity::Unknown, Fact::Unknown},
                                      std::pair{TaskSensitivity::NotSensitive, Fact::No}, std::pair{TaskSensitivity::Sensitive, Fact::Yes}})
    {
      World world;
      world.tallyApp = TallyApp;
      world.sensitivity = said;
      world.isLinkUp = false; // so that the write is kept, and its hosts are ranked again
      Rig rig(world);
      (void)Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
      rig.Run(300 * ONE_SECOND);
      Assert::IsTrue(world.askedRankings.size() >= 2, L"both a call and a kept write are ranked");
      for (const Encoding::RankHosts& ranking : world.askedRankings)
      {
        const Encoding::WorkNeeds& needs = ranking.needs;
        Assert::IsTrue(needs.isSensitive == asked && needs.isRegionLimited == Fact::No);
      }
    }
  }

  TEST_METHOD(AKeptIntentSurvivesARestart)
  {
    World world;
    world.tallyApp = TallyApp;
    world.isLinkUp = false;
    Rig rig(world);
    (void)Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    rig.Crash();
    rig.Run(60 * ONE_SECOND);
    world.isLinkUp = true;
    rig.Crash();
    rig.Run(300 * ONE_SECOND);
    Assert::IsTrue(world.ledger.posts.size() == 1 && world.ledger.total == 5, L"a runtime that starts reads it back and sends it");
    Assert::IsTrue(world.CounterValue(TALLY) == 5 + RESOLVED_MARK, L"and the object is told once");
  }

  TEST_METHOD(AWriteWhoseAnswerWasLostIsKeptAndRetriedMarked)
  {
    World world;
    world.tallyApp = TallyApp;
    world.lostReplies = {1};
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Done && answer.isWorkOwed, L"done, with work owed");
    Assert::IsTrue(world.ledger.total == 5, L"the post had arrived");
    rig.Run(300 * ONE_SECOND);
    Assert::IsTrue(world.ledger.total == 5 && world.ledger.posts.size() == 1, L"and the retry did not post it again");
    Assert::IsTrue(world.ledger.firstSends.size() == 1 && world.sendCount == 2, L"it was sent again once, marked");
    Assert::IsTrue(world.CounterValue(TALLY) == 5 + RESOLVED_MARK, L"and the object is told once");
  }

  TEST_METHOD(AKeptWriteWhoseRetryIsTurnedAwayIsAskedForAgain)
  {
    // The first attempt arrived, or did not, and its answer was lost. The retry is refused for a reason that says nothing
    // of the write, as this machine's own broker does while it makes a new working key after a lift.
    for (const bool hasArrived : {false, true})
    {
      for (const PCode::Detail detail :
           {PCode::Detail::CapabilityInvalid, PCode::Detail::CapabilityExpired, PCode::Detail::CapabilityRevoked})
      {
        World world;
        world.tallyApp = TallyApp;
        if (hasArrived)
        {
          world.lostReplies = {1};
        }
        else
        {
          world.sendAnswers[1] = {.outcome = PCode::Outcome::TimedOut, .detail = 0, .values = {}};
        }
        world.sendAnswers[2] = {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(detail), .values = {}};
        Rig rig(world);
        const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
        Assert::IsTrue(answer.outcome == PCode::Outcome::Done && answer.isWorkOwed, L"done, with work owed");
        rig.Run(300 * ONE_SECOND);
        Assert::IsTrue(world.sendCount == 3, L"it was asked for once more after the refusal, and not again after the answer");
        Assert::IsTrue(world.ledger.total == 5 && world.ledger.posts.size() == 1, L"the ledger is posted to once");
        Assert::IsTrue(world.CounterValue(TALLY) == 5 + RESOLVED_MARK, L"and the object is told once");
      }
    }
  }

  TEST_METHOD(AValueIsWrittenWhereThisDeviceDecides)
  {
    World world;
    world.vaultApp = VaultApp;
    Rig rig(world);
    const std::vector<std::uint8_t> first{3, 0, 0, 0, 'a', 'b', 'c'};
    const std::vector<std::uint8_t> second{2, 0, 0, 0, 'x', 'y'};
    Assert::IsTrue(Ask(rig, CallFor(VAULT, VAULT_INTERFACE, RECORD, First(rig), first)).outcome == PCode::Outcome::Done, L"written");
    Assert::IsTrue(Ask(rig, CallFor(VAULT, VAULT_INTERFACE, RECORD, First(rig, NameOf(10, 2)), second)).outcome == PCode::Outcome::Done,
                   L"written again");
    const CallerAnswer read = Ask(rig, CallFor(VAULT, VAULT_INTERFACE, READ, Encoding::ReadPurpose{}, {}));
    Assert::IsTrue(read.outcome == PCode::Outcome::Done && read.values == second, L"a read sees the last version");
  }

  TEST_METHOD(AConflictIsAnsweredAsOne)
  {
    World world;
    world.vaultApp = VaultApp;
    world.conflicts = {1};
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(VAULT, VAULT_INTERFACE, RECORD, First(rig), {1, 0, 0, 0, 'a'}));
    Assert::IsTrue(answer.outcome == PCode::Outcome::Conflict, L"the heads moved, and nothing was sent on");
    Assert::IsTrue(world.VersionCount(VAULT) == 0 && !world.served.contains(INTENT), L"so nothing is committed");
  }

  TEST_METHOD(AConflictAfterAWriteWasSentNeedsChecking)
  {
    World world;
    world.tallyApp = TallyApp;
    world.conflicts = {1};
    Rig rig(world);
    const CallerAnswer answer = Ask(rig, CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig), Bytes64(5)));
    Assert::IsTrue(answer.outcome == PCode::Outcome::NeedsChecking, L"the ledger was posted to, so conflict would misstate it");
    Assert::IsTrue(world.VersionCount(TALLY) == 0 && world.ledger.total == 5, L"the object's own write is not there");
  }

  TEST_METHOD(CallsForOneObjectAreServedOneAtATime)
  {
    World world;
    std::uint32_t entered = 0;
    std::uint32_t enteredMax = 0;
    world.tallyApp = [&entered, &enteredMax](std::uint32_t _exportIndex, std::uint32_t _operation, std::span<const std::uint8_t> _values,
                                             const std::vector<AppReply>& _replies)
    {
      const AppStep step = TallyApp(_exportIndex, _operation, _values, _replies);
      entered += _replies.empty() ? 1 : 0;
      enteredMax = std::max(enteredMax, entered);
      entered -= std::holds_alternative<AppReturn>(step) ? 1 : 0;
      return step;
    };
    RuntimeServiceCore::RuntimeSettings settings;
    settings.waitingCallsMax = 2;
    Rig rig(world, settings);
    std::vector<std::uint64_t> calls;
    for (std::uint8_t index = 1; index <= 4; ++index)
    {
      calls.push_back(rig.Serve(CallFor(TALLY, TALLY_INTERFACE, RECORD, First(rig, NameOf(10, index)), Bytes64(index)), 10 * ONE_SECOND));
    }
    rig.Run(20 * ONE_SECOND);
    Assert::IsTrue(enteredMax == 1, L"no two activations of one object run together");
    for (std::size_t index = 0; index < 3; ++index)
    {
      const CallerAnswer* answer = rig.AnswerOf(calls[index]);
      Assert::IsTrue(answer != nullptr && answer->outcome == PCode::Outcome::Done, L"the one running and the two waiting are served");
    }
    const CallerAnswer* turnedAway = rig.AnswerOf(calls[3]);
    Assert::IsTrue(turnedAway != nullptr && turnedAway->outcome == PCode::Outcome::Busy, L"one more than may wait is busy");
    Assert::IsTrue(world.CounterValue(TALLY) == 6 && world.ledger.total == 6, L"and did nothing");
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
