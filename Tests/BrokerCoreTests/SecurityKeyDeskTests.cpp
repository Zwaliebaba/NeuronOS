// Tests/BrokerCoreTests/SecurityKeyDeskTests.cpp
//
// Root keys on security keys, from the runtime's side of a whole broker (ADR-146): the person makes one and signs with it, and
// the broker asks for no signature on anything it did not prepare. The launcher and the asking process are the test's, and
// the security keys are ones that everybody knows.
#include "pch.h"
#include "BrokerCore/IdentityDesk.h"
#include "BrokerCore/PreparedRecords.h"
#include "BrokerCore/RootKeyMaker.h"
#include "Crypto/HashKind.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RootKeyDesk.h"
#include "Tests/BrokerCoreTests/BackupScene.h"
#include "Tests/BrokerCoreTests/KnownSecurityKey.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using Encoding::RootKeyProgress;
using Encoding::RootKeySigns;
using Encoding::RootKeyStage;
using Encoding::RootKeyTrouble;
using PCode::Outcome;

/// A device that somebody sits at, with nothing else on the network.
class Desk
{
public:
  explicit Desk(std::size_t _self = LAPTOP, bool _areSecurityKeysAccepted = true)
    : house(false, _areSecurityKeysAccepted),
      m_machine(house, {_self})
  {
  }

  Household house;

  void Start()
  {
    m_machine.Start();
    Assert::IsTrue(m_machine.RunUntil([this] { return m_machine.HasSaid("is ready"); }), L"the broker did not start");
    m_machine.Wait(SECOND / 10); // it reads its book of root keys after that, and says Busy until then
  }

  [[nodiscard]] Installation& Installed() const
  {
    return m_machine.At(0);
  }
  [[nodiscard]] Machine& Around()
  {
    return m_machine;
  }

  void PlugIn(KnownSecurityKey& _key)
  {
    Installed().securityKey = [&_key](std::span<const std::uint8_t> _ask) { return _key.Answer(_ask); };
  }

  [[nodiscard]] Encoding::OwnerAnswer AskDesk(Encoding::OwnerDesk _desk, Bytes&& _body)
  {
    const auto answer = m_machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = _desk, .body = std::move(_body)})});
    Assert::IsTrue(answer.outcome == Outcome::Done);
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  [[nodiscard]] Encoding::RootKeyResult Ask(const Encoding::RootKeyRequest& _request)
  {
    const Encoding::OwnerAnswer answer = AskDesk(Encoding::OwnerDesk::RootKeys, *Encoding::WriteRootKeyRequest(_request));
    Assert::IsTrue(answer.outcome == Outcome::Done);
    return *Encoding::ReadRootKeyResult(answer.body);
  }
  [[nodiscard]] RootKeyProgress Progress(const Encoding::RootKeyRequest& _request)
  {
    return std::get<RootKeyProgress>(Ask(_request));
  }
  /// Asks for something and then how it goes, until the person has something to do or it is over.
  [[nodiscard]] RootKeyProgress Settled(const Encoding::RootKeyRequest& _request)
  {
    RootKeyProgress progress = Progress(_request);
    for (int looks = 0; looks < 100 && progress.stage == RootKeyStage::Touch; ++looks)
    {
      m_machine.Wait(SECOND / 10);
      progress = Progress(Encoding::AskRootKeyProgress{progress.number});
    }
    return progress;
  }
  [[nodiscard]] std::vector<Hash256> RootKeysHere()
  {
    return std::get<Encoding::RootKeysHere>(Ask(Encoding::AskRootKeysHere{})).rootKeys;
  }
  [[nodiscard]] Encoding::KeyGroup Made(std::uint64_t _number)
  {
    const RootKeyProgress made = Settled(Encoding::AskMakeRootKey{.number = _number});
    Assert::IsTrue(made.stage == RootKeyStage::Done && made.made.has_value(), L"no root key was made");
    return made.made.value_or(Encoding::KeyGroup{});
  }

  // ── The identity's desk ──

  [[nodiscard]] std::optional<Bytes> Prepared(const Encoding::AskPrepare& _asked)
  {
    const Encoding::OwnerAnswer answer = AskDesk(Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(_asked));
    return answer.outcome == Outcome::Done
             ? std::optional(std::get<Encoding::EventPrepared>(*Encoding::ReadIdentityResult(answer.body)).event)
             : std::nullopt;
  }
  [[nodiscard]] bool Counts(const Bytes& _event, const Bytes& _signatures)
  {
    const Encoding::OwnerAnswer answer = AskDesk(
      Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(Encoding::AskSubmit{{.record = _event, .signatures = _signatures}}));
    return answer.outcome == Outcome::Done && std::get<Encoding::EventSubmitted>(*Encoding::ReadIdentityResult(answer.body)).counts;
  }
  /// The new root key takes the place of the second one, whose holder has the first one sign for it.
  void Replace(const Encoding::KeyGroup& _added)
  {
    const auto event = Prepared(
      {.rootKey = house.rootKeys[0].Name(), .wish = Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = _added}});
    Assert::IsTrue(event.has_value());
    Assert::IsTrue(Counts(Held(event), house.rootKeys[0].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, Held(event)))));
  }
  /// An event that anyone may wish for and that changes nothing else.
  [[nodiscard]] Bytes PreparedFloor(const Encoding::KeyGroup& _rootKey, std::uint64_t _floor = WALL_START - DAY)
  {
    return Held(Prepared({.rootKey = *Encoding::NameOf(_rootKey), .wish = Encoding::LowerTimeFloor{_floor}}));
  }

  [[nodiscard]] Encoding::RootKeyBook Kept() const
  {
    const auto& values = Installed().store.brokerValues;
    const auto kept = values.find(Encoding::KEPT_ROOT_KEY_BOOK);
    return kept == values.end() ? Encoding::RootKeyBook{} : *Encoding::ReadRootKeyBook(kept->second);
  }

