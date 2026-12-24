// Tests/BrokerCoreTests/AuthorityTests.cpp
//
// Who may do what: one test for each reason to refuse, beside the case that is allowed.
#include "pch.h"
#include "BrokerCore/Authority.h"
#include "Encoding/AppManifest.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::Refusal;
using Encoding::ChangeVerdict;
using Encoding::RIGHT_INVOKE;
using Encoding::RIGHT_READ;
using Encoding::RIGHT_WRITE;

template <class T> void Refused(const std::expected<T, Refusal>& _result, Refusal _expected)
{
  Assert::IsFalse(_result.has_value(), L"it was allowed");
  Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(_result.error()));
}

/// The center's books, with the edge hosting the starter, and the starter's token to call the counter.
struct Scene
{
  Household house;
  Books books{house};
  Hash256 hosting = books.Hold(house.Hosting(CENTER, house.starter, EDGE, house.task));

  [[nodiscard]] const BrokerCore::Authority& Rules() const
  {
    return books.identity->authority;
  }
  [[nodiscard]] const Hash256& Name(std::size_t _device) const
  {
    return house.devices[_device].name;
  }

  /// What the starter on the edge is granted by a token.
  [[nodiscard]] std::expected<Encoding::GrantedCapability, Refusal> Grant(const Credential& _token)
  {
    return GrantBy(books.Hold(_token));
  }
  [[nodiscard]] std::expected<Encoding::GrantedCapability, Refusal> GrantBy(const Hash256& _token) const
  {
    return Rules().FindGrant(ObjectPrincipal(house.starter), Name(EDGE),
                             {.object = house.counter, .delegation = Encoding::Delegation{.token = _token, .hostingDecision = hosting}});
  }
  [[nodiscard]] Credential StarterToken(const Terms& _terms = {}, std::uint32_t _rights = RIGHT_INVOKE) const
  {
    return house.Token(CENTER, ObjectPrincipal(house.starter), house.counter, _rights, _terms);
  }
};

} // namespace

