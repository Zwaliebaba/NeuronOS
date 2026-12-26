// Tests/RuntimeServiceCoreTests/BrokerRootKeysTests.cpp: what the runtime asks of the broker's desk for root keys, and what
// it makes of the answers (ADR-146).
#include "pch.h"
#include "CppUnitTest.h"

#include "PCode/Outcome.h"
#include "RuntimeServiceCore/BrokerRootKeys.h"
#include "RuntimeServiceCore/RootKeyDesk.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using Encoding::RootKeyRequest;
using Encoding::RootKeyTrouble;
using RuntimeServiceCore::BrokerRootKeys;
using RuntimeServiceCore::RootKeyProgress;
using Views::RootKeyStage;
using DeskStage = Encoding::RootKeyStage;

constexpr std::uint64_t START = 5'000'000'000;
constexpr std::uint64_t AGAIN = BrokerRootKeys::ASK_AGAIN_NANOSECONDS;
constexpr Crypto::Hash256 ROOT_KEY{7};

struct Asked
{
  RootKeyRequest request;
  BrokerRootKeys::OnAnswer then;
};

/// A desk that answers when the test says so, and what the test says.
struct Bench
{
  std::vector<Asked> asked;
  std::uint64_t now = START;
  std::uint32_t keysChanged = 0;
  BrokerRootKeys keys{
    {.ask = [this](const RootKeyRequest& _request, BrokerRootKeys::OnAnswer _then) { asked.push_back({_request, std::move(_then)}); },
     .nowNanoseconds = [this] { return now; },
     .onKeysChanged = [this] { ++keysChanged; }}};
  std::vector<RootKeyProgress> said;
  std::optional<Encoding::KeyGroup> made;
  std::optional<std::vector<std::uint8_t>> signatures;

  void Make(bool _isUnsureAllowed = false)
  {
    keys.Make(_isUnsureAllowed,
              [this](const RootKeyProgress& _progress, const Encoding::KeyGroup* _made)
              {
                said.push_back(_progress);
                if (_made != nullptr)
                {
                  made = *_made;
                }
              });
  }
  void Sign(std::vector<std::uint8_t> _record = {1, 2, 3})
  {
    keys.Sign(ROOT_KEY, RuntimeServiceCore::SignedKind::Approval, _record,
              [this](const RootKeyProgress& _progress, const std::vector<std::uint8_t>* _signatures)
              {
                said.push_back(_progress);
                if (_signatures != nullptr)
                {
                  signatures = *_signatures;
                }
              });
  }
  template <typename T> [[nodiscard]] const T& Last() const
  {
    Assert::IsFalse(asked.empty(), L"nothing was asked");
    const T* const request = std::get_if<T>(&asked.back().request);
    Assert::IsNotNull(request, L"something else was asked");
    return *request;
  }
  /// The number of what was begun last.
  [[nodiscard]] std::uint64_t Number() const
  {
    const auto begun = std::find_if(asked.rbegin(), asked.rend(),
                                    [](const auto& _asked)
                                    {
                                      return std::holds_alternative<Encoding::AskMakeRootKey>(_asked.request) ||
                                             std::holds_alternative<Encoding::AskSignWithRootKey>(_asked.request);
                                    });
    Assert::IsTrue(begun != asked.rend(), L"nothing was begun");
    const auto* const make = std::get_if<Encoding::AskMakeRootKey>(&begun->request);
    return make != nullptr ? make->number : std::get<Encoding::AskSignWithRootKey>(begun->request).number;
  }
  void Answer(const Encoding::RootKeyResult& _result, std::size_t _place)
  {
    asked.at(_place).then({.outcome = PCode::Outcome::Done, .detail = 0, .body = {}}, &_result);
  }
  void Answer(Encoding::RootKeyProgress _progress)
  {
    _progress.number = _progress.number != 0 ? _progress.number : Number();
    Answer(Encoding::RootKeyResult{_progress}, asked.size() - 1);
  }
  void Refuse(PCode::Outcome _outcome)
  {
    asked.back().then({.outcome = _outcome, .detail = 0, .body = {}}, nullptr);
  }
  void Wait(std::uint64_t _nanoseconds = AGAIN)
  {
    now += _nanoseconds;
    keys.OnTime();
  }
};

} // namespace