private:
  Machine m_machine;
};

[[nodiscard]] Encoding::AskSignWithRootKey ToSign(std::uint64_t _number, const Encoding::KeyGroup& _rootKey, const Bytes& _event)
{
  return {.number = _number, .rootKey = *Encoding::NameOf(_rootKey), .kind = RootKeySigns::KeyEvent, .record = _event};
}

void RequireFailed(const RootKeyProgress& _progress, RootKeyTrouble _trouble)
{
  Assert::IsTrue(_progress.stage == RootKeyStage::Failed && _progress.trouble == _trouble);
}

} // namespace

TEST_CLASS(SecurityKeyDeskTests)
{
public:
  TEST_METHOD(ASecurityKeyIsMadeARootKeyAndSignsAsOne)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    Assert::IsTrue(desk.RootKeysHere().empty()); // the household's are in software
    const Encoding::KeyGroup made = desk.Made(1);
    Assert::AreEqual<std::size_t>(BrokerCore::ROOT_KEY_MAKING_STEPS, key.uses.size());
    Assert::IsTrue(std::ranges::all_of(key.uses, &KnownSecurityKey::Use::isPinAsked));
    // It is in the book before anybody was told, and is no root key before one that stands says so.
    Assert::AreEqual<std::size_t>(1, desk.Kept().keys.size());
    Assert::IsTrue(desk.RootKeysHere().empty());
    desk.Replace(made);
    Assert::IsTrue(desk.RootKeysHere() == std::vector{*Encoding::NameOf(made)});

    const Bytes event = desk.PreparedFloor(made);
    const RootKeyProgress done = desk.Settled(ToSign(2, made, event));
    Assert::IsTrue(done.stage == RootKeyStage::Done && !done.made);
    Assert::IsTrue(key.uses.back().isPinAsked && key.uses.back().namedCount == 1);
    Assert::IsTrue(desk.Counts(event, done.signatures));
    Assert::AreEqual<std::size_t>(0, desk.Installed().openAskCount);
  }

  /// The third and the fifth step make the credentials that give secrets (ADR-146).
  TEST_METHOD(ASecurityKeyThatMayGiveASecretWithoutThePinBecomesNoRootKey)
  {
    for (const std::uint8_t level : {std::uint8_t{1}, std::uint8_t{2}})
    {
      Desk desk;
      desk.Start();
      KnownSecurityKey key(1);
      key.secretLevel = level;
      desk.PlugIn(key);
      const RootKeyProgress ended = desk.Settled(Encoding::AskMakeRootKey{.number = 1});
      RequireFailed(ended, RootKeyTrouble::NotRight);
      Assert::IsTrue(ended.mayLeaveEntry, L"the credential that signs was made before");
      Assert::IsTrue(desk.Kept().keys.empty());
    }
  }

  TEST_METHOD(OnlyWhatTheBrokerPreparedIsSigned)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    const Encoding::KeyGroup made = desk.Made(1);
    // Not before it is a root key, whatever is asked.
    RequireFailed(desk.Settled(ToSign(2, made, {1, 2, 3})), RootKeyTrouble::NotPrepared);
    desk.Replace(made);
    const std::size_t uses = key.uses.size();
    Bytes event = desk.PreparedFloor(made);
    const Bytes forOther = desk.PreparedFloor(desk.house.rootKeys[0].Group());
    // Another record, a prepared one as another kind, one that was prepared for another root key, and a key in software.
    Bytes changed = event;
    changed.back() ^= 1u;
    RequireFailed(desk.Settled(ToSign(3, made, changed)), RootKeyTrouble::NotPrepared);
    Encoding::AskSignWithRootKey asApproval = ToSign(4, made, event);
    asApproval.kind = RootKeySigns::Approval;
    RequireFailed(desk.Settled(asApproval), RootKeyTrouble::NotPrepared);
    RequireFailed(desk.Settled(ToSign(5, made, forOther)), RootKeyTrouble::NotPrepared);
    RequireFailed(desk.Settled(ToSign(6, desk.house.rootKeys[0].Group(), forOther)), RootKeyTrouble::NotPrepared);
    Assert::AreEqual(uses, key.uses.size(), L"a security key was asked");
  }

  TEST_METHOD(AnApprovalThatTheBrokerDraftedTakesATouchAlone)
  {
    Desk desk(CENTER); // which decides about the task
    desk.Start();
    desk.Around().ReadLogOf(0, desk.house.devices[LAPTOP].name);
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    const Encoding::KeyGroup made = desk.Made(1);
    desk.Replace(made);
    const Encoding::OwnerAnswer answer =
      desk.AskDesk(Encoding::OwnerDesk::Tasks,
                   *Encoding::WriteTaskRequest(Encoding::DraftApproval{
                     .task = desk.house.otherTask, .rootKey = *Encoding::NameOf(made), .body = Encoding::MarkNotSensitive{}}));
    Assert::IsTrue(answer.outcome == Outcome::Done);
    const Bytes approval = std::get<Encoding::ApprovalDrafted>(*Encoding::ReadTaskAnswer(answer.body)).approval;
    const RootKeyProgress done = desk.Settled(
      Encoding::AskSignWithRootKey{.number = 2, .rootKey = *Encoding::NameOf(made), .kind = RootKeySigns::Approval, .record = approval});
    Assert::IsTrue(done.stage == RootKeyStage::Done);
    Assert::IsFalse(key.uses.back().isPinAsked);
    const Encoding::OwnerAnswer given = desk.AskDesk(
      Encoding::OwnerDesk::Tasks, *Encoding::WriteTaskRequest(Encoding::GiveApproval{.approval = approval, .signatures = done.signatures}));
    Assert::IsTrue(given.outcome == Outcome::Done);
  }

  TEST_METHOD(OneSecurityKeyIsNoTwoRootKeys)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    desk.Replace(desk.Made(1));
    RequireFailed(desk.Settled(Encoding::AskMakeRootKey{.number = 2}), RootKeyTrouble::AlreadyYours);
    KnownSecurityKey other(2);
    desk.PlugIn(other);
    static_cast<void>(desk.Made(3));
  }

  TEST_METHOD(ADeviceThatDoesNotKnowTheIdAsksForItFirst)
  {
    Desk desk;
    KnownSecurityKey key(1);
    // Made at another device: the log names it, and this device knows nothing more.
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[1].Name(), .addedKey = group});
    desk.Installed().store = StoreStandIn(desk.house, LAPTOP);
    desk.Start();
    desk.PlugIn(key);

    KnownSecurityKey fresh(2);
    RootKeyProgress progress = desk.Settled(Encoding::AskMakeRootKey{.number = 1});
    Assert::IsTrue(progress.stage == RootKeyStage::SwapKeys && progress.step == 2 && progress.stepCount == 7);
    Assert::IsFalse(progress.mayLeaveEntry); // nothing was made so far
    Assert::IsTrue(key.uses.back().namedCount == 0 && key.uses.back().isPinAsked);
    desk.PlugIn(fresh);
    progress = desk.Settled(Encoding::AskGoOnWithRootKey{.number = 1});
    Assert::IsTrue(progress.stage == RootKeyStage::Done);
    // Both are in the book now. The ID that was learned is proven by nothing so far, so that key is asked first once more,
    // and it is the one that is in.
    Assert::AreEqual<std::size_t>(2, desk.Kept().keys.size());
    desk.PlugIn(key);
    progress = desk.Settled(Encoding::AskMakeRootKey{.number = 2});
    Assert::IsTrue(progress.stage == RootKeyStage::SwapKeys);
    RequireFailed(desk.Settled(Encoding::AskGoOnWithRootKey{.number = 2}), RootKeyTrouble::AlreadyYours);
    // Once it signed at an ask that named the ID, the ID is known, and nobody is asked first.
    Assert::IsTrue(desk.Settled(ToSign(3, group, desk.PreparedFloor(group))).stage == RootKeyStage::Done);
    Assert::AreEqual<std::size_t>(1, key.uses.back().namedCount);
    RequireFailed(desk.Settled(Encoding::AskMakeRootKey{.number = 4}), RootKeyTrouble::AlreadyYours);
  }

  TEST_METHOD(ASignatureTellsTheIdAndTheNextOneNamesIt)
  {
    Desk desk;
    KnownSecurityKey key(1);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[1].Name(), .addedKey = group});
    desk.Installed().store = StoreStandIn(desk.house, LAPTOP);
    desk.Start();
    desk.PlugIn(key);
    Assert::IsTrue(desk.Settled(ToSign(1, group, desk.PreparedFloor(group))).stage == RootKeyStage::Done);
    Assert::AreEqual<std::size_t>(0, key.uses.back().namedCount);
    Assert::IsTrue(desk.Settled(ToSign(2, group, desk.PreparedFloor(group))).stage == RootKeyStage::Done);
    Assert::AreEqual<std::size_t>(1, key.uses.back().namedCount);
    Assert::AreEqual<std::size_t>(1, desk.Kept().keys.size());
    // It is no root key that was made here, though the book has it.
    Assert::IsFalse(desk.Kept().keys[0].recovery.has_value());
  }

  TEST_METHOD(ANumberIsOneAskAndAnotherEndsIt)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    desk.Installed().isNobodyTouching = true;
    Assert::IsTrue(desk.Progress(Encoding::AskMakeRootKey{.number = 1}).stage == RootKeyStage::Touch);
    Assert::IsTrue(desk.Progress(Encoding::AskRootKeyProgress{.number = 1}).mayLeaveEntry); // whoever gives up now is told
    desk.Around().Wait(SECOND);
    Assert::AreEqual<std::size_t>(1, desk.Installed().openAskCount);
    // The same again is the same one, and a number nobody gave has nothing.
    Assert::IsTrue(desk.Progress(Encoding::AskMakeRootKey{.number = 1}).stage == RootKeyStage::Touch);
    Assert::IsTrue(desk.Progress(Encoding::AskRootKeyProgress{.number = 9}).stage == RootKeyStage::Nothing);
    Assert::IsTrue(desk.Progress(Encoding::AskGiveUpRootKey{.number = 9}).stage == RootKeyStage::Nothing);
    Assert::IsTrue(desk.Progress(Encoding::AskGoOnWithRootKey{.number = 1}).stage == RootKeyStage::Touch);
    desk.Around().Wait(SECOND);
    Assert::AreEqual<std::size_t>(1, desk.Installed().openAskCount);

    Assert::IsTrue(desk.Progress(Encoding::AskMakeRootKey{.number = 2}).stage == RootKeyStage::Touch);
    Assert::IsTrue(desk.Progress(Encoding::AskRootKeyProgress{.number = 1}).stage == RootKeyStage::Nothing);
    desk.Around().Wait(SECOND);
    Assert::AreEqual<std::size_t>(1, desk.Installed().openAskCount, L"the window of the first one stands");
    Assert::IsTrue(desk.Progress(Encoding::AskGiveUpRootKey{.number = 2}).stage == RootKeyStage::Nothing);
    desk.Around().Wait(SECOND);
    Assert::AreEqual<std::size_t>(0, desk.Installed().openAskCount);
    Assert::IsTrue(desk.Kept().keys.empty());
  }

  TEST_METHOD(AnIdentityThatDoesNotAcceptSecurityKeysGetsNone)
  {
    // It could sign key events, and then no approval and no permit to read a backup.
    Desk desk(LAPTOP, false);
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    RequireFailed(desk.Settled(Encoding::AskMakeRootKey{.number = 1}), RootKeyTrouble::NotAccepted);
    Assert::IsTrue(key.uses.empty());
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    Assert::IsFalse(desk
                      .Prepared({.rootKey = desk.house.rootKeys[0].Name(),
                                 .wish = Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[1].Name(), .addedKey = group}})
                      .has_value());
  }

  TEST_METHOD(ARootKeyThatIsNotKeptIsNone)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    desk.Installed().store.refusedKeptValue = Encoding::KEPT_ROOT_KEY_BOOK;
    const RootKeyProgress progress = desk.Settled(Encoding::AskMakeRootKey{.number = 1});
    RequireFailed(progress, RootKeyTrouble::NotKept);
    Assert::IsTrue(progress.mayLeaveEntry); // three entries of today stand on that security key
    Assert::IsTrue(desk.Kept().keys.empty());
    // In no log, so the same security key can be made one now.
    static_cast<void>(desk.Made(2));
  }

  TEST_METHOD(TheBookOutlivesTheBroker)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    const Encoding::KeyGroup made = desk.Made(1);
    desk.Replace(made);
    desk.Around().CutPower();
    desk.Start();
    Assert::IsTrue(desk.Progress(Encoding::AskRootKeyProgress{.number = 1}).stage == RootKeyStage::Nothing);
    Assert::IsTrue(desk.Settled(ToSign(2, made, desk.PreparedFloor(made))).stage == RootKeyStage::Done);
    Assert::AreEqual<std::size_t>(1, key.uses.back().namedCount);
  }

  TEST_METHOD(ReviewABookThatThisBrokerCannotReadIsNotWrittenOver)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    const Encoding::KeyGroup made = desk.Made(1);
    desk.Replace(made);
    desk.Around().CutPower();
    // A newer NeuronCore wrote it. The IDs of the two credentials that give secrets are nowhere else.
    Bytes& kept = desk.Installed().store.brokerValues[Encoding::KEPT_ROOT_KEY_BOOK];
    Assert::IsTrue(kept[0] == 1 || kept[1] == 1);
    kept[kept[0] == 1 ? 0 : 1] = 2;
    const Bytes newer = kept;
    Assert::IsFalse(Encoding::ReadRootKeyBook(newer).has_value());
    desk.Start();
    Assert::IsTrue(desk.Settled(ToSign(2, made, desk.PreparedFloor(made))).stage == RootKeyStage::Done);
    Assert::IsTrue(desk.Installed().store.brokerValues[Encoding::KEPT_ROOT_KEY_BOOK] == newer, L"the book was written over");
  }

  TEST_METHOD(ReviewAFalseIdOfOneAnswerDoesNotEndARootKey)
  {
    Desk desk;
    KnownSecurityKey key(1);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[1].Name(), .addedKey = group});
    desk.Installed().store = StoreStandIn(desk.house, LAPTOP);
    desk.Start();
    // Whoever has the asking process once, puts another ID beside a signature that holds. Nothing signs the ID.
    desk.Installed().securityKey = [&key](std::span<const std::uint8_t> _ask)
    {
      const Bytes honest = key.Answer(_ask);
      auto answer = Encoding::ReadSecurityKeyAnswer(honest);
      const Bytes falseId(16, 0xEE);
      answer->credential = falseId;
      Bytes changed(Encoding::SECURITY_KEY_ANSWER_BYTES);
      Assert::IsTrue(Encoding::WriteSecurityKeyAnswer(*answer, std::span(changed).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
      return changed;
    };
    Assert::IsTrue(desk.Settled(ToSign(1, group, desk.PreparedFloor(group))).stage == RootKeyStage::Done);
    // From now on all is honest, and the broker starts again too.
    desk.PlugIn(key);
    desk.Around().CutPower();
    desk.Start();
    bool isSigned = false;
    for (std::uint64_t number = 2; number < 5 && !isSigned; ++number)
    {
      isSigned = desk.Settled(ToSign(number, group, desk.PreparedFloor(group))).stage == RootKeyStage::Done;
    }
    Assert::IsTrue(isSigned, L"this root key never signs here again");
  }

  TEST_METHOD(ASwitchIsSignedByTheSecurityKeysItNamesAndByOneThatStandsNoMore)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    const Encoding::KeyGroup first = desk.Made(1);
    desk.Replace(first);
    // A forger signs as the root key in software, and puts a key of their own in the place of the security key.
    const TestKey forgers(66);
    const Bytes replacement =
      Held(desk.Prepared({.rootKey = desk.house.rootKeys[0].Name(),
                          .wish = Encoding::ReplaceRootKey{.removedKey = *Encoding::NameOf(first), .addedKey = forgers.Group()}}));
    const Hash256 replacementName = Crypto::HashOf(Crypto::HashKind::KeyEvent, replacement);
    Assert::IsTrue(desk.Counts(replacement, desk.house.rootKeys[0].Sign(replacementName)));
    Assert::IsTrue(desk.RootKeysHere().empty());
    // The first key stands no more, and the second is made here and is in no log. Neither signs an event like any other.
    KnownSecurityKey other(2);
    desk.PlugIn(other);
    const Encoding::KeyGroup second = desk.Made(2);
    RequireFailed(desk.Settled(ToSign(3, second, desk.PreparedFloor(desk.house.rootKeys[0].Group()))), RootKeyTrouble::NotPrepared);
    Assert::IsFalse(desk.Prepared({.rootKey = *Encoding::NameOf(first), .wish = Encoding::LowerTimeFloor{WALL_START - DAY}}).has_value());

    // The switch names both, and its past is the one in which the first still stood.
    std::vector<Encoding::KeyGroup> named{first, second};
    std::ranges::sort(named, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
    const Encoding::OwnerAnswer answer = desk.AskDesk(
      Encoding::OwnerDesk::Identity,
      *Encoding::WriteIdentityRequest(Encoding::AskPrepare{.rootKey = *Encoding::NameOf(first),
                                                           .wish = Encoding::SwitchWish{.fallbackKey = TestKey(3).Group(),
                                                                                        .rootKeys = named,
                                                                                        .nextFallbackCommitment = TestKey(9).Name(),
                                                                                        .notYours = {replacementName}}}));
    Assert::IsTrue(answer.outcome == Outcome::Done, L"the switch was not prepared");
    const Bytes event = std::get<Encoding::SwitchPrepared>(*Encoding::ReadIdentityResult(answer.body)).event;
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, event);
    // Changed by one bit it is no switch that the broker prepared.
    Bytes changed = event;
    changed.back() ^= 1u;
    RequireFailed(desk.Settled(ToSign(4, second, changed)), RootKeyTrouble::NotPrepared);
    const RootKeyProgress bySecond = desk.Settled(ToSign(5, second, event));
    Assert::IsTrue(bySecond.stage == RootKeyStage::Done, L"the new root key did not sign the switch");
    Assert::IsTrue(other.uses.back().isPinAsked && other.uses.back().namedCount == 1);
    desk.PlugIn(key);
    const RootKeyProgress byFirst = desk.Settled(ToSign(6, first, event));
    Assert::IsTrue(byFirst.stage == RootKeyStage::Done, L"the root key of the past did not sign the switch");

    Encoding::SignatureRecord beside = *Encoding::ReadSignatureRecord(TestKey(3).Sign(name));
    beside.groups.push_back(Encoding::ReadSignatureRecord(byFirst.signatures)->groups.front());
    std::ranges::sort(beside.groups, {}, &Encoding::GroupSignature::keyGroup);
    const Encoding::OwnerAnswer taken =
      desk.AskDesk(Encoding::OwnerDesk::Identity,
                   *Encoding::WriteIdentityRequest(Encoding::AskSubmitSwitch{
                     .event = {.record = event, .signatures = *Encoding::WriteSignatureRecord(beside)}, .shown = bySecond.signatures}));
    Assert::IsTrue(taken.outcome == Outcome::Done && std::get<Encoding::EventSubmitted>(*Encoding::ReadIdentityResult(taken.body)).counts,
                   L"the switch does not count");
    std::vector<Hash256> names{*Encoding::NameOf(first), *Encoding::NameOf(second)};
    std::ranges::sort(names);
    Assert::IsTrue(desk.RootKeysHere() == names);
  }

  TEST_METHOD(ReviewARootKeyThatWasReplacedSignsNoEventFromBefore)
  {
    Desk desk;
    desk.Start();
    KnownSecurityKey key(1);
    desk.PlugIn(key);
    const Encoding::KeyGroup first = desk.Made(1);
    desk.Replace(first);
    // Prepared while it stood, and not signed. Then the other root key replaces it.
    const Bytes old =
      Held(desk.Prepared({.rootKey = *Encoding::NameOf(first),
                          .wish = Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[0].Name(), .addedKey = TestKey(67).Group()}}));
    const Bytes replacement =
      Held(desk.Prepared({.rootKey = desk.house.rootKeys[0].Name(),
                          .wish = Encoding::ReplaceRootKey{.removedKey = *Encoding::NameOf(first), .addedKey = TestKey(66).Group()}}));
    Assert::IsTrue(desk.Counts(replacement, desk.house.rootKeys[0].Sign(Crypto::HashOf(Crypto::HashKind::KeyEvent, replacement))));
    Assert::IsTrue(desk.RootKeysHere().empty());
    const std::size_t uses = key.uses.size();
    const RootKeyProgress progress = desk.Settled(ToSign(2, first, old));
    if (progress.stage == RootKeyStage::Done)
    {
      static_cast<void>(desk.Counts(old, progress.signatures));
      const Encoding::OwnerAnswer events =
        desk.AskDesk(Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(Encoding::AskEvents{}));
      Assert::IsFalse(std::get<Encoding::EventsKnown>(*Encoding::ReadIdentityResult(events.body)).isContested,
                      L"it signed, and the identity is contested");
    }
    RequireFailed(progress, RootKeyTrouble::NotPrepared);
    Assert::AreEqual(uses, key.uses.size(), L"a security key was asked");
  }

  TEST_METHOD(ReviewAForgedListOfAlgorithmsDoesNotStopTheSwitchThatEndsIt)
  {
    for (const bool isForged : {false, true})
    {
      Desk desk;
      KnownSecurityKey key(1);
      const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
      desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[1].Name(), .addedKey = group});
      std::vector<Hash256> notYours;
      if (isForged)
      {
        // Whoever has the other root key puts theirs in the place of the security key, so that you can sign nothing but a
        // switch, and states a list without number 4. No desk of yours prepared either.
        notYours.push_back(
          desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = *Encoding::NameOf(group), .addedKey = TestKey(66).Group()}));
        notYours.push_back(desk.house.AddRootEvent(
          Encoding::SetAlgorithms{.algorithms = {.signing = {static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519)},
                                                 .wrapping = {Crypto::WRAP_ALGORITHM_XWING}}}));
      }
      std::ranges::sort(notYours);
      desk.Installed().store = StoreStandIn(desk.house, LAPTOP);
      desk.Start();
      desk.PlugIn(key);
      std::vector<Encoding::KeyGroup> named{group, TestKey(8).Group()};
      std::ranges::sort(named, {}, [](const Encoding::KeyGroup& _group) { return *Encoding::NameOf(_group); });
      const Encoding::OwnerAnswer answer = desk.AskDesk(
        Encoding::OwnerDesk::Identity,
        *Encoding::WriteIdentityRequest(Encoding::AskPrepare{
          .rootKey = *Encoding::NameOf(group),
          .wish = Encoding::SwitchWish{
            .fallbackKey = TestKey(3).Group(), .rootKeys = named, .nextFallbackCommitment = TestKey(9).Name(), .notYours = notYours}}));
      Assert::IsTrue(answer.outcome == Outcome::Done,
                     isForged ? L"the switch that ends the forged list is not prepared" : L"the switch without a forgery is not prepared");
    }
  }

  TEST_METHOD(ReviewASecurityKeyCanBeMadeForTheSwitchThatEndsAForgedList)
  {
    Desk desk;
    KnownSecurityKey key(1);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[1].Name(), .addedKey = group});
    desk.house.AddRootEvent(
      Encoding::SetAlgorithms{.algorithms = {.signing = {static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519)},
                                             .wrapping = {Crypto::WRAP_ALGORITHM_XWING}}});
    desk.Installed().store = StoreStandIn(desk.house, LAPTOP);
    desk.Start();
    KnownSecurityKey fresh(2);
    desk.PlugIn(fresh);
    const RootKeyProgress made = desk.Settled(Encoding::AskMakeRootKey{.number = 1, .isUnsureAllowed = true});
    Assert::IsTrue(made.stage == RootKeyStage::Done, L"no root key can be made to switch to");
  }

  TEST_METHOD(ReviewAFalseIdGoesAlsoWhenThePersonGivesUpOnThePage)
  {
    Desk desk;
    KnownSecurityKey key(1);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    WithAFalseId(desk, key, group);
    // The key stays silent at an ask that names the false ID, and the person gives up on the page each time.
    desk.Installed().isNobodyTouching = true;
    Assert::IsTrue(desk.Progress(ToSign(2, group, desk.PreparedFloor(group))).stage == RootKeyStage::Touch);
    desk.Around().Wait(SECOND);
    static_cast<void>(desk.Progress(Encoding::AskGiveUpRootKey{.number = 2}));
    desk.Around().Wait(SECOND);
    desk.Installed().isNobodyTouching = false;
    Assert::IsTrue(desk.Settled(ToSign(3, group, desk.PreparedFloor(group))).stage == RootKeyStage::Done, L"the false ID was named again");
  }

  TEST_METHOD(ReviewAFalseIdDoesNotLetOneSecurityKeyBeTwoRootKeys)
  {
    Desk desk;
    KnownSecurityKey key(1);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    WithAFalseId(desk, key, group);
    RootKeyProgress progress = desk.Settled(Encoding::AskMakeRootKey{.number = 2});
    if (progress.stage == RootKeyStage::SwapKeys)
    {
      progress = desk.Settled(Encoding::AskGoOnWithRootKey{.number = 2});
    }
    RequireFailed(progress, RootKeyTrouble::AlreadyYours);
  }

  TEST_METHOD(WithoutFixtureKeysOnlyAKeyOfThePastOrOneMadeHereBecomesARootKey)
  {
    // Every household of these tests has fixture keys, which take any key. So the rule is asked directly.
    const Hash256 yours = TestKey(1).Name();
    const Hash256 forgers = TestKey(66).Name();
    const std::vector<Hash256> stood{yours, TestKey(2).Name()};
    Assert::IsTrue(BrokerCore::MayBecomeRootKey(forgers, {}, false, true));
    Assert::IsFalse(BrokerCore::MayBecomeRootKey(forgers, {}, false, false));
    Assert::IsFalse(BrokerCore::MayBecomeRootKey(forgers, stood, false, false), L"a key that the past doesn't have was taken");
    Assert::IsTrue(BrokerCore::MayBecomeRootKey(yours, stood, false, false));
    Assert::IsTrue(BrokerCore::MayBecomeRootKey(forgers, {}, true, false)); // which the book says, and nobody else
  }

  TEST_METHOD(ReviewASecurityKeyWhoseIdWasLearnedIsKeptOutAlsoWhenThePersonGoesOnUnsure)
  {
    Desk desk;
    KnownSecurityKey key(1);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = desk.house.rootKeys[1].Name(), .addedKey = group});
    desk.Installed().store = StoreStandIn(desk.house, LAPTOP);
    desk.Start();
    desk.PlugIn(key);
    Assert::IsTrue(desk.Settled(ToSign(1, group, desk.PreparedFloor(group))).stage == RootKeyStage::Done);
    // The ID is in the book, and it is the true one. The person says that the other key isn't at hand, and has it in.
    RequireFailed(desk.Settled(Encoding::AskMakeRootKey{.number = 2, .isUnsureAllowed = true}), RootKeyTrouble::AlreadyYours);
  }

  TEST_METHOD(AMachineWithoutAnIdentitySignsToComeBackAndMakesNoRootKey)
  {
    // The household lost everything but its nodes and its root keys, which are on security keys.
    Scene lost(true);
    KnownSecurityKey key(1);
    const Encoding::KeyGroup group = BrokerCore::GroupOf(MadeElsewhere(key));
    KnownSecurityKey second(2);
    const Encoding::KeyGroup secondGroup = BrokerCore::GroupOf(MadeElsewhere(second));
    lost.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = lost.house.rootKeys[1].Name(), .addedKey = group});
    lost.house.events.push_back(
      SignedElsewhere(lost.house, key, Encoding::ReplaceRootKey{.removedKey = lost.house.rootKeys[0].Name(), .addedKey = secondGroup}));
    lost.house.Show(lost.house.events.back());
    lost.machine.At(CENTER).store.events = lost.house.events;
    lost.Start();
    lost.NameBoth();
    Assert::IsTrue(lost.StateAfterTheRun().standing == BackupStanding::Done);
    lost.machine.At(NEWCOMER).securityKey = [&key](std::span<const std::uint8_t> _ask) { return key.Answer(_ask); };
    const auto progress = [&lost](const Encoding::RootKeyRequest& _request) -> std::expected<RootKeyProgress, std::uint32_t>
    {
      const auto answer =
        lost.machine.Ask(NEWCOMER, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                     {.desk = Encoding::OwnerDesk::RootKeys, .body = *Encoding::WriteRootKeyRequest(_request)})});
      const auto given = *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
      if (given.outcome != Outcome::Done)
      {
        return std::unexpected(given.detail);
      }
      return std::get<RootKeyProgress>(*Encoding::ReadRootKeyResult(given.body));
    };
    const auto signedBy = [&](std::uint64_t _number, RootKeySigns _kind, const Bytes& _record, bool _isSecond = false)
    {
      auto state = progress(Encoding::AskSignWithRootKey{
        .number = _number, .rootKey = *Encoding::NameOf(_isSecond ? secondGroup : group), .kind = _kind, .record = _record});
      for (int looks = 0; looks < 100 && state && state->stage == RootKeyStage::Touch; ++looks)
      {
        lost.Wait(SECOND / 10);
        state = progress(Encoding::AskRootKeyProgress{.number = _number});
      }
      Assert::IsTrue(state.has_value());
      return Held(state);
    };

    const auto refused = progress(Encoding::AskMakeRootKey{.number = 1});
    Assert::IsTrue(!refused && refused.error() == BrokerCore::DetailOf(Encoding::ServiceDetail::NoIdentity));
    RequireFailed(signedBy(2, RootKeySigns::BackupPermit, {1}), RootKeyTrouble::NotPrepared);

    const Encoding::AskBeginRecovery request = lost.BeginRequest(lost.house.identity);
    static_cast<void>(lost.Done<Encoding::RecoveryBegun>(NEWCOMER, request));
    Assert::IsTrue(lost.RecoveryAfterFinding().stage == Encoding::RecoveryStage::AwaitingPermits);
    const auto begun = lost.Done<Encoding::RecoveryBegun>(NEWCOMER, request);
    Assert::IsTrue(std::ranges::contains(begun.rootKeys, group));
    Encoding::AskReadBackup read;
    std::uint64_t number = 3;
    KnownSecurityKey stranger(3);
    static_cast<void>(MadeElsewhere(stranger));
    lost.machine.At(NEWCOMER).securityKey = [&stranger](std::span<const std::uint8_t> _ask) { return stranger.Answer(_ask); };
    RequireFailed(signedBy(number++, RootKeySigns::BackupPermit, begun.permits[0]), RootKeyTrouble::OtherKey);
    lost.machine.At(NEWCOMER).securityKey = [&key](std::span<const std::uint8_t> _ask) { return key.Answer(_ask); };
    for (const Bytes& permit : begun.permits)
    {
      // Whichever is named, the one that is plugged in signs.
      const RootKeyProgress done = signedBy(number++, RootKeySigns::BackupPermit, permit, true);
      Assert::IsTrue(done.stage == RootKeyStage::Done);
      Assert::IsTrue(Encoding::ReadSignatureRecord(done.signatures)->groups[0].keyGroup == *Encoding::NameOf(group));
      Assert::IsTrue(done.stage == RootKeyStage::Done);
      read.permits.push_back({.permit = permit, .signatures = done.signatures});
    }
    Assert::AreEqual<std::size_t>(0, key.uses.back().namedCount); // nobody here knows the ID
    RequireFailed(signedBy(number++, RootKeySigns::KeyEvent, begun.permits[0]), RootKeyTrouble::NotPrepared);
    Assert::IsTrue(lost.Done<Encoding::RecoveryState>(NEWCOMER, read).stage == Encoding::RecoveryStage::Reading);
    const Encoding::RecoveryState state = lost.RecoveryAfterReading();
    Assert::IsTrue(state.stage == Encoding::RecoveryStage::AwaitingSignature);
    const RootKeyProgress done = signedBy(number++, RootKeySigns::KeyEvent, state.addDevice);
    Assert::IsTrue(done.stage == RootKeyStage::Done);
    static_cast<void>(
      lost.Done<Encoding::RecoveryState>(NEWCOMER, Encoding::AskRecover{{.record = state.addDevice, .signatures = done.signatures}}));
    Assert::IsTrue(lost.machine.RunUntil([&lost] { return lost.machine.At(NEWCOMER).exitStatus.has_value(); }),
                   L"the machine did not become a device");
  }

  TEST_METHOD(PreparedRecordsAreTheLatestOfTheirKindAndRootKey)
  {
    BrokerCore::PreparedRecords prepared;
    const Hash256 rootKey = Filled(1);
    prepared.Note(RootKeySigns::KeyEvent, rootKey, Bytes{0});
    Assert::IsTrue(prepared.Has(RootKeySigns::KeyEvent, rootKey, Bytes{0}));
    Assert::IsFalse(prepared.Has(RootKeySigns::BackupPermit, rootKey, Bytes{0}));
    Assert::IsFalse(prepared.Has(RootKeySigns::KeyEvent, Filled(2), Bytes{0}));
    Assert::IsFalse(prepared.Has(RootKeySigns::KeyEvent, rootKey, Bytes{0, 0}));
    for (std::size_t index = 1; index < BrokerCore::PREPARED_RECORDS_MAX; ++index)
    {
      prepared.Note(RootKeySigns::KeyEvent, rootKey, Bytes{static_cast<std::uint8_t>(index)});
    }
    // One that is there already pushes nothing out.
    prepared.Note(RootKeySigns::KeyEvent, rootKey, Bytes{5});
    Assert::IsTrue(prepared.Has(RootKeySigns::KeyEvent, rootKey, Bytes{0}));
    prepared.Note(RootKeySigns::KeyEvent, rootKey, Bytes{0xFF});
    Assert::IsFalse(prepared.Has(RootKeySigns::KeyEvent, rootKey, Bytes{0}));
    Assert::IsTrue(prepared.Has(RootKeySigns::KeyEvent, rootKey, Bytes{0xFF}));
  }

  TEST_METHOD(WithoutAScreenItSaysSo)
  {
    Desk desk;
    desk.Start();
    RequireFailed(desk.Settled(Encoding::AskMakeRootKey{.number = 1}), RootKeyTrouble::NoScreen);
  }

  TEST_METHOD(TheBookForgetsTheOldestThatNobodyUsed)
  {
    Desk desk;
    desk.Start();
    std::vector<Encoding::KeyGroup> made;
    for (std::uint8_t number = 1; number <= BrokerCore::UNUSED_ROOT_KEYS_MAX + 1; ++number)
    {
      KnownSecurityKey key(number);
      desk.PlugIn(key);
      made.push_back(desk.Made(number));
    }
    const Encoding::RootKeyBook book = desk.Kept();
    Assert::AreEqual(BrokerCore::UNUSED_ROOT_KEYS_MAX, book.keys.size());
    Assert::IsTrue(book.keys[0].signing.publicKey == made[1].keys[0].bytes);
  }