TEST_CLASS(AuthorityTests)
{
public:
  // ── A device's own authority ──

  TEST_METHOD(AHomeDeviceHasEveryRight)
  {
    const Scene scene;
    const auto granted = scene.Rules().FindGrant(DevicePrincipal(scene.Name(LAPTOP)), scene.Name(LAPTOP), {scene.house.counter, {}});
    Assert::IsTrue(granted.has_value());
    Assert::AreEqual(Encoding::RIGHTS_ALL, granted->rights);
    Assert::IsFalse(granted->expiresAtNanoseconds.has_value());
  }

  TEST_METHOD(ADeviceCannotUseTheAuthorityOfAnother)
  {
    const Scene scene;
    Refused(scene.Rules().FindGrant(DevicePrincipal(scene.Name(CENTER)), scene.Name(EDGE), {scene.house.counter, {}}), Refusal::Invalid);
  }

  TEST_METHOD(AnObjectWithoutATokenHasNothing)
  {
    const Scene scene;
    Refused(scene.Rules().FindGrant(ObjectPrincipal(scene.house.starter), scene.Name(EDGE), {scene.house.counter, {}}), Refusal::Invalid);
  }

  TEST_METHOD(ANodeMayOnlyReadAndWriteWhatItHosts)
  {
    const Scene scene;
    const auto hosted = scene.Rules().FindGrant(DevicePrincipal(scene.Name(EDGE)), scene.Name(EDGE), {scene.house.starter, {}});
    Assert::IsTrue(hosted.has_value());
    Assert::AreEqual(RIGHT_READ | RIGHT_WRITE, hosted->rights);
    Assert::IsTrue(hosted->expiresAtNanoseconds.has_value());
    Refused(scene.Rules().FindGrant(DevicePrincipal(scene.Name(EDGE)), scene.Name(EDGE), {scene.house.counter, {}}), Refusal::Invalid);
  }

  // ── Tokens ──

  TEST_METHOD(ATokenGrantsItsRights)
  {
    Scene scene;
    const auto granted = scene.Grant(scene.StarterToken());
    Assert::IsTrue(granted.has_value());
    Assert::AreEqual(RIGHT_INVOKE, granted->rights);
  }

  TEST_METHOD(ATokenThatIsNotHere)
  {
    const Scene scene;
    Refused(scene.GrantBy(Filled(7)), Refusal::NotHeld);
  }

  TEST_METHOD(ATokenOfAnotherHolder)
  {
    Scene scene;
    Refused(scene.Grant(scene.house.Token(CENTER, ObjectPrincipal(scene.house.ledger), scene.house.counter, RIGHT_INVOKE)),
            Refusal::Invalid);
  }

  TEST_METHOD(ATokenForAnotherObject)
  {
    Scene scene;
    Refused(scene.Grant(scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.ledger, RIGHT_INVOKE)),
            Refusal::Invalid);
  }

  TEST_METHOD(ATokenThatHasExpired)
  {
    Scene scene;
    Refused(scene.Grant(scene.StarterToken({.expiresAtNanoseconds = WALL_START - 1})), Refusal::Expired);
  }

  TEST_METHOD(ATokenExpiresWhileItIsHeld)
  {
    Scene scene;
    const Hash256 token = scene.books.Hold(scene.StarterToken());
    Assert::IsTrue(scene.GrantBy(token).has_value());
    scene.books.SetWallClock(WALL_START + 31 * DAY);
    Refused(scene.GrantBy(token), Refusal::Expired);
  }

  TEST_METHOD(ATokenFromFarAheadOfThisClock)
  {
    Scene scene;
    Refused(scene.Grant(scene.StarterToken({.issuedAtNanoseconds = WALL_START + 2 * DAY})), Refusal::Invalid);
  }

  TEST_METHOD(ATokenOlderThanTheCertificateItIsSignedUnder)
  {
    Scene scene;
    Refused(scene.Grant(scene.StarterToken({.issuedAtNanoseconds = WALL_START - 2 * DAY})), Refusal::Invalid);
  }

  TEST_METHOD(ATokenWithACaveat)
  {
    const std::vector<Encoding::Caveat> caveats{Encoding::RevokerCaveat{Filled(1)}, Encoding::BudgetCaveat{5},
                                                Encoding::NotSensitiveCaveat{}};
    for (const Encoding::Caveat& caveat : caveats)
    {
      Scene scene;
      Refused(scene.Grant(scene.StarterToken({.caveats = {caveat}})), Refusal::Invalid);
    }
  }

  TEST_METHOD(ATokenThatANodeIssuesByItself)
  {
    Scene scene;
    Refused(scene.Grant(scene.house.Token(EDGE, ObjectPrincipal(scene.house.starter), scene.house.counter, RIGHT_INVOKE)),
            Refusal::Invalid);
  }

  TEST_METHOD(ATokenOfADeviceThatWasSuspended)
  {
    Scene scene;
    const Hash256 token =
      scene.books.Hold(scene.house.Token(LAPTOP, ObjectPrincipal(scene.house.starter), scene.house.counter, RIGHT_INVOKE));
    Assert::IsTrue(scene.GrantBy(token).has_value());
    scene.books.TakeEvent(scene.house.Suspension(CENTER, LAPTOP, {}));
    Refused(scene.GrantBy(token), Refusal::Revoked);
  }

  TEST_METHOD(ATokenIsNoUseToAnAgent
  ) // which works by a delegation and nothing else (ADR-090)
  {
    Scene scene;
    const Principal agent{.kind = PrincipalKind::Agent, .name = Filled(9)};
    const Hash256 token = scene.books.Hold(scene.house.Token(CENTER, agent, scene.house.counter, RIGHT_INVOKE));
    Refused(scene.Rules().FindGrant(agent, scene.Name(EDGE), {scene.house.counter, Encoding::Delegation{token, {}}}), Refusal::NotHeld);
  }

  // ── A token made from another ──

  TEST_METHOD(ATokenHandedOnGrantsNoMoreThanItsParent)
  {
    Scene scene;
    const Hash256 parent =
      scene.books.Hold(scene.house.Token(CENTER, DevicePrincipal(scene.Name(LAPTOP)), scene.house.counter, RIGHT_INVOKE));
    const auto handOn =
      [&scene, parent](std::uint32_t _rights, const Hash256& _object, std::uint64_t _expires, std::size_t _signer = LAPTOP)
    {
      return scene.house.Token(_signer, ObjectPrincipal(scene.house.starter), _object, _rights,
                               {.expiresAtNanoseconds = _expires, .authority = Encoding::Delegation{parent, {}}});
    };
    const std::uint64_t expires = WALL_START + 30 * DAY;
    Assert::IsTrue(scene.Grant(handOn(RIGHT_INVOKE, scene.house.counter, expires)).has_value());
    Refused(scene.Grant(handOn(RIGHT_INVOKE | RIGHT_WRITE, scene.house.counter, expires)), Refusal::Invalid);
    Refused(scene.Grant(handOn(RIGHT_INVOKE, scene.house.counter, expires + SECOND)), Refusal::Invalid);
    // The center was not handed the parent, so it can't hand it on.
    Refused(scene.Grant(handOn(RIGHT_INVOKE, scene.house.counter, expires, CENTER)), Refusal::Invalid);

    const auto other = scene.Rules().FindGrant(
      ObjectPrincipal(scene.house.starter), scene.Name(EDGE),
      {scene.house.ledger, Encoding::Delegation{scene.books.Hold(handOn(RIGHT_INVOKE, scene.house.ledger, expires)), scene.hosting}});
    Refused(other, Refusal::Invalid);
  }

  TEST_METHOD(ATokenWhoseParentIsNotHere)
  {
    Scene scene;
    Refused(scene.Grant(scene.StarterToken({.authority = Encoding::Delegation{Filled(3), {}}})), Refusal::NotHeld);
  }

  TEST_METHOD(ATokenHandedOnTooOften)
  {
    Scene scene;
    const Principal center = DevicePrincipal(scene.Name(CENTER));
    Hash256 parent = scene.books.Hold(scene.house.Token(CENTER, center, scene.house.counter, RIGHT_INVOKE));
    for (std::size_t depth = 2; depth < BrokerCore::DELEGATION_DEPTH_MAX; ++depth)
    {
      parent = scene.books.Hold(
        scene.house.Token(CENTER, center, scene.house.counter, RIGHT_INVOKE, {.authority = Encoding::Delegation{parent, {}}}));
    }
    Assert::IsTrue(scene.Grant(scene.StarterToken({.authority = Encoding::Delegation{parent, {}}})).has_value());
    parent = scene.books.Hold(
      scene.house.Token(CENTER, center, scene.house.counter, RIGHT_INVOKE, {.authority = Encoding::Delegation{parent, {}}}));
    Refused(scene.Grant(scene.StarterToken({.authority = Encoding::Delegation{parent, {}}})), Refusal::Invalid);
  }

  TEST_METHOD(AnObjectHandsOnWhereItIsHosted)
  {
    Scene scene;
    const Hash256 parent = scene.books.Hold(scene.StarterToken());
    const auto handOn = [&scene](const Encoding::Delegation& _authority, std::size_t _signer)
    {
      return scene.house.Token(_signer, DevicePrincipal(scene.Name(LAPTOP)), scene.house.counter, RIGHT_INVOKE,
                               {.authority = _authority, .issuer = ObjectPrincipal(scene.house.starter)});
    };
    const auto granted = [&scene](const Credential& _token)
    {
      return scene.Rules().FindGrant(DevicePrincipal(scene.Name(LAPTOP)), scene.Name(LAPTOP),
                                     {scene.house.counter, Encoding::Delegation{scene.books.Hold(_token), {}}});
    };
    Assert::IsTrue(granted(handOn({parent, scene.hosting}, EDGE)).has_value());
    Refused(granted(handOn({parent, scene.hosting}, CENTER)), Refusal::Invalid);
    Refused(granted(handOn({parent, Filled(3)}, EDGE)), Refusal::NotHeld);
  }

  // ── Hosting decisions ──

  TEST_METHOD(ADelegationWithoutItsHostingDecision)
  {
    Scene scene;
    const Hash256 token = scene.books.Hold(scene.StarterToken());
    const auto grant = [&scene, token](std::optional<Hash256> _hosting, std::size_t _device)
    {
      return scene.Rules().FindGrant(ObjectPrincipal(scene.house.starter), scene.Name(_device),
                                     {scene.house.counter, Encoding::Delegation{token, _hosting}});
    };
    Refused(grant({}, EDGE), Refusal::Invalid);
    Refused(grant(Filled(4), EDGE), Refusal::NotHeld);
    Refused(grant(scene.hosting, LAPTOP), Refusal::Invalid);
    Refused(grant(scene.books.Hold(scene.house.Hosting(CENTER, scene.house.counter, EDGE, scene.house.task)), EDGE), Refusal::Invalid);
  }

  TEST_METHOD(ADeviceHostsOnlyByADecision)
  {
    Scene scene;
    Assert::IsTrue(scene.Rules().FindHosting(scene.house.starter, scene.Name(EDGE)) == scene.hosting);
    Refused(scene.Rules().FindHosting(scene.house.starter, scene.Name(LAPTOP)), Refusal::NotAHost);
    Refused(scene.Rules().FindHosting(scene.house.counter, scene.Name(EDGE)), Refusal::NotAHost);
  }

  TEST_METHOD(ADecisionIsTheTasksDeviceToMake)
  {
    Scene scene;
    scene.books.Hold(scene.house.Hosting(LAPTOP, scene.house.counter, EDGE, scene.house.task));
    Refused(scene.Rules().FindHosting(scene.house.counter, scene.Name(EDGE)), Refusal::NotAHost);
  }

  TEST_METHOD(ADecisionUnderATaskThatDoesNotOwnTheObject)
  {
    Scene scene;
    scene.books.Hold(scene.house.Hosting(CENTER, scene.house.counter, EDGE, scene.house.otherTask));
    Refused(scene.Rules().FindHosting(scene.house.counter, scene.Name(EDGE)), Refusal::NotAHost);
  }

  TEST_METHOD(AnObjectThatOneDeviceDecidesIsHostedThereAlone)
  {
    Scene scene;
    scene.books.Hold(scene.house.Hosting(CENTER, scene.house.ledger, EDGE, scene.house.task));
    Refused(scene.Rules().FindHosting(scene.house.ledger, scene.Name(EDGE)), Refusal::NotAHost);
    scene.books.Hold(scene.house.Hosting(CENTER, scene.house.ledger, CENTER, scene.house.task));
    Assert::IsTrue(scene.Rules().FindHosting(scene.house.ledger, scene.Name(CENTER)).has_value());
  }

  TEST_METHOD(ADecisionThatHasExpired)
  {
    Scene scene;
    scene.books.SetWallClock(WALL_START + 31 * DAY);
    Refused(scene.Rules().FindHosting(scene.house.starter, scene.Name(EDGE)), Refusal::NotAHost);
  }

  TEST_METHOD(AHostThatWasSuspended)
  {
    Scene scene;
    scene.books.TakeEvent(scene.house.Suspension(CENTER, EDGE, {}));
    Refused(scene.Rules().FindHosting(scene.house.starter, scene.Name(EDGE)), Refusal::NotAHost);
  }

  TEST_METHOD(AMissingCreationIsAskedFor)
  {
    Household house;
    const Hash256 unknown = Filled(0x77);
    Books books(house);
    books.Hold(house.Hosting(CENTER, unknown, EDGE, house.task));
    Refused(books.identity->authority.FindHosting(unknown, house.devices[EDGE].name), Refusal::CreationMissing);
    Assert::IsTrue(books.identity->creations.TakeMissing() == std::vector{unknown});
  }

  // ── Handles that are passed ──

  TEST_METHOD(AHandleIsPassedWithinItsTask)
  {
    Scene scene;
    const Principal starter = ObjectPrincipal(scene.house.starter);
    const auto pass = [&scene, &starter](const Hash256& _object, const Encoding::Delegation& _delegation)
    { return scene.Rules().FindPassedGrant(starter, scene.Name(EDGE), {_object, _delegation}, scene.house.starter); };

    const Hash256 token = scene.books.Hold(scene.StarterToken());
    const auto handed = pass(scene.house.counter, {token, {}});
    Assert::IsTrue(handed.has_value());
    Assert::IsTrue(Held(handed->capability.delegation).hostingDecision == scene.hosting);
    // Whoever hands it on does not say where it will be used.
    Refused(pass(scene.house.counter, {token, scene.hosting}), Refusal::Invalid);

    const Hash256 foreign = scene.books.Hold(scene.house.Token(CENTER, starter, scene.house.stranger, RIGHT_INVOKE));
    Refused(pass(scene.house.stranger, {foreign, {}}), Refusal::Invalid);
    // Something that has no task belongs to no callee's either.
    const Hash256 taskless = scene.books.Hold(scene.house.Token(CENTER, starter, scene.house.task, RIGHT_READ));
    Refused(pass(scene.house.task, {taskless, {}}), Refusal::Invalid);
  }

  TEST_METHOD(AHandleIsNotPassedToADeviceThatIsNoHost)
  {
    Scene scene;
    const Hash256 token = scene.books.Hold(scene.StarterToken());
    Refused(scene.Rules().FindPassedGrant(ObjectPrincipal(scene.house.starter), scene.Name(LAPTOP),
                                          {scene.house.counter, Encoding::Delegation{token, {}}}, scene.house.starter),
            Refusal::NotAHost);
  }

  // ── Who signs ──

  TEST_METHOD(TheSignerOfACall)
  {
    Scene scene;
    Assert::IsTrue(scene.Rules().CheckSigner(scene.house.devices[EDGE].Signer()).has_value());
    Refused(scene.Rules().CheckSigner({scene.Name(EDGE), Filled(5)}), Refusal::NotHeld);
    Refused(scene.Rules().CheckSigner({scene.Name(EDGE), scene.house.devices[LAPTOP].certificateName}), Refusal::Invalid);
    Refused(scene.Rules().CheckSigner({Filled(5), scene.house.devices[EDGE].certificateName}), Refusal::Revoked);
    scene.books.SetWallClock(WALL_START + 366 * DAY);
    Refused(scene.Rules().CheckSigner(scene.house.devices[EDGE].Signer()), Refusal::Expired);
  }

  TEST_METHOD(ASuspendedSigner)
  {
    Scene scene;
    scene.books.TakeEvent(scene.house.Suspension(CENTER, EDGE, {}));
    Refused(scene.Rules().CheckSigner(scene.house.devices[EDGE].Signer()), Refusal::Revoked);
  }

  TEST_METHOD(ALiftedDeviceNeedsANewWorkingKeyCertificate)
  {
    const auto check = [](const auto& _accepted, bool _isRenewed, const std::optional<Refusal>& _expected)
    {
      Household house;
      const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, {});
      Books books(house);
      const Hash256 token = books.Hold(house.Token(LAPTOP, ObjectPrincipal(house.starter), house.counter, RIGHT_INVOKE));
      const Hash256 hosting = books.Hold(house.Hosting(CENTER, house.starter, EDGE, house.task));
      books.TakeEvent(suspension);
      house.Show(suspension);
      // The lift reaches the suspension, which the household has seen.
      const Hash256 lift =
        house.AddRootEvent(Encoding::LiftSuspension{.device = house.devices[LAPTOP].name, .accepted = _accepted, .reaches = {}});
      books.TakeEvent(house.events.back());
      Assert::IsTrue(books.identity->log.IsAccepted(house.devices[LAPTOP].name), L"the lift did not count");
      if (_isRenewed)
      {
        // The new certificate names the lift it was made after. A name of what is not here is not there.
        house.position = {lift, Filled(0xEE)};
        Assert::IsTrue(books.identity->log.IsCertifiedAfterLifts(house.devices[LAPTOP].name, house.position));
        house.position = {lift};
        house.Certify(house.devices[LAPTOP], WALL_START - DAY, WALL_START + 365 * DAY);
        house.position.clear();
        books.Hold(house.devices[LAPTOP].certificate);
      }
      const auto signer = books.identity->authority.CheckSigner(house.devices[LAPTOP].Signer());
      Assert::IsTrue(_expected ? !signer && signer.error() == *_expected : signer.has_value());
      // A token of before the lift stays under the old certificate, however the device goes on.
      const auto grant = books.identity->authority.FindGrant(ObjectPrincipal(house.starter), house.devices[EDGE].name,
                                                             {.object = house.counter, .delegation = Encoding::Delegation{token, hosting}});
      Assert::AreEqual(std::holds_alternative<Encoding::AcceptEverything>(
                         std::variant<Encoding::AcceptNothing, Encoding::AcceptEverything, Encoding::AcceptUpTo>(_accepted)),
                       grant.has_value());
    };
    check(Encoding::AcceptNothing{}, false, Refusal::Revoked);
    check(Encoding::AcceptNothing{}, true, {});
    check(Encoding::AcceptUpTo{.last = {.number = 1, .hash = Filled(3)}}, false, Refusal::Revoked);
    check(Encoding::AcceptEverything{}, false, {});
  }

  TEST_METHOD(ARemovedSigner)
  {
    Household house;
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}});
    const Books books(house);
    Refused(books.identity->authority.CheckSigner(house.devices[EDGE].Signer()), Refusal::Revoked);
  }

  // ── Which changes count ──

  /// A write by a device to an object, on its chain, with whatever the test states otherwise.
  [[nodiscard]] static Bytes Write(Household& _house, std::size_t _device, const Hash256& _object,
                                   const std::optional<Encoding::Delegation>& _delegation = {})
  {
    Encoding::Change change{.signer = _house.devices[_device].Signer(),
                            .place = {.number = _house.chains[_device].end.number + 1, .previous = _house.chains[_device].end.hash},
                            .position = _house.position,
                            .delegation = _delegation,
                            .intent = {},
                            .body = Encoding::WriteObject{.object = _object, .follows = {_object}, .manifest = Filled(8)}};
    Bytes bytes = *Encoding::WriteChange(change);
    _house.Extend(_device, Crypto::HashOf(Crypto::HashKind::Change, bytes), Encoding::LinkKind::Change);
    return bytes;
  }

  static void Judged(ChangeVerdict _expected, const Household& _house, const Bytes& _change)
  {
    const Books books(_house);
    const auto verdict = books.identity->authority.JudgeChange(_change);
    Assert::IsTrue(verdict.has_value());
    Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(*verdict));
  }

  TEST_METHOD(AChangeOnItsSignersChainCounts)
  {
    Household house;
    Judged(ChangeVerdict::Admitted, house, house.creations.front().second);
    const Bytes change = Write(house, LAPTOP, house.counter);
    Judged(ChangeVerdict::Admitted, house, change);
  }

  TEST_METHOD(AChangeThatIsNotOnTheChain)
  {
    Household house;
    Household forked = house;
    const Bytes other = Write(forked, LAPTOP, house.counter);
    Judged(ChangeVerdict::NotYet, house, other); // the chain is not held that far
    static_cast<void>(Write(house, LAPTOP, house.ledger));
    Judged(ChangeVerdict::Refused, house, other); // and now that place is another's
  }

  TEST_METHOD(AChangeThatIsNotSignedYet)
  {
    Household house;
    const Bytes change = Write(house, LAPTOP, house.counter);
    house.chains[LAPTOP].signatures = house.strangeKey.Sign(house.chains[LAPTOP].end.hash);
    Judged(ChangeVerdict::NotYet, house, change);
  }

  TEST_METHOD(AChangeThatDoesNotRead)
  {
    const Household house;
    Judged(ChangeVerdict::Refused, house, Bytes(20, 0xFF));
    Judged(ChangeVerdict::Refused, house, Bytes(Encoding::CHANGE_BYTES_MAX + 1));
  }

  TEST_METHOD(AWriteToWhatAnotherDeviceDecides)
  {
    Household house;
    const Bytes change = Write(house, LAPTOP, house.ledger);
    Judged(ChangeVerdict::Refused, house, change);
    const Bytes own = Write(house, CENTER, house.ledger);
    Judged(ChangeVerdict::Admitted, house, own);
  }

  TEST_METHOD(AWriteForAnObjectByItsToken)
  {
    Household house;
    const Credential hosting = house.Hosting(CENTER, house.starter, EDGE, house.task);
    const auto judge = [&house, &hosting](const Credential& _token, ChangeVerdict _expected, bool _isHeld = true)
    {
      Household tried = house;
      const Bytes change = Write(tried, EDGE, house.counter, Encoding::Delegation{Encoding::NameOf(_token), Encoding::NameOf(hosting)});
      Books books(tried);
      books.Hold(hosting);
      if (_isHeld)
      {
        books.Hold(_token);
      }
      // Long after everything ran out: what counts goes by the log, and by no clock (AGENTS.md R25).
      books.SetWallClock(WALL_START + 3650 * DAY);
      const auto verdict = books.identity->authority.JudgeChange(change);
      Assert::IsTrue(verdict.has_value());
      Assert::AreEqual(static_cast<int>(_expected), static_cast<int>(*verdict));
    };
    const Principal starter = ObjectPrincipal(house.starter);
    judge(house.Token(CENTER, starter, house.counter, RIGHT_WRITE), ChangeVerdict::Admitted);
    judge(house.Token(CENTER, starter, house.counter, RIGHT_WRITE), ChangeVerdict::NotYet, false);
    judge(house.Token(CENTER, starter, house.counter, RIGHT_READ), ChangeVerdict::Refused);
    judge(house.Token(CENTER, starter, house.ledger, RIGHT_WRITE), ChangeVerdict::Refused);
    judge(house.Token(EDGE, starter, house.counter, RIGHT_WRITE), ChangeVerdict::Refused);
  }

  TEST_METHOD(AChangeAboveItsSignersCutIsHeld)
  {
    Household house;
    static_cast<void>(Write(house, LAPTOP, house.counter));
    const Encoding::ItemLink cut = house.chains[LAPTOP].end;
    const Bytes after = Write(house, LAPTOP, house.counter);
    Books books(house);
    books.TakeEvent(house.Suspension(CENTER, LAPTOP, cut));
    const auto verdict = books.identity->authority.JudgeChange(after);
    Assert::IsTrue(verdict.has_value() && *verdict == ChangeVerdict::Held);
  }

  TEST_METHOD(ARemovalHoldsWhileTheIdentityIsContested)
  {
    // The laptop is removed. Then whoever has the other root key contests the identity, from before the removal.
    Household house;
    static_cast<void>(Write(house, LAPTOP, house.counter));
    const Encoding::ItemLink cut = house.chains[LAPTOP].end;
    const Bytes after = Write(house, LAPTOP, house.counter);
    // Written by the second root key before it could know of either event that follows.
    const Encoding::SignedRecord rival =
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1);
    const Hash256 removal =
      house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = cut, .heir = {}, .keeps = {}});
    house.AddRootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(5).Group()});
    Books books(house);
    books.TakeEvent(rival);

    const BrokerCore::LocalIdentity& identity = *books.identity;
    Assert::IsTrue(identity.log.Judged().isContested);
    Assert::IsFalse(identity.log.IsAccepted(house.devices[LAPTOP].name));
    Assert::IsTrue(identity.log.MembershipAt(house.devices[LAPTOP].name, std::vector{removal}) ==
                   BrokerCore::KeyLog::Membership::NotAMember);
    const auto verdict = identity.authority.JudgeChange(after);
    Assert::IsTrue(verdict.has_value() && *verdict == ChangeVerdict::Held);
  }

  // ── Publishing an app (ADR-096) ──

  /// An app of the task, which merges as a counter does. Its name is the only thing about it that differs here.
  [[nodiscard]] static Hash256 MakeApp(Household& _house)
  {
    return _house.Create(
      {.mode = Encoding::MergeMode{}, .objectType = Encoding::APP_OBJECT_TYPE, .owningTask = _house.task, .binding = {}});
  }

  /// The laptop gives way to a device that the log added in another way.
  static void ReplaceLaptop(Household& _house, Encoding::DeviceRole _role, bool _isInteractive)
  {
    Household::Device& device = _house.devices[LAPTOP];
    device.deviceKey = TestKey(40);
    device.workingKey = TestKey(41);
    device.name = _house.AddRootEvent(Encoding::AddDevice{.role = _role,
                                                          .nodePlace = {},
                                                          .isInteractive = _isInteractive,
                                                          .signingKeys = device.deviceKey.Group(),
                                                          .unwrappingKeys = TestKey(42).Group()});
    _house.Certify(device, WALL_START - DAY, WALL_START + 365 * DAY);
  }

  TEST_METHOD(AHomeDeviceYouUsePublishesAnApp)
  {
    Household house;
    const Hash256 app = MakeApp(house);
    Judged(ChangeVerdict::Admitted, house, Write(house, LAPTOP, app));
    Judged(ChangeVerdict::Admitted, house, Write(house, CENTER, app));
  }

  /// A change by the laptop that names a certificate nobody ever made, as a device that was taken over can write one.
  /// Its true key signs the chain above it, so every store takes it.
  [[nodiscard]] static Bytes WriteUnderNoKey(Household& _house, const Hash256& _object)
  {
    Household::Device& laptop = _house.devices[LAPTOP];
    const Hash256 certificate = std::exchange(laptop.certificateName, Filled(9));
    Bytes change = Write(_house, LAPTOP, _object);
    laptop.certificateName = certificate;
    static_cast<void>(Write(_house, LAPTOP, _house.counter));
    return change;
  }

  TEST_METHOD(ReviewARemovedDevicesPublicationIsJudgedInTheEnd)
  {
    Household house;
    const Hash256 app = MakeApp(house);
    const Bytes change = WriteUnderNoKey(house, app);
    Judged(ChangeVerdict::NotYet, house, change);
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    Judged(ChangeVerdict::Held, house, change);
  }

  TEST_METHOD(AChangeAboveACutIsHeldWhateverWorkingKeyItNames)
  {
    // Below the cut nothing says what it is: the working key could still make it count.
    Household house;
    const Bytes below = WriteUnderNoKey(house, house.counter);
    const Encoding::ItemLink cut = house.chains[LAPTOP].end;
    const Bytes above = WriteUnderNoKey(house, house.counter);
    house.AddRootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = cut, .heir = {}, .keeps = {}});
    Judged(ChangeVerdict::NotYet, house, below);
    Judged(ChangeVerdict::Held, house, above);
  }

  TEST_METHOD(AChangeAboveASuspensionIsHeldUntilALiftLetsAWorkingKeyDecide)
  {
    const auto check = [](const auto& _accepted, ChangeVerdict _expected)
    {
      Household house;
      const Bytes change = WriteUnderNoKey(house, house.counter);
      const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, {});
      Books books(house);
      books.TakeEvent(suspension);
      Assert::IsTrue(books.identity->authority.JudgeChange(change) == ChangeVerdict::Held);
      house.Show(suspension);
      static_cast<void>(
        house.AddRootEvent(Encoding::LiftSuspension{.device = house.devices[LAPTOP].name, .accepted = _accepted, .reaches = {}}));
      books.TakeEvent(house.events.back());
      Assert::IsTrue(books.identity->authority.JudgeChange(change) == _expected);
    };
    // After a lift a working key that was certified after it makes its work count, so the key has to be known.
    check(Encoding::AcceptNothing{}, ChangeVerdict::NotYet);
    check(Encoding::AcceptEverything{}, ChangeVerdict::NotYet);
  }

  /// The laptop has a second working key, whose certificate is held and which signed nothing yet. The change names it.
  TEST_METHOD(ReviewAChangeUnderAKeyThatNeverSignedThatFar)
  {
    Household house;
    Household::Device second = house.devices[LAPTOP];
    second.workingKey = TestKey(50);
    house.Certify(second, WALL_START - DAY, WALL_START + 365 * DAY);
    const auto write = [&]
    {
      const Hash256 certificate = std::exchange(house.devices[LAPTOP].certificateName, second.certificateName);
      Bytes change = Write(house, LAPTOP, house.counter);
      house.devices[LAPTOP].certificateName = certificate;
      static_cast<void>(Write(house, LAPTOP, house.counter)); // the first key signs above it
      return change;
    };
    const Bytes below = write();
    const Encoding::ItemLink cut = house.chains[LAPTOP].end;
    const Bytes above = write();
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, cut);
    Books books(house);
    books.Hold(second.certificate);
    Assert::IsTrue(books.identity->authority.JudgeChange(above) == ChangeVerdict::NotYet);
    books.TakeEvent(suspension);
    Assert::IsTrue(books.identity->authority.JudgeChange(below) == ChangeVerdict::NotYet);
    Assert::IsTrue(books.identity->authority.JudgeChange(above) == ChangeVerdict::Held);
  }

  TEST_METHOD(NoOtherDevicePublishesAnApp)
  {
    for (const auto& [role, isInteractive] : {std::pair(Encoding::DeviceRole::Home, false), std::pair(Encoding::DeviceRole::Cache, true)})
    {
      Household house;
      ReplaceLaptop(house, role, isInteractive);
      const Hash256 app = MakeApp(house);
      Judged(ChangeVerdict::Refused, house, Write(house, LAPTOP, app));
      Judged(ChangeVerdict::Admitted, house, Write(house, LAPTOP, house.counter));
      const Books books(house);
      const Hash256& device = house.devices[LAPTOP].name;
      const auto granted = books.identity->authority.FindGrant(DevicePrincipal(device), device, {app, {}});
      Assert::IsTrue(granted.has_value() && (granted->rights & RIGHT_WRITE) == 0);
    }
  }

  TEST_METHOD(ANodeThatRunsAnAppCanReadItAndNotPublishIt)
  {
    Household house;
    const Hash256 app = MakeApp(house);
    Judged(ChangeVerdict::Refused, house, Write(house, EDGE, app));
    Books books(house);
    books.Hold(house.Hosting(CENTER, app, EDGE, house.task));
    const Hash256& edge = house.devices[EDGE].name;
    const auto granted = books.identity->authority.FindGrant(DevicePrincipal(edge), edge, {app, {}});
    Assert::IsTrue(granted.has_value());
    Assert::AreEqual(RIGHT_READ, granted->rights);
  }

  TEST_METHOD(NobodyIsHandedTheRightToPublish)
  {
    // A token that says so is of no use, neither on a node nor at a device that may publish for itself.
    Household house;
    const Hash256 app = MakeApp(house);
    const Credential token = house.Token(CENTER, DevicePrincipal(house.devices[LAPTOP].name), app, RIGHT_READ | RIGHT_WRITE);
    const Encoding::Delegation delegation{Encoding::NameOf(token), {}};
    // Whether the token is held makes no difference: another device might not have it, and has to say the same.
    Judged(ChangeVerdict::Refused, house, Write(house, LAPTOP, app, delegation));
    Books books(house);
    books.Hold(token);
    const Hash256& laptop = house.devices[LAPTOP].name;
    const auto granted = books.identity->authority.FindGrant(DevicePrincipal(laptop), laptop, {app, delegation});
    Assert::IsTrue(granted.has_value());
    Assert::AreEqual(RIGHT_READ, granted->rights);
  }

  TEST_METHOD(AnAppPublishedAboveTheCutIsHeld)
  {
    Household house;
    const Hash256 app = MakeApp(house);
    static_cast<void>(Write(house, LAPTOP, app));
    const Encoding::ItemLink cut = house.chains[LAPTOP].end;
    const Bytes after = Write(house, LAPTOP, app);
    Books books(house);
    books.TakeEvent(house.Suspension(CENTER, LAPTOP, cut));
    const auto verdict = books.identity->authority.JudgeChange(after);
    Assert::IsTrue(verdict.has_value() && *verdict == ChangeVerdict::Held);
  }

  TEST_METHOD(TheRightToWriteWaitsUntilItIsKnownWhatTheObjectIs)
  {
    Household house;
    const Hash256 unknown = Filled(0x66);
    const std::uint32_t rights = RIGHT_READ | RIGHT_WRITE | Encoding::RIGHT_INVOKE;
    const Credential token = house.Token(CENTER, DevicePrincipal(house.devices[LAPTOP].name), unknown, rights);
    const Credential call = house.Token(CENTER, DevicePrincipal(house.devices[LAPTOP].name), unknown, Encoding::RIGHT_INVOKE);
    const Hash256& laptop = house.devices[LAPTOP].name;
    const auto find = [&laptop, &unknown](const Books& _books, const Credential& _token)
    {
      const Encoding::Delegation delegation{Encoding::NameOf(_token), {}};
      return _books.identity->authority.FindGrant(DevicePrincipal(laptop), laptop, {unknown, delegation});
    };
    Books books(house);
    books.Hold(token);
    books.Hold(call);
    Refused(find(books, token), Refusal::CreationMissing);
    Assert::IsTrue(find(books, call).has_value(), L"a right to call does not depend on what the object is");
    // The store does not have it, as for an object that another machine hosts. Calling it goes on working.
    books.identity->creations.AddAbsent(unknown);
    const auto granted = find(books, token);
    Assert::IsTrue(granted.has_value());
    Assert::AreEqual(rights & ~RIGHT_WRITE, granted->rights);
  }

  TEST_METHOD(ACachesOwnRightToWriteWaitsAsWell)
  {
    Household house;
    ReplaceLaptop(house, Encoding::DeviceRole::Cache, true);
    const Books books(house);
    const Hash256 unknown = Filled(0x66);
    const Hash256& cache = house.devices[LAPTOP].name;
    Refused(books.identity->authority.FindGrant(DevicePrincipal(cache), cache, {unknown, {}}), Refusal::CreationMissing);
    books.identity->creations.AddAbsent(unknown);
    const auto granted = books.identity->authority.FindGrant(DevicePrincipal(cache), cache, {unknown, {}});
    Assert::IsTrue(granted.has_value());
    Assert::AreEqual(Encoding::RIGHTS_ALL & ~RIGHT_WRITE, granted->rights);
  }

  TEST_METHOD(ANodesVersionIsRefusedAlsoWhereItsCertificateIsNotHere)
  {
    // Two devices with one log say the same, whatever else one of them still has to be brought.
    Household house;
    const Hash256 app = MakeApp(house);
    const Books books(house);
    house.Certify(house.devices[EDGE], WALL_START - DAY, WALL_START + 300 * DAY);
    house.Certify(house.devices[LAPTOP], WALL_START - DAY, WALL_START + 300 * DAY);
    const auto refused = books.identity->authority.JudgeChange(Write(house, EDGE, app));
    Assert::IsTrue(refused.has_value() && *refused == ChangeVerdict::Refused);
    const auto waits = books.identity->authority.JudgeChange(Write(house, LAPTOP, app));
    Assert::IsTrue(waits.has_value() && *waits == ChangeVerdict::NotYet);
  }

  TEST_METHOD(AWriteToAnObjectThatIsNotHere)
  {
    Household house;
    const Bytes change = Write(house, LAPTOP, Filled(0x66));
    const Books books(house);
    Refused(books.identity->authority.JudgeChange(change), Refusal::CreationMissing);
  }
};

} // namespace Neuron::BrokerCoreTests
