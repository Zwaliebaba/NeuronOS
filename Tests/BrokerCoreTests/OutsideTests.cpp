// Tests/BrokerCoreTests/OutsideTests.cpp
//
// Machines that are not yours, over a session: what they compute and what became of an effect there (ADR-092, ADR-093).
// The machine is a mock, which a test tells to fail or to lie.
#include "pch.h"
#include "Encoding/TaskRegions.h"
#include "Tests/BrokerCoreTests/Abroad.h"

#include <array>
#include <random>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::EvidencePolicy;
using Encoding::LookUpPromise;
using Encoding::ServiceDetail;
using OutsideMock::Lie;
using OutsideMock::Mishap;
using PCode::Outcome;

constexpr std::uint32_t NEVER = static_cast<std::uint32_t>(PCode::Detail::NeverHappened);
constexpr std::uint32_t STILL_UNKNOWN = static_cast<std::uint32_t>(PCode::Detail::StillUnknown);

template <class Answer>
void Expect(Outcome _outcome, std::uint32_t _detail, const Answer& _answer, const std::wstring& _what = L"an answer")
{
  Assert::AreEqual(static_cast<std::uint32_t>(_outcome), static_cast<std::uint32_t>(_answer.outcome), _what.c_str());
  Assert::AreEqual(_detail, _answer.detail, _what.c_str());
}

[[nodiscard]] Bytes ValuesOf(const Encoding::RuntimeToBrokerAnswer& _answer)
{
  return ResultOf<Encoding::CallAnswered>(_answer).values;
}

/// Nothing of a result goes on beside a refusal (AGENTS.md R22).
void ExpectNoResult(const Encoding::RuntimeToBrokerAnswer& _answer)
{
  Assert::IsFalse(_answer.results.has_value(), L"a result went on beside a refusal");
}

[[nodiscard]] std::wstring Named(std::string_view _what, std::size_t _number)
{
  return std::wstring(_what.begin(), _what.end()) + L" " + std::to_wstring(_number);
}

/// Compute that has been let have everything of the task.
struct Computing
{
  explicit Computing(const Travellers& _travellers, std::initializer_list<std::size_t> _devices = {CENTER})
    : abroad(_travellers, _devices)
  {
    abroad.MakeItCompute();
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    Mock().hosts[job.model] = [](const OutsideMock::ConfinedCall& _call)
    { return OutsideMock::ConfinedAnswer{.outcome = Outcome::Done, .detail = 0, .values = {_call.values.begin(), _call.values.end()}}; };
  }

  [[nodiscard]] OutsideMock::MockMachine& Mock()
  {
    return Held(abroad.mock);
  }

  Job job;
  Abroad abroad;
};

} // namespace