TEST_CLASS(BrokerRootKeysTests)
{
public:
  TEST_METHOD(TheKeysAreThoseTheBrokerNames)
  {
    Bench bench;
    Assert::IsTrue(bench.keys.Keys().empty());
    Assert::IsFalse(bench.keys.IsStandIn());

    bench.keys.AskWhichKeys();
    (void)bench.Last<Encoding::AskRootKeysHere>();
    bench.Answer(Encoding::RootKeyResult{Encoding::RootKeysHere{.rootKeys = {ROOT_KEY}}}, 0);
    Assert::IsTrue(bench.keys.Keys() == std::vector{ROOT_KEY});
    Assert::AreEqual(1U, bench.keysChanged);

    // The same again is no change, and a desk that doesn't answer takes none away.
    bench.keys.AskWhichKeys();
    bench.Answer(Encoding::RootKeyResult{Encoding::RootKeysHere{.rootKeys = {ROOT_KEY}}}, 1);
    bench.keys.AskWhichKeys();
    bench.Refuse(PCode::Outcome::Busy);
    Assert::IsTrue(bench.keys.Keys() == std::vector{ROOT_KEY});
    Assert::AreEqual(1U, bench.keysChanged);
  }

  TEST_METHOD(AnAnswerToAnEarlierQuestionForTheKeysIsForNobody)
  {
    Bench bench;
    bench.keys.AskWhichKeys();
    bench.keys.AskWhichKeys();
    bench.Answer(Encoding::RootKeyResult{Encoding::RootKeysHere{.rootKeys = {}}}, 1);
    bench.Answer(Encoding::RootKeyResult{Encoding::RootKeysHere{.rootKeys = {ROOT_KEY}}}, 0);
    Assert::IsTrue(bench.keys.Keys().empty());
  }

  TEST_METHOD(ItGivesNoSecretOfALock)
  {
    Bench bench;
    Assert::IsFalse(bench.keys.SecretOfLock(ROOT_KEY, Crypto::Hash256{1}).has_value());
    Assert::IsFalse(bench.keys.SecretForNewLock(ROOT_KEY).has_value());
    Assert::IsTrue(bench.asked.empty());
  }

  TEST_METHOD(SigningSendsTheWholeRecordAndAsksHowItGoesUntilItIsDone)
  {
    Bench bench;
    bench.Sign({9, 8, 7});
    const Encoding::AskSignWithRootKey begun = bench.Last<Encoding::AskSignWithRootKey>();
    Assert::IsTrue(begun.number != 0);
    Assert::IsTrue(begun.rootKey == ROOT_KEY);
    Assert::IsTrue(begun.kind == Encoding::RootKeySigns::Approval);
    Assert::IsTrue(begun.record == std::vector<std::uint8_t>{9, 8, 7});
    Assert::AreEqual(std::uint64_t{0}, bench.keys.NextNanoseconds(), L"it waits for the answer");

    bench.Answer({.stage = DeskStage::Touch, .rootKey = ROOT_KEY, .step = 1, .stepCount = 1});
    Assert::AreEqual(std::size_t{1}, bench.said.size());
    Assert::IsTrue(bench.said[0].stage == RootKeyStage::Touch);
    Assert::IsTrue(bench.said[0].rootKey == ROOT_KEY);
    Assert::AreEqual(START + AGAIN, bench.keys.NextNanoseconds());

    // Not before its time, and the same answer is said once.
    bench.Wait(AGAIN - 1);
    Assert::AreEqual(std::size_t{1}, bench.asked.size());
    bench.Wait(1);
    Assert::AreEqual(begun.number, bench.Last<Encoding::AskRootKeyProgress>().number);
    bench.Answer({.stage = DeskStage::Touch, .rootKey = ROOT_KEY, .step = 1, .stepCount = 1});
    Assert::AreEqual(std::size_t{1}, bench.said.size());

    bench.Wait();
    bench.Answer({.stage = DeskStage::Done, .signatures = {4, 5}});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::Done);
    Assert::IsTrue(bench.signatures == std::vector<std::uint8_t>{4, 5});
    Assert::AreEqual(std::uint64_t{0}, bench.keys.NextNanoseconds());
    const std::size_t count = bench.asked.size();
    bench.Wait(10 * AGAIN);
    Assert::AreEqual(count, bench.asked.size(), L"nothing more is asked");
  }

  TEST_METHOD(MakingSaysEachStepAndBringsTheNewKey)
  {
    Bench bench;
    bench.Make(true);
    Assert::IsTrue(bench.Last<Encoding::AskMakeRootKey>().isUnsureAllowed);
    bench.Answer({.stage = DeskStage::Touch, .step = 1, .stepCount = 3, .mayLeaveEntry = true});
    bench.Wait();
    bench.Answer({.stage = DeskStage::Touch, .step = 2, .stepCount = 3, .mayLeaveEntry = true});
    Assert::AreEqual(std::size_t{2}, bench.said.size());
    Assert::AreEqual(2U, bench.said[1].step);
    Assert::AreEqual(3U, bench.said[1].stepCount);
    Assert::IsTrue(bench.said[1].mayLeaveEntry);

    bench.Wait();
    const Encoding::KeyGroup group{};
    bench.Answer({.stage = DeskStage::Done, .made = group});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::Done);
    Assert::IsTrue(bench.made.has_value());
  }

  TEST_METHOD(DoneWithoutWhatWasAskedForIsNoEndThatCanBeUsed)
  {
    Bench bench;
    bench.Sign();
    bench.Answer({.stage = DeskStage::Done, .made = Encoding::KeyGroup{}});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::NotUsable);
    Assert::IsFalse(bench.signatures.has_value());

    Bench other;
    other.Make();
    other.Answer({.stage = DeskStage::Done, .signatures = {1}});
    Assert::IsTrue(other.said.back().stage == RootKeyStage::NotUsable);
    Assert::IsFalse(other.made.has_value());
  }

  TEST_METHOD(EachTroubleEndsItWithItsStage)
  {
    const std::vector<std::pair<RootKeyTrouble, RootKeyStage>> ends = {
      {RootKeyTrouble::NotAnswered, RootKeyStage::NotAnswered}, {RootKeyTrouble::AlreadyYours, RootKeyStage::AlreadyYours},
      {RootKeyTrouble::NotUsable, RootKeyStage::NotUsable},     {RootKeyTrouble::WindowsTooOld, RootKeyStage::NotPossible},
      {RootKeyTrouble::Refused, RootKeyStage::NotUsable},       {RootKeyTrouble::NotRight, RootKeyStage::NotUsable},
      {RootKeyTrouble::NoScreen, RootKeyStage::NotPossible},    {RootKeyTrouble::TooSoon, RootKeyStage::TooSoon},
      {RootKeyTrouble::NotAsked, RootKeyStage::NotPossible},    {RootKeyTrouble::KeyFull, RootKeyStage::KeyFull},
      {RootKeyTrouble::NotPrepared, RootKeyStage::NotPrepared}, {RootKeyTrouble::NotKept, RootKeyStage::NotPossible},
      {RootKeyTrouble::NotAccepted, RootKeyStage::NotPossible}, {RootKeyTrouble::OtherKey, RootKeyStage::OtherKey}};
    for (const auto& [trouble, stage] : ends)
    {
      Bench bench;
      bench.Sign();
      bench.Answer({.stage = DeskStage::Failed, .trouble = trouble, .mayLeaveEntry = true});
      Assert::AreEqual(std::size_t{1}, bench.said.size());
      Assert::IsTrue(bench.said[0].stage == stage);
      Assert::IsTrue(bench.said[0].mayLeaveEntry);
      Assert::AreEqual(std::uint64_t{0}, bench.keys.NextNanoseconds());
    }
  }

  TEST_METHOD(AMakingThatCannotTellSaysSoAndASigningNever)
  {
    Bench bench;
    bench.Make();
    bench.Answer({.stage = DeskStage::Failed, .trouble = RootKeyTrouble::NotAnswered, .isOtherUnknown = true});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::CannotTell);

    Bench other;
    other.Sign();
    other.Answer({.stage = DeskStage::Failed, .trouble = RootKeyTrouble::NotAnswered, .isOtherUnknown = true});
    Assert::IsTrue(other.said.back().stage == RootKeyStage::NotAnswered);
  }

  TEST_METHOD(ABusyDeskIsAskedTheSameAgainUnderTheSameNumber)
  {
    Bench bench;
    bench.Sign();
    const std::uint64_t number = bench.Number();
    bench.Refuse(PCode::Outcome::Busy);
    Assert::IsTrue(bench.said.empty());
    bench.Wait();
    Assert::AreEqual(number, bench.Last<Encoding::AskSignWithRootKey>().number);
    bench.Refuse(PCode::Outcome::TimedOut);
    bench.Wait();
    Assert::AreEqual(number, bench.Last<Encoding::AskSignWithRootKey>().number);
    bench.Answer({.stage = DeskStage::Touch, .step = 1, .stepCount = 1});

    // Once it is begun, how it goes is asked, and silence there is waited out too.
    bench.Wait();
    (void)bench.Last<Encoding::AskRootKeyProgress>();
    bench.Refuse(PCode::Outcome::TimedOut);
    bench.Wait();
    (void)bench.Last<Encoding::AskRootKeyProgress>();
    bench.Answer({.stage = DeskStage::Done, .signatures = {1}});
    Assert::IsTrue(bench.signatures.has_value());
  }

  TEST_METHOD(ADeskThatStaysSilentIsGivenUpAndToldSo)
  {
    Bench bench;
    bench.Make();
    const std::uint64_t number = bench.Number();
    for (std::uint32_t round = 1; round < BrokerRootKeys::UNANSWERED_MAX; ++round)
    {
      bench.Refuse(PCode::Outcome::TimedOut);
      Assert::IsTrue(bench.said.empty());
      bench.Wait();
    }
    bench.Refuse(PCode::Outcome::TimedOut);
    Assert::AreEqual(std::size_t{1}, bench.said.size());
    Assert::IsTrue(bench.said[0].stage == RootKeyStage::NotPossible);
    Assert::AreEqual(number, bench.Last<Encoding::AskGiveUpRootKey>().number, L"the desk may have begun it all the same");
    Assert::AreEqual(std::uint64_t{0}, bench.keys.NextNanoseconds());
  }

  TEST_METHOD(ARefusalEndsItAtOnce)
  {
    Bench bench;
    bench.Make();
    bench.Refuse(PCode::Outcome::Rejected);
    Assert::AreEqual(std::size_t{1}, bench.said.size());
    Assert::IsTrue(bench.said[0].stage == RootKeyStage::NotPossible);
    (void)bench.Last<Encoding::AskGiveUpRootKey>();
  }

  TEST_METHOD(AnAnswerUnderAnotherNumberOrOfAnotherKindEndsIt)
  {
    Bench bench;
    bench.Sign();
    bench.Answer({.number = bench.Number() + 1, .stage = DeskStage::Done, .signatures = {1}});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::NotPossible);
    Assert::IsFalse(bench.signatures.has_value());

    Bench other;
    other.Sign();
    other.Answer(Encoding::RootKeyResult{Encoding::RootKeysHere{}}, 0);
    Assert::IsTrue(other.said.back().stage == RootKeyStage::NotPossible);
  }

  TEST_METHOD(ABrokerThatKnowsNothingOfItAnyMoreEndsItAndAnEntryMayBeLeft)
  {
    Bench bench;
    bench.Make();
    bench.Answer({.stage = DeskStage::Touch, .step = 2, .stepCount = 3, .mayLeaveEntry = true});
    bench.Wait();
    bench.Answer({.stage = DeskStage::Nothing});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::NotAnswered);
    Assert::IsTrue(bench.said.back().mayLeaveEntry);
  }

  TEST_METHOD(GivingUpTellsTheDeskAndWhatStillComesIsForNobody)
  {
    Bench bench;
    bench.Sign();
    const std::uint64_t number = bench.Number();
    bench.Answer({.stage = DeskStage::Touch, .step = 1, .stepCount = 1});
    bench.Wait();
    bench.keys.GiveUp();
    Assert::AreEqual(number, bench.Last<Encoding::AskGiveUpRootKey>().number);
    Assert::AreEqual(std::uint64_t{0}, bench.keys.NextNanoseconds());

    // The answer to the question that was on its way.
    Encoding::RootKeyResult late{Encoding::RootKeyProgress{.number = number, .stage = DeskStage::Done, .signatures = {1}}};
    bench.Answer(late, 1);
    Assert::AreEqual(std::size_t{1}, bench.said.size());
    Assert::IsFalse(bench.signatures.has_value());

    bench.keys.GiveUp();
    bench.keys.GoOn();
    Assert::AreEqual(std::size_t{3}, bench.asked.size(), L"nothing is under way");
  }

  TEST_METHOD(GoingOnTellsTheDeskAndAnOlderAnswerDoesNotAskForTheSwapAgain)
  {
    Bench bench;
    bench.Make();
    const std::uint64_t number = bench.Number();
    bench.Answer({.stage = DeskStage::SwapKeys, .rootKey = ROOT_KEY, .step = 1, .stepCount = 3});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::SwapKeys);
    bench.Wait(); // asks how it goes: place 1
    bench.keys.GoOn();
    Assert::AreEqual(number, bench.Last<Encoding::AskGoOnWithRootKey>().number);

    // What the desk said before it heard of the swap.
    Encoding::RootKeyResult before{
      Encoding::RootKeyProgress{.number = number, .stage = DeskStage::SwapKeys, .rootKey = ROOT_KEY, .step = 1, .stepCount = 3}};
    bench.Answer(before, 1);
    Assert::AreEqual(std::size_t{1}, bench.said.size());
    Encoding::RootKeyResult after{Encoding::RootKeyProgress{.number = number, .stage = DeskStage::Touch, .step = 2, .stepCount = 3}};
    bench.Answer(after, 2);
    Assert::AreEqual(std::size_t{2}, bench.said.size());
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::Touch);

    // A swap that is asked for after that is said.
    bench.Wait();
    bench.Answer({.stage = DeskStage::SwapKeys, .rootKey = ROOT_KEY, .step = 2, .stepCount = 3});
    Assert::IsTrue(bench.said.back().stage == RootKeyStage::SwapKeys);
  }

  TEST_METHOD(EachBeginningHasAHigherNumberAndNoneIsZero)
  {
    Bench bench;
    bench.now = 0;
    bench.Sign();
    const std::uint64_t first = bench.Number();
    Assert::IsTrue(first != 0);
    bench.keys.GiveUp();
    bench.Sign();
    const std::uint64_t second = bench.Number();
    Assert::IsTrue(second > first);

    // A runtime that starts later on the same machine begins above whatever the one before it used.
    Bench later;
    later.now = START;
    later.Sign();
    Assert::IsTrue(later.Number() > second);
  }

  TEST_METHOD(ANewBeginningTakesThePlaceOfTheOneBeforeIt)
  {
    Bench bench;
    bench.Sign();
    const std::uint64_t first = bench.Number();
    bench.Make();
    Assert::IsTrue(bench.Number() > first);
    Encoding::RootKeyResult old{Encoding::RootKeyProgress{.number = first, .stage = DeskStage::Done, .signatures = {1}}};
    bench.Answer(old, 0);
    Assert::IsTrue(bench.said.empty());
    Assert::IsFalse(bench.signatures.has_value());
  }

  TEST_METHOD(WhoeverIsToldMayGiveItUpOrBeginAnother)
  {
    Bench bench;
    std::uint32_t told = 0;
    bench.keys.Sign(ROOT_KEY, RuntimeServiceCore::SignedKind::KeyEvent, std::vector<std::uint8_t>{1},
                    [&](const RootKeyProgress&, const std::vector<std::uint8_t>*)
                    {
                      ++told;
                      bench.keys.GiveUp();
                    });
    bench.Answer({.stage = DeskStage::Touch, .step = 1, .stepCount = 1});
    Assert::AreEqual(1U, told);
    Assert::AreEqual(std::uint64_t{0}, bench.keys.NextNanoseconds());

    Bench other;
    other.keys.Sign(ROOT_KEY, RuntimeServiceCore::SignedKind::KeyEvent, std::vector<std::uint8_t>{1},
                    [&](const RootKeyProgress& _progress, const std::vector<std::uint8_t>*)
                    {
                      if (_progress.stage == RootKeyStage::NotPrepared)
                      {
                        other.Sign();
                      }
                    });
    other.Answer({.stage = DeskStage::Failed, .trouble = RootKeyTrouble::NotPrepared});
    (void)other.Last<Encoding::AskSignWithRootKey>();
    other.Answer({.stage = DeskStage::Done, .signatures = {6}});
    Assert::IsTrue(other.signatures == std::vector<std::uint8_t>{6});
  }

  TEST_METHOD(AGoingOnThatGotLostIsAskedForAgain)
  {
    Bench bench;
    RuntimeServiceCore::RootKeyDesk desk({.onChanged = [] {}, .say = [](const std::string&, bool) {}}, &bench.keys);
    desk.Make(false, [](const Encoding::KeyGroup&) {});
    const Encoding::RootKeyProgress swap{.stage = DeskStage::SwapKeys, .step = 2, .stepCount = 7};
    bench.Answer(swap);
    const std::optional<Views::ShownKeyStep> first = desk.Shown();
    Assert::IsTrue(first.has_value() && first->stage == RootKeyStage::SwapKeys);
    desk.GoOn();
    (void)bench.Last<Encoding::AskGoOnWithRootKey>();
    bench.Refuse(PCode::Outcome::TimedOut); // the desk never heard of it
    for (int looks = 0; looks < 100; ++looks)
    {
      bench.Wait();
      (void)bench.Last<Encoding::AskRootKeyProgress>();
      bench.Answer(swap);
    }
    const std::optional<Views::ShownKeyStep> last = desk.Shown();
    Assert::IsTrue(last.has_value() && last->stage == RootKeyStage::SwapKeys,
                   L"the page asks for a touch, and the broker waits for the swap");
  }

  TEST_METHOD(AnswersInAnyOrderNeverSayAnythingAfterTheEnd)
  {
    // Random orders of answers, refusals, time and what the person does, against what RootKeys.h promises.
    std::uint64_t seed = 1;
    const auto draw = [&seed](std::uint64_t _below)
    {
      seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
      return (seed >> 33u) % _below;
    };
    for (int round = 0; round < 3000; ++round)
    {
      Bench bench;
      std::uint64_t current = 0;
      bool isOver = true;
      std::uint64_t begun = 0;
      const auto onSaid = [&](std::uint64_t _which, RootKeyStage _stage)
      {
        Assert::IsTrue(_which == current && !isOver, L"said after its end, or for another");
        isOver = _stage != RootKeyStage::Touch && _stage != RootKeyStage::SwapKeys;
      };
      std::vector<bool> isAnswered;
      for (int step = 0; step < 60; ++step)
      {
        switch (draw(8))
        {
        case 0:
          current = ++begun;
          isOver = false;
          if (draw(2) == 0)
          {
            bench.keys.Make(false,
                            [&, which = current](const RootKeyProgress& _p, const Encoding::KeyGroup* _made)
                            {
                              Assert::IsTrue((_made != nullptr) == (_p.stage == RootKeyStage::Done));
                              onSaid(which, _p.stage);
                            });
          }
          else
          {
            bench.keys.Sign(ROOT_KEY, RuntimeServiceCore::SignedKind::KeyEvent, std::vector<std::uint8_t>{1},
                            [&, which = current](const RootKeyProgress& _p, const std::vector<std::uint8_t>* _signed)
                            {
                              Assert::IsTrue((_signed != nullptr) == (_p.stage == RootKeyStage::Done));
                              onSaid(which, _p.stage);
                            });
          }
          break;
        case 1:
          bench.keys.GoOn();
          break;
        case 2:
          if (draw(4) == 0)
          {
            bench.keys.GiveUp();
            isOver = true;
          }
          break;
        case 3:
          bench.Wait(draw(2 * AGAIN));
          break;
        default:
          isAnswered.resize(bench.asked.size(), false);
          if (!bench.asked.empty())
          {
            const std::size_t place = draw(bench.asked.size());
            if (!isAnswered[place])
            {
              isAnswered[place] = true;
              const auto then = bench.asked[place].then;
              if (draw(4) == 0)
              {
                then({.outcome = draw(2) == 0 ? PCode::Outcome::Busy : PCode::Outcome::TimedOut, .detail = 0, .body = {}}, nullptr);
              }
              else
              {
                const std::uint64_t number = std::visit(
                  [](const auto& _r) -> std::uint64_t
                  {
                    if constexpr (requires { _r.number; })
                    {
                      return _r.number;
                    }
                    else
                    {
                      return 0;
                    }
                  },
                  bench.asked[place].request);
                Encoding::RootKeyProgress progress{.number = number, .stage = static_cast<DeskStage>(1 + draw(5))};
                if (progress.stage == DeskStage::Done)
                {
                  draw(2) == 0 ? void(progress.made = Encoding::KeyGroup{}) : void(progress.signatures = {1});
                }
                const Encoding::RootKeyResult result{progress};
                then({.outcome = PCode::Outcome::Done, .detail = 0, .body = {}}, &result);
              }
            }
          }
          break;
        }
        Assert::IsTrue(!isOver || bench.keys.NextNanoseconds() == 0, L"it asks on after its end");
      }
      // Whatever came, an ask that is under way either waits for an answer or has a time.
      isAnswered.resize(bench.asked.size(), false);
      if (!isOver && bench.keys.NextNanoseconds() == 0)
      {
        Assert::IsTrue(std::ranges::find(isAnswered, false) != isAnswered.end(), L"it hangs");
      }
    }
  }

  TEST_METHOD(EachKindIsAskedForAsItself)
  {
    using RuntimeServiceCore::SignedKind;
    for (const auto& [kind, asked] : {std::pair{SignedKind::KeyEvent, Encoding::RootKeySigns::KeyEvent},
                                      std::pair{SignedKind::Approval, Encoding::RootKeySigns::Approval},
                                      std::pair{SignedKind::BackupPermit, Encoding::RootKeySigns::BackupPermit}})
    {
      Bench bench;
      bench.keys.Sign(ROOT_KEY, kind, std::vector<std::uint8_t>{1}, [](const RootKeyProgress&, const std::vector<std::uint8_t>*) {});
      Assert::IsTrue(bench.Last<Encoding::AskSignWithRootKey>().kind == asked, L"another kind is asked for");
    }
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