private:
  /// Has the laptop learn a false ID beside a signature that holds, and all is honest from then on.
  static void WithAFalseId(Desk& _desk, KnownSecurityKey& _key, const Encoding::KeyGroup& _group)
  {
    _desk.house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = _desk.house.rootKeys[1].Name(), .addedKey = _group});
    _desk.Installed().store = StoreStandIn(_desk.house, LAPTOP);
    _desk.Start();
    _desk.Installed().securityKey = [&_key](std::span<const std::uint8_t> _ask)
    {
      const Bytes honest = _key.Answer(_ask);
      auto answer = Encoding::ReadSecurityKeyAnswer(honest);
      const Bytes falseId(16, 0xEE);
      answer->credential = falseId;
      Bytes changed(Encoding::SECURITY_KEY_ANSWER_BYTES);
      Assert::IsTrue(Encoding::WriteSecurityKeyAnswer(*answer, std::span(changed).first<Encoding::SECURITY_KEY_ANSWER_BYTES>()));
      return changed;
    };
    Assert::IsTrue(_desk.Settled(ToSign(1, _group, _desk.PreparedFloor(_group))).stage == RootKeyStage::Done);
    _desk.PlugIn(_key);
  }

  /// What a security key is made at another device, which this broker never hears of.
  [[nodiscard]] static BrokerCore::SecurityKeyCredential MadeElsewhere(KnownSecurityKey& _key)
  {
    const BrokerCore::SecurityKeyQuestion question = MakingQuestion();
    SaidBytes ask(Encoding::SECURITY_KEY_ASK_BYTES);
    Assert::IsTrue(BrokerCore::WriteAsk(question, std::span(ask).first<Encoding::SECURITY_KEY_ASK_BYTES>()));
    const auto made = BrokerCore::JudgeAnswer(question, _key.Answer(ask));
    Assert::IsTrue(made.has_value());
    return made ? std::get<BrokerCore::CredentialMade>(*made).credential : BrokerCore::SecurityKeyCredential{};
  }

  /// A key event that this security key signed at another device, where it is a root key already.
  [[nodiscard]] static Encoding::SignedRecord SignedElsewhere(const Household& _house, KnownSecurityKey& _key,
                                                              const Encoding::KeyEventBody& _body)
  {
    BrokerCore::SecurityKeyCredential credential{.id = _key.credentials.front().id, .publicKey = _key.PublicKey()};
    const Hash256 rootKey = *Encoding::NameOf(BrokerCore::GroupOf(credential));
    Bytes record = *Encoding::WriteKeyEvent(_house.author->WithLists({.restsOn = {}, .hadSeen = {}, .body = _body}, rootKey));
    const Hash256 subject = Crypto::HashOf(Crypto::HashKind::KeyEvent, record);
    const BrokerCore::SecurityKeyQuestion question = BrokerCore::AskToSign(credential, subject, true);
    SaidBytes ask(Encoding::SECURITY_KEY_ASK_BYTES);
    Assert::IsTrue(BrokerCore::WriteAsk(question, std::span(ask).first<Encoding::SECURITY_KEY_ASK_BYTES>()));
    const auto answer = BrokerCore::JudgeAnswer(question, _key.Answer(ask));
    Assert::IsTrue(answer.has_value());
    const auto algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::SecurityKeyP256);
    return {.record = std::move(record),
            .signatures = *Encoding::WriteSignatureRecord(
              {.subject = subject,
               .groups = {
                 {.keyGroup = rootKey,
                  .signatures = {{.algorithm = algorithm, .bytes = std::get<BrokerCore::SignedBySecurityKey>(Held(answer)).signature}}}}})};
  }
};

} // namespace Neuron::BrokerCoreTests