TEST_CLASS(OutsideTests)
{
public:
  // ── A result ──

  TEST_METHOD(AResultComesBackAsThePolicyAsks)
  {
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;

    abroad.policy = EvidencePolicy::Signed;
    auto answer = abroad.Run(computing.job, ADD, Numbers({40, 2}));
    Expect(Outcome::Done, 0, answer);
    Assert::IsTrue(ValuesOf(answer) == Numbers({42}));
    Assert::IsTrue(abroad.machine.At(0).checked.empty(), L"a signed answer was checked by running again");

    abroad.policy = EvidencePolicy::Yours;
    answer = abroad.Run(computing.job, ADD, Numbers({40, 3}));
    Expect(Outcome::Done, 0, answer);
    Assert::IsTrue(ValuesOf(answer) == Numbers({43}));
    Assert::AreEqual(std::size_t{1}, abroad.machine.At(0).checked.size());

    // Nothing meets this one, so nothing leaves for it.
    const std::size_t received = computing.Mock().Received().size();
    abroad.policy = EvidencePolicy::Attested;
    answer = abroad.Run(computing.job, ADD, Numbers({40, 4}));
    Expect(Outcome::NotTrusted, DetailOf(ServiceDetail::EvidenceFails), answer);
    ExpectNoResult(answer);
    Assert::AreEqual(received, computing.Mock().Received().size());
    Assert::IsFalse(abroad.machine.around.isBroken);
  }

  /// An outcome of the component's own is a result like any other, its detail included.
  TEST_METHOD(AnOutcomeOfTheComponentsIsCheckedToo)
  {
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Yours;

    Expect(Outcome::Rejected, 300, abroad.Run(computing.job, TELL, Numbers({PCode::MakeResultWord(Outcome::Rejected, 300)})));
    Expect(Outcome::Done, 301, abroad.Run(computing.job, TELL, Numbers({PCode::MakeResultWord(Outcome::Done, 301)})));
    Assert::AreEqual(std::size_t{2}, abroad.machine.At(0).checked.size());

    // The machine says the component did it, and the component says that it did not.
    computing.Mock().lie = Lie::FalseOutcome;
    const auto answer = abroad.Run(computing.job, TELL, Numbers({PCode::MakeResultWord(Outcome::Rejected, 300)}));
    Expect(Outcome::NotTrusted, DetailOf(ServiceDetail::ResultDiffers), answer);
    ExpectNoResult(answer);
  }

  TEST_METHOD(ALieAboutAResultIsRefusedWhereItCanBe)
  {
    struct Told
    {
      Lie lie;
      Outcome whenSigned;
      std::uint32_t detailWhenSigned;
      Outcome whenYours;
      std::uint32_t detailWhenYours;
    };
    const std::uint32_t fails = DetailOf(ServiceDetail::EvidenceFails);
    const std::uint32_t differs = DetailOf(ServiceDetail::ResultDiffers);
    const std::array lies{
      Told{Lie::BrokenSignature, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::AnotherKey, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::AnotherName, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::OldStatement, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::AnotherRegion, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::AnotherComponent, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::NoComponent, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::UnaskedAnswer, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      Told{Lie::Gibberish, Outcome::NotTrusted, fails, Outcome::NotTrusted, fails},
      // What it signs and made up, only running it again shows.
      Told{Lie::FalseResult, Outcome::Done, 0, Outcome::NotTrusted, differs},
      Told{Lie::FalseOutcome, Outcome::Rejected, 0, Outcome::NotTrusted, differs},
      // It can't say what only NeuronCore says.
      Told{Lie::NotAnOutcomeOfIts, Outcome::TimedOut, 0, Outcome::NotTrusted, differs},
      Told{Lie::NeuronCoresDetail, Outcome::Done, 0, Outcome::Done, 0},
      // Data that was sent spends nothing, whatever it says.
      Told{Lie::SpentMoreThanAllowed, Outcome::Done, 0, Outcome::Done, 0},
    };
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Yours;
    Expect(Outcome::Done, 0, abroad.Run(computing.job, ADD, Numbers({1, 1}))); // for the old statement
    for (std::size_t index = 0; index != lies.size(); ++index)
    {
      const Told& told = lies[index];
      computing.Mock().lie = told.lie;
      abroad.policy = EvidencePolicy::Signed;
      auto answer = abroad.Run(computing.job, ADD, Numbers({2, 3}));
      Expect(told.whenSigned, told.detailWhenSigned, answer, Named("signed, lie", index));
      Assert::AreEqual(told.whenSigned == Outcome::Done, answer.results.has_value());
      abroad.policy = EvidencePolicy::Yours;
      answer = abroad.Run(computing.job, ADD, Numbers({2, 4}));
      Expect(told.whenYours, told.detailWhenYours, answer, Named("yours, lie", index));
      Assert::AreEqual(told.whenYours == Outcome::Done, answer.results.has_value());
    }
    Assert::IsFalse(abroad.machine.around.isBroken);
  }

  /// What the machine answered the component itself comes back marked, and only where the caller let it answer.
  TEST_METHOD(ARecordedAnswerIsTheMachinesWord)
  {
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Yours;

    auto answer = abroad.Run(computing.job, ASK, Numbers({7}), {computing.job.model});
    Expect(Outcome::Done, DetailOf(PCode::Detail::RestsOnItsWord), answer);
    Assert::IsTrue(ValuesOf(answer) == Numbers({7}));
    // The run that checked it was answered from the record.
    Assert::AreEqual(std::size_t{1}, abroad.machine.At(0).checked.back().answers.size());
    Assert::IsTrue(abroad.machine.At(0).checked.back().answers.front().interfaceHash == computing.job.model);

    abroad.policy = EvidencePolicy::Signed;
    Expect(Outcome::Done, DetailOf(PCode::Detail::RestsOnItsWord), abroad.Run(computing.job, ASK, Numbers({7}), {computing.job.model}));

    // It was not to answer, and an honest machine says that it could not run it.
    abroad.policy = EvidencePolicy::Yours;
    Expect(Outcome::Rejected, 0, abroad.Run(computing.job, ASK, Numbers({7})));

    // It hides that it answered, or says it answered something else. Neither gives the result again.
    for (const Lie lie : {Lie::HiddenAnswers, Lie::FalseAnswers})
    {
      computing.Mock().lie = lie;
      answer = abroad.Run(computing.job, ASK, Numbers({7}), {computing.job.model});
      Expect(Outcome::NotTrusted, DetailOf(ServiceDetail::ResultDiffers), answer);
      ExpectNoResult(answer);
    }
    // An answer that the component never asked for.
    computing.Mock().lie = Lie::None;
    computing.Mock().hosts.clear();
    computing.Mock().lie = Lie::UnaskedAnswer;
    Expect(Outcome::NotTrusted, DetailOf(ServiceDetail::EvidenceFails),
           abroad.Run(computing.job, ADD, Numbers({1, 2}), {computing.job.model}));
  }

  TEST_METHOD(AResultThatCouldNotBeCheckedGoesNowhere)
  {
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Yours;
    // The runtime has no room, or answers another question.
    const std::array<std::function<Encoding::BrokerToRuntimeAnswer(const Encoding::CheckResult&)>, 3> refusals{
      [](const Encoding::CheckResult&) { return Encoding::BrokerToRuntimeAnswer{.outcome = Outcome::Busy, .detail = 0, .results = {}}; },
      [](const Encoding::CheckResult&)
      { return Encoding::BrokerToRuntimeAnswer{.outcome = Outcome::Done, .detail = 0, .results = Encoding::ViewTaken{}}; },
      [](const Encoding::CheckResult&)
      { return Encoding::BrokerToRuntimeAnswer{.outcome = Outcome::Done, .detail = 0, .results = Encoding::CallServed{}}; }};
    for (const auto& refusal : refusals)
    {
      abroad.machine.At(0).check = refusal;
      const auto answer = abroad.Run(computing.job, ADD, Numbers({1, 2}));
      Expect(Outcome::NotTrusted, DetailOf(ServiceDetail::EvidenceFails), answer);
      ExpectNoResult(answer);
    }
  }

  /// The order says the component's shape, and the runtime gets it with the result, since it takes no component apart.
  TEST_METHOD(AComponentThatIsNotOfItsShapeGivesNoResult)
  {
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Yours;
    Expect(Outcome::Done, 0, abroad.Run(computing.job, ADD, Numbers({1, 2})));
    Job lying = computing.job;
    lying.shape.memoryBytes *= 2;
    auto answer = abroad.Run(lying, ADD, Numbers({1, 2}));
    Expect(Outcome::NotTrusted, DetailOf(ServiceDetail::EvidenceFails), answer);
    ExpectNoResult(answer);

    // Where the terms alone say that no result can come of it, nothing leaves.
    const std::size_t received = computing.Mock().Received().size();
    lying = computing.job;
    std::erase_if(lying.shape.interfaces, [](const PCode::InterfaceShape& _one) { return _one.role == PCode::InterfaceRole::Exported; });
    for (const auto& sent : {abroad.Run(lying, ADD, Numbers({1, 2})), abroad.Run(computing.job, 1000, Numbers({1, 2})),
                             abroad.SendData({{.number = Encoding::RUN_COMPONENT_FIELD, .bytes = computing.job.component},
                                              {.number = Encoding::RUN_TERMS_FIELD, .bytes = {1, 2, 3}},
                                              {.number = Encoding::RUN_VALUES_FIELD, .bytes = Numbers({1, 2})}})})
    {
      Expect(Outcome::NotTrusted, DetailOf(ServiceDetail::EvidenceFails), sent);
      ExpectNoResult(sent);
    }
    Assert::AreEqual(received, computing.Mock().Received().size());
  }

  TEST_METHOD(WhatWentWrongThereIsSaidOfDataToo)
  {
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Yours;
    // Data changes nothing where it goes, so what is not known of it has only taken too long.
    const std::array<std::pair<Mishap, Outcome>, 8> mishaps{{{Mishap::AnswerLost, Outcome::TimedOut},
                                                             {Mishap::NotConfirmed, Outcome::NotConfirmed},
                                                             {Mishap::NeedsChecking, Outcome::TimedOut},
                                                             {Mishap::Rejected, Outcome::Rejected},
                                                             {Mishap::Busy, Outcome::Busy},
                                                             {Mishap::NotCommitted, Outcome::NotCommitted},
                                                             {Mishap::Conflict, Outcome::Conflict},
                                                             {Mishap::UnsupportedVersion, Outcome::UnsupportedVersion}}};
    for (std::size_t index = 0; index != mishaps.size(); ++index)
    {
      computing.Mock().mishap = mishaps[index].first;
      const auto answer = abroad.Run(computing.job, ADD, Numbers({1, 2}));
      Expect(mishaps[index].second, 0, answer, Named("mishap", index));
      ExpectNoResult(answer);
    }
    Assert::IsTrue(abroad.machine.At(0).checked.empty());
  }

  /// A device that sends the data itself, for a task that another one decides.
  TEST_METHOD(ALaptopSendsAndChecksWhatTheCenterLetLeave)
  {
    const Travellers travellers;
    Computing computing(travellers, {CENTER, LAPTOP});
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Yours;
    const auto answer = abroad.Run(computing.job, ADD, Numbers({20, 1}), {}, 1);
    Expect(Outcome::Done, 0, answer);
    Assert::IsTrue(ValuesOf(answer) == Numbers({21}));
    Assert::IsTrue(abroad.machine.At(0).checked.empty());
    Assert::AreEqual(std::size_t{1}, abroad.machine.At(1).checked.size());
  }

  // ── An effect ──

  TEST_METHOD(AnEffectAbroadHappensOnce)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    const auto answer = abroad.Book(Abroad::First(5));
    Expect(Outcome::Done, 0, answer);
    Assert::IsTrue(ValuesOf(answer) == Held(abroad.mock).result);
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(5)));
    Expect(Outcome::Done, 0, abroad.Book(abroad.Again(5)));
    Assert::AreEqual(std::size_t{1}, abroad.TimesDone(5));
    Assert::AreEqual(std::size_t{1}, Held(abroad.mock).Received().size());
  }

  /// Every way in which what happened can stay unknown, whether or not it happened, and what a lookup then says under
  /// each promise of the interface.
  TEST_METHOD(AnUnknownOutcomeEndsAsTheInterfacePromises)
  {
    const Travellers travellers;
    for (const LookUpPromise promise : {LookUpPromise::None, LookUpPromise::Finds, LookUpPromise::FindsOrCloses})
    {
      Abroad abroad(travellers);
      abroad.entry.lookUp = promise;
      abroad.Start();
      abroad.DecideAll(abroad.Center());
      OutsideMock::MockMachine& mock = Held(abroad.mock);
      std::uint8_t intent = 10;
      for (const Mishap mishap : {Mishap::NotConfirmed, Mishap::NeedsChecking, Mishap::AnswerLost})
      {
        for (const bool isDone : {true, false})
        {
          ++intent;
          const std::wstring what = Named("promise", static_cast<std::size_t>(promise)) + Named(", intent", intent);
          mock.mishap = mishap;
          mock.isDoneAllTheSame = isDone;
          const auto answer = abroad.Book(Abroad::First(intent));
          Assert::IsTrue(PCode::EffectOf(answer.outcome) == PCode::Effect::Unknown, what.c_str());
          Assert::IsTrue(mishap != Mishap::NotConfirmed || answer.outcome == Outcome::NotConfirmed, what.c_str());
          ExpectNoResult(answer);

          mock.mishap = Mishap::None;
          const std::size_t received = mock.Received().size();
          const auto found = abroad.Book(abroad.LookUp(intent));
          if (promise == LookUpPromise::None)
          {
            Expect(Outcome::NeedsChecking, STILL_UNKNOWN, found, what);
            Assert::AreEqual(received, mock.Received().size(), what.c_str());
          }
          else if (isDone)
          {
            Expect(Outcome::Done, 0, found, what);
            Assert::IsTrue(ValuesOf(found) == mock.result);
          }
          else if (promise == LookUpPromise::FindsOrCloses)
          {
            Expect(Outcome::NotCommitted, NEVER, found, what);
          }
          else
          {
            Expect(Outcome::NeedsChecking, STILL_UNKNOWN, found, what);
          }
          // Whatever was found, the intent is not carried out by asking again.
          static_cast<void>(abroad.Book(abroad.Again(intent)));
          Assert::AreEqual(std::size_t{isDone ? 1U : 0U}, abroad.TimesDone(intent), what.c_str());
        }
      }
      Assert::IsFalse(abroad.machine.around.isBroken);
    }
  }

  TEST_METHOD(AnEffectThatDidNotHappenMayBeTriedAgain)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    const std::array<std::pair<Mishap, Outcome>, 5> mishaps{{{Mishap::Rejected, Outcome::Rejected},
                                                             {Mishap::Busy, Outcome::Busy},
                                                             {Mishap::NotCommitted, Outcome::NotCommitted},
                                                             {Mishap::Conflict, Outcome::Conflict},
                                                             {Mishap::UnsupportedVersion, Outcome::UnsupportedVersion}}};
    std::uint8_t intent = 30;
    for (const auto& [mishap, outcome] : mishaps)
    {
      ++intent;
      Held(abroad.mock).mishap = mishap;
      Expect(outcome, 0, abroad.Book(Abroad::First(intent)), Named("intent", intent));
      Assert::AreEqual(std::size_t{0}, abroad.TimesDone(intent));
      Held(abroad.mock).mishap = Mishap::None;
      Expect(Outcome::Done, 0, abroad.Book(abroad.Again(intent)), Named("intent", intent));
      Assert::AreEqual(std::size_t{1}, abroad.TimesDone(intent));
    }
  }

  /// A statement that doesn't hold undoes no booking, so nobody is told that nothing happened, or that something did.
  TEST_METHOD(ALieAboutAnEffectLeavesItUnknown)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(40))); // for the old statement
    std::uint8_t intent = 40;
    for (const Lie lie : {Lie::BrokenSignature, Lie::AnotherKey, Lie::AnotherName, Lie::OldStatement, Lie::AnotherRegion,
                          Lie::UncalledComponent, Lie::Gibberish, Lie::NotAnOutcomeOfIts})
    {
      ++intent;
      const std::wstring what = Named("intent", intent);
      Held(abroad.mock).lie = lie;
      const auto answer = abroad.Book(Abroad::First(intent));
      Expect(Outcome::NeedsChecking, lie == Lie::NotAnOutcomeOfIts ? 0 : DetailOf(ServiceDetail::EvidenceFails), answer, what);
      ExpectNoResult(answer);
      // A lookup that is lied about in the same way settles nothing either.
      Expect(Outcome::NeedsChecking, STILL_UNKNOWN, abroad.Book(abroad.LookUp(intent)), what);
      // The truth, once it is told, does.
      Held(abroad.mock).lie = Lie::None;
      Expect(Outcome::Done, 0, abroad.Book(abroad.LookUp(intent)), what);
      Assert::AreEqual(std::size_t{1}, abroad.TimesDone(intent), what.c_str());
    }
    // It says that it is done with a detail of NeuronCore's own, which is dropped.
    Held(abroad.mock).lie = Lie::NeuronCoresDetail;
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(60)));
  }

  /// What can't be caught here, and what that costs: no more than what the machine lied about.
  TEST_METHOD(AMachineThatSignsAFalseWordIsBelieved)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    Held(abroad.mock).lie = Lie::DoneAndDidNothing;
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(5)));
    Assert::AreEqual(std::size_t{0}, abroad.TimesDone(5));

    Held(abroad.mock).lie = Lie::None;
    Held(abroad.mock).mishap = Mishap::NotConfirmed;
    Expect(Outcome::NotConfirmed, 0, abroad.Book(Abroad::First(6)));
    Held(abroad.mock).mishap = Mishap::None;
    Held(abroad.mock).lie = Lie::NeverAndDidIt;
    Expect(Outcome::NotCommitted, NEVER, abroad.Book(abroad.LookUp(6)));
    // The intent is over all the same: it doesn't happen a second time under this name.
    Held(abroad.mock).lie = Lie::None;
    static_cast<void>(abroad.Book(abroad.Again(6)));
    Assert::AreEqual(std::size_t{1}, abroad.TimesDone(6));
  }

  TEST_METHOD(ComputeIsSentNoEffect)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.entry.use = Encoding::OutsideUse::Compute;
    abroad.entry.lookUp = LookUpPromise::None;
    abroad.entry.honorsIntentKey = false;
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    Expect(Outcome::Rejected, DetailOf(ServiceDetail::NoWayOut), abroad.Book(Abroad::First(5)));
    Assert::IsTrue(Held(abroad.mock).Received().empty());
  }

  // ── Regions ──

  TEST_METHOD(NothingLeavesToARegionTheTaskIsNotLimitedTo)
  {
    const Travellers travellers;
    Abroad abroad(travellers, {CENTER, LAPTOP});
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    const std::vector<Encoding::OrderField> fields{{.number = 0, .bytes = {1}}};
    Expect(Outcome::Done, 0, abroad.SendData(fields));

    abroad.Limit({Region("eu-two")});
    const std::size_t received = Held(abroad.mock).Received().size();
    for (const std::size_t place : {std::size_t{0}, std::size_t{1}})
    {
      Expect(Outcome::Rejected, DetailOf(ServiceDetail::RegionNotAllowed),
             abroad.Book(Abroad::First(static_cast<std::uint8_t>(5 + place)), place), Named("an effect from", place));
      // The laptop has not heard of the limit, and is let have only the regions that both allow.
      const auto refused = abroad.SendData(fields, place);
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Rejected), static_cast<std::uint32_t>(refused.outcome));
    }
    Assert::AreEqual(received, Held(abroad.mock).Received().size());

    // Whoever plans where the task runs is told of it.
    const auto hosts = abroad.machine.Ask(0, Encoding::FindHosts{travellers.worker});
    Assert::IsTrue(ResultOf<Encoding::HostsFound>(hosts).limit == Encoding::RegionLimit{.isLimited = true, .regions = {Region("eu-two")}});

    // It holds after the power failed, and ends when you widen it.
    abroad.Restart();
    Expect(Outcome::Rejected, DetailOf(ServiceDetail::RegionNotAllowed), abroad.Book(Abroad::First(8)));
    abroad.Limit({Region("eu-one"), Region("eu-two")});
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(9)));
    abroad.Limit({});
    Expect(Outcome::Done, 0, abroad.SendData(fields));
    Assert::IsFalse(abroad.machine.At(0).store.isBroken);
  }

  TEST_METHOD(OnlyWhoDecidesTheTaskLimitsItAndGivingBackTakesAFreshView)
  {
    const Travellers travellers;
    Abroad abroad(travellers, {CENTER, LAPTOP});
    abroad.Start(false);
    const auto limit = [&](std::vector<Encoding::RegionName> _regions, std::size_t _place)
    { return abroad.AskDesk(Encoding::AskLimitRegions{.task = abroad.task, .regions = std::move(_regions)}, _place); };

    Expect(Outcome::Rejected, DetailOf(ServiceDetail::NotDecidedHere), limit({Region("eu-one")}, 1));
    // To take away is never held up.
    Expect(Outcome::Done, 0, limit({Region("eu-one"), Region("eu-two")}, 0));
    Expect(Outcome::Done, 0, limit({Region("eu-two")}, 0));
    Expect(Outcome::Rejected, DetailOf(ServiceDetail::ViewNotFresh), limit({Region("eu-one")}, 0));
    Expect(Outcome::Rejected, DetailOf(ServiceDetail::ViewNotFresh), limit({}, 0));
    abroad.HearOfTheOthers();
    Expect(Outcome::Done, 0, limit({}, 0));
    const auto told = abroad.AskDesk(Encoding::AskTaskRegions{abroad.task});
    Assert::IsFalse(std::get<Encoding::TaskRegionsAre>(*Encoding::ReadOutsideResult(told.body)).limit.isLimited);
  }

  // ── Who it is ──

  TEST_METHOD(AMachineIsWrittenDownAndCrossedOutAtTheDesk)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.isKnown = false;
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    Expect(Outcome::Rejected, DetailOf(ServiceDetail::NoWayOut), abroad.Book(Abroad::First(5)));

    // A key of your own device, or of a root key, is nobody else's.
    for (const TestKey* key : {&abroad.house.devices[LAPTOP].workingKey, &abroad.house.rootKeys[0]})
    {
      Encoding::OutsideMachine wrong = abroad.entry;
      wrong.keys = key->Group();
      Expect(Outcome::Rejected, DetailOf(PCode::Detail::BadValue), abroad.AskDesk(Encoding::AskKnowMachine{wrong}));
    }
    const auto known = abroad.AskDesk(Encoding::AskKnowMachine{abroad.entry});
    Expect(Outcome::Done, 0, known);
    Assert::IsTrue(std::get<Encoding::MachineIsKnown>(*Encoding::ReadOutsideResult(known.body)).machine == abroad.key.Name());
    abroad.Restart();
    const auto listed = abroad.AskDesk(Encoding::AskMachines{});
    Assert::IsTrue(std::get<Encoding::MachinesAre>(*Encoding::ReadOutsideResult(listed.body)).machines == std::vector{abroad.entry});
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(6)));

    Expect(Outcome::Done, 0, abroad.AskDesk(Encoding::AskForgetMachine{abroad.key.Name()}));
    Expect(Outcome::Rejected, DetailOf(ServiceDetail::NoWayOut), abroad.Book(Abroad::First(7)));
    Assert::AreEqual(std::size_t{0}, abroad.TimesDone(7));
  }

  TEST_METHOD(SuchAMachineStartsNoSessionAndAsksNothing)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.Start();
    Assert::IsFalse(abroad.machine.ReachAsStranger(0), L"a machine that is not yours started a session");
    abroad.DecideAll(abroad.Center());
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(5)));
    // There is a session now, which your device made. It carries no request the other way.
    Assert::IsTrue(abroad.machine.AskAsStranger(0, {1, 2, 3}).outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(abroad.machine.At(0).store.syncsServed.empty());
    Assert::IsTrue(abroad.machine.At(0).served.empty());
    Assert::IsFalse(abroad.machine.At(0).exitStatus.has_value());
  }

  /// A machine at that address with another key learns nothing.
  TEST_METHOD(AnotherMachineAtTheAddressIsSentNothing)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.Start();
    Held(abroad.machine.around.stranger).machineKey = TestKey(96);
    Held(abroad.machine.around.stranger).isAnotherMachine = true;
    abroad.DecideAll(abroad.Center());
    const auto answer = abroad.Book(Abroad::First(5));
    Assert::IsTrue(answer.outcome != Outcome::Done);
    Assert::IsTrue(Held(abroad.mock).Received().empty());
  }

  // ── What is asked first ──

  /// A device that has been cut off is told nothing about an intent, not even that it is known (ADR-093).
  TEST_METHOD(APrivilegedCallTakesAFreshViewBeforeAnythingIsSaid)
  {
    const Travellers travellers;
    Abroad abroad(travellers, {CENTER, LAPTOP});
    abroad.Start();
    abroad.DecideAll(DevicePrincipal(abroad.house.devices[LAPTOP].name));
    Expect(Outcome::Done, 0, abroad.Book(Abroad::First(5), 1));

    abroad.machine.CutPower();
    for (const auto& installation : abroad.machine.around.installations)
    {
      installation->runtimeAsked.clear();
    }
    abroad.machine.Start();
    const std::size_t received = Held(abroad.mock).Received().size();
    const std::uint32_t stale = DetailOf(ServiceDetail::ViewNotFresh);
    Expect(Outcome::Rejected, stale, abroad.Book(abroad.Again(5), 1));
    Expect(Outcome::Rejected, stale, abroad.Book(Abroad::First(6), 1));
    Expect(Outcome::Rejected, stale, abroad.SendData({{.number = 0, .bytes = {1}}}, 1));
    Assert::AreEqual(received, Held(abroad.mock).Received().size());
    abroad.HearOfTheOthers();
    Expect(Outcome::Done, 0, abroad.Book(abroad.Again(5), 1));
    Assert::AreEqual(std::size_t{1}, abroad.TimesDone(5));
  }

  // ── The attack review ──

  /// The booking was made and the power failed before the answer came. When it is tried again the machine is away, or too
  /// busy to look. That says nothing about the first time, so nobody may be told that nothing happened.
  TEST_METHOD(AnEffectThatMayHaveHappenedIsNotSaidToHaveNotHappened)
  {
    const Travellers travellers;
    for (const bool isAway : {true, false})
    {
      Abroad abroad(travellers);
      abroad.entry.lookUp = LookUpPromise::None;
      abroad.Start();
      abroad.DecideAll(abroad.Center());
      OutsideMock::MockMachine& mock = Held(abroad.mock);
      mock.mishap = Mishap::AnswerLost;
      abroad.machine.At(0).runtimeAsked.emplace_back(
        RuntimeAsked{.request = abroad.Booking(Abroad::First(5)), .timeLeftNanoseconds = 20 * SECOND});
      Assert::IsTrue(abroad.machine.RunUntil([&abroad] { return abroad.TimesDone(5) == 1; }), L"it was not booked");
      abroad.Restart();

      Stranger& stranger = Held(abroad.machine.around.stranger);
      if (isAway)
      {
        stranger.machineKey = TestKey(96);
        stranger.isAnotherMachine = true;
      }
      else
      {
        stranger.answer = [&abroad](const Session::RequestArrived& _arrived)
        {
          Encoding::OutsideMachine entry = abroad.entry;
          OutsideMock::MockMachine busy(entry, [&abroad](const Hash256& _subject) { return abroad.key.Sign(_subject); });
          busy.mishap = Mishap::Busy;
          return busy.Answer(_arrived.request, WALL_START);
        };
      }
      const auto answer = abroad.Book(abroad.Again(5));
      Assert::AreEqual(std::size_t{1}, abroad.TimesDone(5));
      Assert::IsTrue(PCode::EffectOf(answer.outcome) == PCode::Effect::Unknown,
                     (Named(isAway ? "away: outcome" : "busy: outcome", static_cast<std::size_t>(answer.outcome)) +
                      L" says that nothing happened, and it was booked")
                       .c_str());
    }
  }

  /// The details of NeuronCore's services are NeuronCore's own too.
  TEST_METHOD(AMachineCantSayWhatOnlyNeuronCoreSays)
  {
    const Travellers travellers;
    Computing computing(travellers);
    Abroad& abroad = computing.abroad;
    abroad.policy = EvidencePolicy::Signed;
    for (const std::uint32_t detail : {DetailOf(ServiceDetail::EvidenceFails), DetailOf(ServiceDetail::ResultDiffers),
                                       DetailOf(ServiceDetail::RegionNotAllowed), DetailOf(PCode::Detail::RestsOnItsWord)})
    {
      const auto answer = abroad.Run(computing.job, TELL, Numbers({PCode::MakeResultWord(Outcome::Rejected, detail)}));
      Assert::AreNotEqual(detail, answer.detail, L"the machine said it in NeuronCore's words");
    }
  }

  /// A machine that says nothing must not keep you from taking back what you let leave.
  TEST_METHOD(ASilentMachineHoldsUpNoWithdrawal)
  {
    const Travellers travellers;
    Abroad abroad(travellers);
    abroad.Start();
    abroad.DecideAll(abroad.Center());
    Held(abroad.mock).mishap = Mishap::AnswerLost;
    const RuntimeAsked& booking = abroad.machine.At(0).runtimeAsked.emplace_back(
      RuntimeAsked{.request = abroad.Booking(Abroad::First(5)), .timeLeftNanoseconds = 10 * Machine::MINUTE});
    Assert::IsTrue(abroad.machine.RunUntil([&abroad] { return abroad.TimesDone(5) == 1; }), L"it was not booked");
    const auto ended =
      abroad.Ask(0, abroad.Call(Encoding::END_DECISION_OPERATION, Bytes(abroad.decision.begin(), abroad.decision.end()), abroad.Center()));
    Expect(Outcome::Done, 0, ended);
    // Nor what else is asked of this task, or of another one.
    const Hash256& center = abroad.house.devices[CENTER].name;
    for (const Hash256& task : {travellers.open, travellers.secret})
    {
      abroad.task = task;
      Expect(Outcome::Done, 0, abroad.Ask(0, abroad.Call(Encoding::TOTAL_OPERATION, Bytes(center.begin(), center.end()), abroad.Center())));
    }
    // Another effect of the task waits its turn, and finds then that the decision has ended.
    abroad.task = travellers.open;
    Expect(Outcome::TimedOut, 0, abroad.Book(Abroad::First(6)));
    Assert::IsTrue(abroad.machine.RunUntil([&booking] { return booking.end.index() != 0; }, 11 * Machine::MINUTE),
                   L"the booking did not end");
    Expect(Outcome::Rejected, DetailOf(ServiceDetail::DecisionNeeded), abroad.Book(Abroad::First(7)));
    Assert::AreEqual(std::size_t{0}, abroad.TimesDone(6) + abroad.TimesDone(7));
  }

  /// You mark the task sensitive while something of it is on its way out, at every moment there is. Either it had left by
  /// then, or it never leaves: nothing is refused and sent all the same.
  TEST_METHOD(WhatIsMarkedSensitiveOnItsWayOutHasLeftOrNeverDoes)
  {
    const Travellers travellers;
    const Bytes field{0x5E, 0xC7, 0xE7, 0x01, 0x9A, 0x3C, 0xD2, 0x88};
    std::size_t leftCount = 0;
    std::size_t heldCount = 0;
    for (const bool isData : {true, false})
    {
      for (std::size_t steps = 0; steps < 60; steps += 2)
      {
        Abroad abroad(travellers);
        abroad.Start();
        abroad.DecideAll(abroad.Center());
        Encoding::SendCall call = abroad.Booking(Abroad::First(5));
        Encoding::EffectOrder order = *Encoding::ReadEffectOrder(call.values);
        order.fields = {{.number = 0, .bytes = field}};
        if (isData)
        {
          order.kind = Encoding::EffectKind::SendData;
          order.approval.reset();
          call.purpose = Encoding::ReadPurpose{};
        }
        call.values = *Encoding::WriteEffectOrder(order);
        auto& asked = abroad.machine.At(0).runtimeAsked;
        RuntimeAsked& sending = asked.emplace_back(RuntimeAsked{.request = call, .timeLeftNanoseconds = 20 * SECOND});
        std::size_t step = 0;
        static_cast<void>(abroad.machine.RunUntil([&step, steps] { return ++step > steps; }));
        abroad.MarkSensitive(travellers.open);
        Assert::IsTrue(abroad.machine.RunUntil([&sending] { return sending.end.index() != 0; }), L"the call did not end");
        const auto& received = Held(abroad.mock).Received();
        const bool hasLeft =
          std::ranges::any_of(received, [&field](const Bytes& _bytes) { return !std::ranges::search(_bytes, field).empty(); });
        const Outcome outcome = std::get<Encoding::RuntimeToBrokerAnswer>(sending.end).outcome;
        Assert::IsTrue(hasLeft == (outcome == Outcome::Done), Named("marked after so many steps", steps).c_str());
        (hasLeft ? leftCount : heldCount) += 1;
      }
    }
    Assert::IsTrue(leftCount != 0 && heldCount != 0, L"it was marked at one side of the sending only");
  }

  /// Another device's lift takes no limit away, whatever it names and in whatever order the records come. What a removed
  /// device lifted is limited again.
  TEST_METHOD(OnlyWhoDecidesNowLiftsALimit)
  {
    const auto limit = [](const Household& _house, std::size_t _signer, const Hash256& _task, std::vector<Encoding::RegionName> _regions,
                          std::vector<Hash256> _replaces, std::uint8_t _salt)
    {
      const bool isLimited = !_regions.empty();
      return Household::Signed(Encoding::CredentialKind::TaskRegions,
                               *Encoding::WriteTaskRegions({.task = _task,
                                                            .signer = _house.devices[_signer].Signer(),
                                                            .salt = Filled(_salt),
                                                            .isLimited = isLimited,
                                                            .regions = std::move(_regions),
                                                            .replaces = std::move(_replaces)}),
                               _house.devices[_signer].workingKey);
    };
    for (const bool isRemoved : {false, true})
    {
      Travellers travellers;
      const Credential first = limit(travellers.house, CENTER, travellers.open, {Region("eu-two")}, {}, 1);
      const Credential byOther = limit(travellers.house, LAPTOP, travellers.open, {}, {Encoding::NameOf(first)}, 2);
      const Credential lift = limit(travellers.house, CENTER, travellers.open, {}, {Encoding::NameOf(first)}, 3);
      if (isRemoved)
      {
        travellers.house.AddRootEvent(
          Encoding::RemoveDevice{.device = travellers.house.devices[CENTER].name, .cut = {}, .heir = {}, .keeps = {}});
      }
      struct Case
      {
        std::vector<Credential> held;
        bool isLimited;
      };
      for (const Case& one : {Case{{first, byOther}, true}, Case{{byOther, first}, true}, Case{{lift, first}, isRemoved},
                              Case{{first, lift, byOther}, isRemoved}})
      {
        Abroad abroad(travellers, {LAPTOP});
        auto& held = abroad.machine.At(0).store.credentials;
        held.insert(held.end(), one.held.begin(), one.held.end());
        abroad.Start(false);
        const auto told = abroad.AskDesk(Encoding::AskTaskRegions{travellers.open});
        Assert::AreEqual(one.isLimited, std::get<Encoding::TaskRegionsAre>(*Encoding::ReadOutsideResult(told.body)).limit.isLimited);
      }
    }
  }

  /// Many requests about one task at once, in an order and with mistakes that chance picks, and a power cut in between.
  /// Every one is answered, nothing is done twice, and the totals say what the entries do.
  TEST_METHOD(ReviewWhatGoesOnBesideAWaitingEffectLosesNothing)
  {
    const Travellers travellers;
    for (std::uint64_t seed = 1; seed <= 12; ++seed)
    {
      std::mt19937_64 chance(seed);
      const auto pick = [&chance](std::size_t _count) { return static_cast<std::size_t>(chance() % _count); };
      Abroad abroad(travellers, {CENTER}, seed);
      abroad.Start();
      abroad.DecideAll(abroad.Center());
      const Hash256& center = abroad.house.devices[CENTER].name;
      const auto total = [&]
      {
        const auto said = abroad.Ask(0, abroad.Call(Encoding::TOTAL_OPERATION, Bytes(center.begin(), center.end()), abroad.Center()));
        return *Encoding::ReadSpendingTotal(ValuesOf(said));
      };
      auto& asked = abroad.machine.At(0).runtimeAsked;
      const auto ask = [&](std::size_t _kind)
      {
        const auto intent = static_cast<std::uint8_t>(1 + pick(8));
        Encoding::SendCall call = abroad.Booking(_kind == 0   ? Abroad::First(intent)
                                                 : _kind == 1 ? abroad.Again(intent)
                                                              : abroad.LookUp(intent));
        if (_kind == 3)
        {
          call = abroad.Call(Encoding::TOTAL_OPERATION, Bytes(center.begin(), center.end()), abroad.Center());
        }
        else if (_kind == 4)
        {
          Encoding::ExportDecision other = abroad.Decision();
          other.expiresAtNanoseconds += pick(1000) + 1;
          other.issuedAtNanoseconds += 1000;
          call = abroad.Call(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(other), abroad.Center());
        }
        else if (_kind == 5)
        {
          call = abroad.Call(Encoding::ACCEPT_GAP_OPERATION, {}, abroad.Center());
        }
        asked.emplace_back(RuntimeAsked{.request = call, .timeLeftNanoseconds = (5 + pick(30)) * SECOND});
      };
      for (std::size_t round = 0; round != 4; ++round)
      {
        for (std::size_t count = 0; count != 25; ++count)
        {
          Held(abroad.mock).mishap = pick(3) == 0 ? static_cast<Mishap>(pick(9)) : Mishap::None;
          ask(pick(6));
          std::size_t steps = pick(12);
          static_cast<void>(abroad.machine.RunUntil([&steps] { return steps-- == 0; }));
        }
        if (round == 1)
        {
          abroad.Restart();
          continue;
        }
        Assert::IsTrue(abroad.machine.RunUntil(
                         [&asked] { return std::ranges::all_of(asked, [](const RuntimeAsked& _one) { return _one.end.index() != 0; }); }),
                       Named("a request was never answered, seed", seed).c_str());
      }
      // The journal still serves, and nothing was done twice.
      Held(abroad.mock).mishap = Mishap::None;
      Expect(Outcome::Done, 0, abroad.Book(Abroad::First(99)), Named("seed", seed));
      Assert::AreEqual(std::uint64_t{0}, total().reservedMicrocents);
      Assert::IsTrue(total().effectCount >= Held(abroad.mock).Deeds().size(), Named("an effect was not counted, seed", seed).c_str());
      for (const auto& [name, deed] : Held(abroad.mock).Deeds())
      {
        Assert::AreEqual(std::size_t{1}, deed.count, Named("done twice, seed", seed).c_str());
      }
      Assert::IsFalse(abroad.machine.around.isBroken);
      Assert::IsFalse(abroad.machine.At(0).store.isBroken);
    }
  }

  // ── A sensitive task ──

  /// Tries every way out with the bytes of a sensitive task, in an order and with mistakes that chance picks, while the
  /// other task sends too, is limited to regions, and becomes sensitive and is released again. While it is sensitive its
  /// bytes are of the same kind. Nothing the machine ever received holds them.
  TEST_METHOD(BytesOfASensitiveTaskNeverReachSuchAMachine)
  {
    const Travellers travellers;
    const Bytes marked{0x5E, 0xC7, 0xE7, 0x01, 0x9A, 0x3C, 0xD2, 0x88};
    const std::array tasks{travellers.open, travellers.secret};
    const std::array devices{CENTER, LAPTOP};
    std::size_t sent = 0;
    std::size_t markedCount = 0;
    std::size_t releasedCount = 0;
    std::size_t limitedCount = 0;
    for (std::uint64_t seed = 1; seed <= 6; ++seed)
    {
      std::mt19937_64 chance(seed);
      const auto pick = [&chance](std::size_t _count) { return static_cast<std::size_t>(chance() % _count); };
      Abroad abroad(travellers, {CENTER, LAPTOP}, seed);
      abroad.Start();
      abroad.DecideAll(abroad.Center());
      const Hash256 openDecision = abroad.decision;
      const Hash256 openApproval = abroad.approval;
      std::size_t arrived = 0;
      bool isOpenSensitive = false;
      bool isOpenElsewhere = false; // whether the task is limited to a region where the machine is not
      for (std::size_t step = 0; step != 80; ++step)
      {
        // The laptop is told of neither: it asks the center each time, as one would that is behind.
        if (pick(isOpenSensitive ? 3 : 10) == 0)
        {
          isOpenSensitive = !isOpenSensitive;
          if (isOpenSensitive)
          {
            abroad.MarkSensitive(travellers.open);
            ++markedCount;
          }
          else
          {
            abroad.MarkNotSensitive(travellers.open);
            ++releasedCount;
          }
        }
        if (pick(isOpenElsewhere ? 3 : 12) == 0)
        {
          isOpenElsewhere = !isOpenElsewhere;
          abroad.task = travellers.open;
          abroad.Limit(isOpenElsewhere ? std::vector<Encoding::RegionName>{Region("eu-two")}
                                       : std::vector<Encoding::RegionName>{Region("eu-one"), Region("eu-two")});
          ++limitedCount;
        }
        const std::size_t place = pick(devices.size());
        const Principal self = DevicePrincipal(abroad.house.devices[devices[place]].name);
        const std::array callers{self, ObjectPrincipal(travellers.worker), ObjectPrincipal(travellers.secretWorker)};
        // The bytes are the sensitive task's: wherever the call says the task or its caller is of it, they are in it.
        const Hash256& target = tasks[pick(tasks.size())];
        const Principal caller = callers[pick(callers.size())];
        const std::optional<Hash256> label = pick(4) == 0 ? std::nullopt : std::optional(tasks[pick(tasks.size())]);
        const bool isSecret = target == travellers.secret || caller == callers[2] || label == travellers.secret || isOpenSensitive;
        const Bytes values = isSecret ? marked : Bytes{1, 2, 3, 4, 5, 6, 7, 8};
        abroad.task = target;
        if (isSecret && pick(3) == 0)
        {
          // Even the decision itself is not to be had.
          Assert::IsFalse(abroad.Decide(Encoding::DECIDE_EXPORT_OPERATION, *Encoding::WriteExportDecision(abroad.Decision())).has_value() &&
                          (target == travellers.secret || isOpenSensitive));
        }
        Held(abroad.mock).mishap = pick(6) == 0 ? static_cast<Mishap>(pick(9)) : Mishap::None;
        const bool isData = pick(2) == 0;
        Encoding::EffectOrder order{.caller = pick(8) == 0 ? self : caller,
                                    .kind = isData ? Encoding::EffectKind::SendData : Encoding::EffectKind::Booking,
                                    .destination = abroad.key.Name(),
                                    .interfaceHash = abroad.entry.interfaceHash,
                                    .operation = 0,
                                    .costMicrocentsMax = 0,
                                    .decision = openDecision,
                                    .approval = isData ? std::nullopt : std::optional(openApproval),
                                    .fields = {{.number = static_cast<std::uint32_t>(pick(3)), .bytes = values}}};
        const std::array<Encoding::CallPurpose, 3> purposes{Abroad::First(static_cast<std::uint8_t>(1 + pick(20))),
                                                            abroad.Again(static_cast<std::uint8_t>(1 + pick(20))),
                                                            abroad.LookUp(static_cast<std::uint8_t>(1 + pick(20)))};
        Encoding::SendCall call = abroad.Call(Encoding::EFFECT_OPERATION, *Encoding::WriteEffectOrder(order), caller,
                                              isData ? Encoding::CallPurpose{Encoding::ReadPurpose{}} : purposes[pick(purposes.size())]);
        call.task = label;
        const auto answer = abroad.Ask(place, call);
        sent += answer.outcome == Outcome::Done ? 1U : 0U;
        // What an intent that was carried out earlier came to is said again, and no byte leaves for that.
        const bool isNew = isData || std::holds_alternative<Encoding::FirstSend>(call.purpose);
        const std::size_t before = arrived;
        arrived = Held(abroad.mock).Received().size();
        Assert::IsFalse(isSecret && isNew && answer.outcome == Outcome::Done && arrived != before, Named("step", step).c_str());
        Assert::IsFalse(isOpenElsewhere && arrived != before &&
                          std::ranges::search(Held(abroad.mock).Received().back(), Bytes{1, 2, 3, 4, 5, 6, 7, 8}).begin() !=
                            Held(abroad.mock).Received().back().end(),
                        Named("a field left for a region that is not allowed at step", step).c_str());
        for (const Bytes& received : Held(abroad.mock).Received())
        {
          Assert::IsTrue(std::ranges::search(received, marked).empty(), Named("bytes of a sensitive task left at step", step).c_str());
        }
      }
      Assert::IsFalse(abroad.machine.around.isBroken);
    }
    Assert::IsTrue(sent > 10, (L"only " + std::to_wstring(sent) + L" was sent: next to nothing was sent, so nothing was tried").c_str());
    Assert::IsTrue(markedCount > 5 && releasedCount > 5 && limitedCount > 5);
  }
};

} // namespace Neuron::BrokerCoreTests
