// Tests/BrokerCoreTests/ApprovalTests.cpp
//
// Whether a node may host an object: what a root key approved, what took it back, and that the order in which a device
// learns of them makes no difference (ADR-086). The household's own task is marked not sensitive, so these tests use its
// other one, which is sensitive as every task is that nothing was said about.
#include "pch.h"
#include "BrokerCore/ApprovalRules.h"
#include "BrokerCore/Authority.h"
#include "BrokerCore/CredentialBook.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <array>
#include <numeric>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::Refusal;
using Encoding::AllowHosting;
using Encoding::MarkNotSensitive;
using Encoding::RecordVerdict;

// Open with the owner (ADR-086): built as recommended, a touch alone is enough.
static_assert(BrokerCore::IsEnoughToApprove(BrokerCore::KeyPresence::Touched));
static_assert(BrokerCore::IsEnoughToApprove(BrokerCore::KeyPresence::TouchedWithPin));

/// A household whose laptop is a second node.
[[nodiscard]] Household WithNode(Encoding::NodePlace _place)
{
  Household house;
  Household::Device node;
  node.deviceKey = TestKey(60);
  node.workingKey = TestKey(61);
  node.name = house.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Node,
                                                     .nodePlace = _place,
                                                     .isInteractive = false,
                                                     .signingKeys = node.deviceKey.Group(),
                                                     .unwrappingKeys = Household::Wrapping(62)});
  house.Certify(node, WALL_START - DAY, WALL_START + 365 * DAY);
  house.devices[LAPTOP] = node;
  house.chains[LAPTOP] = {};
  return house;
}

struct Scene
{
  explicit Scene(Household&& _house = {})
    : house(std::move(_house)),
      books(house)
  {
  }

  [[nodiscard]] Hash256 Approve(const Encoding::ApprovalBody& _body, std::size_t _rootKey = 0, std::size_t _signer = CENTER)
  {
    return books.Hold(house.Approved(house.otherTask, _body, _rootKey, _signer));
  }
  /// What lets the edge host the other task's object for as long as a decision of the tests lasts.
  [[nodiscard]] AllowHosting ForTheEdge() const
  {
    return {.host = house.devices[EDGE].name, .objects = {house.stranger}, .expiresAtNanoseconds = WALL_START + 30 * DAY};
  }
  /// Has a decision that names an approval, and says what is made of it.
  [[nodiscard]] std::optional<Refusal> HostWith(const Hash256& _approval, std::size_t _host = EDGE)
  {
    return Refused(books.Hold(house.Hosting(CENTER, house.stranger, _host, house.otherTask, {.approval = _approval})), _host);
  }
  [[nodiscard]] std::optional<Refusal> Refused(const Hash256& _decision, std::size_t _host = EDGE) const
  {
    // A token's holder is asked for, since its answer says which reason it was.
    const auto token = books.identity->credentials.Take(
      Household::Together({house.Token(CENTER, ObjectPrincipal(house.stranger), house.stranger, Encoding::RIGHT_INVOKE)}));
    Assert::IsTrue(token.verdicts.front() == RecordVerdict::Taken);
    const Hash256 name = Encoding::NameOf(house.Token(CENTER, ObjectPrincipal(house.stranger), house.stranger, Encoding::RIGHT_INVOKE));
    const auto granted = books.identity->authority.FindGrant(
      ObjectPrincipal(house.stranger), house.devices[_host].name,
      {.object = house.stranger, .delegation = Encoding::Delegation{.token = name, .hostingDecision = _decision}});
    return granted ? std::nullopt : std::optional(granted.error());
  }

  Household house;
  Books books;
};

} // namespace

TEST_CLASS(ApprovalTests)
{
public:
  // ── What an approval allows ──

  TEST_METHOD(ANodeHostsNothingThatWasNotApproved)
  {
    Scene scene;
    const Household& house = scene.house;
    Assert::IsTrue(scene.Refused(scene.books.Hold(house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.isUnapproved = true}))) ==
                   Refusal::NotApproved);
    Assert::IsTrue(scene.HostWith(Filled(7)) == Refusal::NotHeld, L"the approval is not here yet");
    Assert::IsTrue(scene.HostWith(Encoding::NameOf(house.released)) == Refusal::NotApproved, L"it is about another task");
    Assert::IsTrue(scene.HostWith(scene.Approve(scene.ForTheEdge())) == std::nullopt);
  }

  TEST_METHOD(AnApprovalCoversWhatItNames)
  {
    Scene scene;
    const Household& house = scene.house;
    AllowHosting other = scene.ForTheEdge();
    other.objects = {house.counter};
    Assert::IsTrue(scene.HostWith(scene.Approve(other)) == Refusal::NotApproved, L"another object");
    other = scene.ForTheEdge();
    other.host = house.devices[CENTER].name;
    Assert::IsTrue(scene.HostWith(scene.Approve(other)) == Refusal::NotApproved, L"another host");
    other = scene.ForTheEdge();
    other.expiresAtNanoseconds -= 1;
    Assert::IsTrue(scene.HostWith(scene.Approve(other)) == Refusal::NotApproved, L"the decision lasts longer");
    other = scene.ForTheEdge();
    other.expiresAtNanoseconds = WALL_START - HOUR + BrokerCore::HOSTING_APPROVAL_NANOSECONDS_MAX + 1;
    Assert::IsTrue(scene.HostWith(scene.Approve(other)) == Refusal::Invalid, L"for longer than one approval may");
  }

  TEST_METHOD(OnlyTheDecidingDeviceRecordsAnApproval)
  {
    Scene scene;
    Assert::IsTrue(scene.HostWith(scene.Approve(scene.ForTheEdge(), 0, LAPTOP)) == Refusal::Invalid);
    Assert::IsTrue(scene.HostWith(scene.Approve(scene.ForTheEdge(), 1)) == std::nullopt, L"either root key may approve");
  }

  TEST_METHOD(ADecisionForAHomeDeviceNamesNoApproval)
  {
    Scene scene;
    const Household& house = scene.house;
    Assert::IsTrue(scene.Refused(scene.books.Hold(house.Hosting(CENTER, house.stranger, LAPTOP, house.otherTask)), LAPTOP) == std::nullopt);
    Assert::IsTrue(scene.HostWith(scene.Approve(MarkNotSensitive{}), LAPTOP) == Refusal::Invalid);
  }

  TEST_METHOD(ARentedNodeHostsNothingOfASensitiveTask)
  {
    Scene scene(WithNode(Encoding::NodePlace::Rented));
    const Household& house = scene.house;
    AllowHosting onRented = scene.ForTheEdge();
    onRented.host = house.devices[LAPTOP].name;
    Assert::IsTrue(scene.HostWith(scene.Approve(onRented), LAPTOP) == Refusal::NotApproved, L"whatever a root key signed");
    const Hash256 released = scene.Approve(MarkNotSensitive{});
    Assert::IsTrue(scene.HostWith(released, LAPTOP) == std::nullopt, L"and anything of one that is not");
    scene.books.Hold(house.Withdrawn(CENTER, {released}));
    Assert::IsTrue(scene.HostWith(released, LAPTOP) == Refusal::Revoked);
  }

  TEST_METHOD(ANodeOnYourPremisesHostsWithTheSameApproval)
  {
    Scene scene(WithNode(Encoding::NodePlace::OnPremises));
    AllowHosting allowed = scene.ForTheEdge();
    allowed.host = scene.house.devices[LAPTOP].name;
    Assert::IsTrue(scene.HostWith(scene.Approve(allowed), LAPTOP) == std::nullopt);
  }

  TEST_METHOD(TheLongestApprovalIsFound)
  {
    Scene scene;
    const BrokerCore::Authority& rules = scene.books.identity->authority;
    const Hash256& edge = scene.house.devices[EDGE].name;
    const auto find = [&] { return rules.FindHostingApproval(scene.house.otherTask, scene.house.stranger, edge); };
    Assert::IsTrue(find() == std::unexpected(Refusal::NotApproved));
    AllowHosting allowed = scene.ForTheEdge();
    const Hash256 first = scene.Approve(allowed);
    Assert::IsTrue(find() == first);
    allowed.expiresAtNanoseconds += DAY;
    const Hash256 second = scene.Approve(allowed);
    Assert::IsTrue(find() == second);
    Assert::IsTrue(rules.IsSensitive(scene.house.otherTask) == true);
    const Hash256 released = scene.Approve(MarkNotSensitive{});
    Assert::IsTrue(find() == released);
    Assert::IsTrue(rules.IsSensitive(scene.house.otherTask) == false);
  }

  // ── What ends one ──

  TEST_METHOD(AnApprovalEndsAtItsDate)
  {
    Scene scene;
    AllowHosting allowed = scene.ForTheEdge();
    const Hash256 decision = scene.books.Hold(
      scene.house.Hosting(CENTER, scene.house.stranger, EDGE, scene.house.otherTask, {.approval = scene.Approve(allowed)}));
    Assert::IsTrue(scene.Refused(decision) == std::nullopt);
    scene.books.SetWallClock(allowed.expiresAtNanoseconds);
    Assert::IsTrue(scene.Refused(decision) == Refusal::Expired);
    // And one that is dated anew can't rest on it.
    const Hash256 renewed =
      scene.books.Hold(scene.house.Hosting(CENTER, scene.house.stranger, EDGE, scene.house.otherTask,
                                           {.issuedAtNanoseconds = allowed.expiresAtNanoseconds,
                                            .expiresAtNanoseconds = allowed.expiresAtNanoseconds + DAY,
                                            .approval = Encoding::NameOf(scene.house.Approved(scene.house.otherTask, allowed))}));
    Assert::IsTrue(scene.Refused(renewed) == Refusal::NotApproved);
  }

  // Open with the owner (ADR-086), built as recommended.
  TEST_METHOD(AnApprovalEndsWhenItsRootKeyIsRemoved)
  {
    Scene scene;
    const Hash256 first = scene.Approve(scene.ForTheEdge(), 0);
    const Hash256 second = scene.Approve(scene.ForTheEdge(), 1);
    scene.books.TakeEvent(
      scene.house.RootEvent(Encoding::ReplaceRootKey{.removedKey = scene.house.rootKeys[0].Name(), .addedKey = TestKey(6).Group()}, 1));
    Assert::IsTrue(scene.HostWith(first) == Refusal::Revoked);
    Assert::IsTrue(scene.HostWith(second) == std::nullopt, L"what the other key approved stands");
  }

  TEST_METHOD(AnyHomeDeviceWithdrawsAndNoNodeDoes)
  {
    Scene scene;
    const Household& house = scene.house;
    const Hash256 approval = scene.Approve(scene.ForTheEdge());
    const auto byNode = scene.books.identity->credentials.Take(Household::Together({house.Withdrawn(EDGE, {approval})}));
    Assert::IsTrue(byNode.verdicts.front() == RecordVerdict::Refused);
    Assert::IsTrue(scene.HostWith(approval) == std::nullopt);
    // One that was suspended since: it only takes away, and to look at that would let the order matter.
    scene.books.TakeEvent(house.Suspension(CENTER, LAPTOP, {}));
    scene.books.Hold(house.Withdrawn(LAPTOP, {approval}));
    Assert::IsTrue(scene.HostWith(approval) == Refusal::Revoked);
  }

  TEST_METHOD(ADecisionIsWithdrawnByItself)
  {
    Scene scene;
    const Household& house = scene.house;
    const Hash256 approval = scene.Approve(scene.ForTheEdge());
    const Credential decision = house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = approval});
    scene.books.Hold(house.Withdrawn(CENTER, {Encoding::NameOf(decision)}));
    Assert::IsTrue(scene.Refused(scene.books.Hold(decision)) == Refusal::Revoked, L"although it came first");
    Assert::IsTrue(scene.books.identity->authority.ReachOf(Encoding::NameOf(decision)) == Encoding::ScopeReach::Withheld);
    Assert::IsTrue(scene.HostWith(approval) == Refusal::Revoked, L"the same decision again");
    Assert::IsTrue(scene.Refused(scene.books.Hold(house.Hosting(CENTER, house.stranger, EDGE, house.otherTask,
                                                                {.issuedAtNanoseconds = WALL_START, .approval = approval}))) ==
                   std::nullopt);
  }

  // ── In any order ──

  TEST_METHOD(EveryOrderOfArrivalEndsTheSame)
  {
    const Household house;
    const Books books(house);
    const Credential released = house.Approved(house.otherTask, MarkNotSensitive{});
    const Credential again = house.Approved(house.otherTask, MarkNotSensitive{}, 1);
    const Credential decision = house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = Encoding::NameOf(released)});
    const Credential withdrawal = house.Withdrawn(LAPTOP, {Encoding::NameOf(released)});
    const std::array<const Credential*, 4> items{&released, &again, &decision, &withdrawal};
    std::array<std::size_t, 4> order{};
    std::iota(order.begin(), order.end(), std::size_t{0});
    do
    {
      BrokerCore::LocalIdentity& identity = *books.identity;
      BrokerCore::CredentialBook book(identity.log);
      const BrokerCore::Authority rules(identity.log, book, identity.creations, identity.chains, identity.clock);
      std::array<bool, 4> has{};
      for (const std::size_t item : order)
      {
        Assert::IsTrue(book.Take(Household::Together({*items[item]})).verdicts.front() == RecordVerdict::Taken);
        has[item] = true;
        // What is held decides, and not the way it came to be held: a withdrawal bites from the moment it is learned, and
        // ends only what it names.
        Assert::IsTrue(rules.IsSensitive(house.otherTask) == !((has[0] && !has[3]) || has[1]));
        Assert::AreEqual(has[0] && has[2] && !has[3], rules.FindHosting(house.stranger, house.devices[EDGE].name).has_value());
      }
    } while (std::ranges::next_permutation(order).found);
  }

  // ── What the book takes ──

  TEST_METHOD(AnApprovalNeedsBothSignatures)
  {
    const Household house;
    Books books(house);
    const Credential whole = house.Approved(house.otherTask, MarkNotSensitive{});
    const Hash256 name = Encoding::NameOf(whole);
    const auto take = [&](Bytes&& _signatures)
    {
      Credential changed = whole;
      changed.signatures = std::move(_signatures);
      return books.identity->credentials.Take(Household::Together({changed})).verdicts.front();
    };
    const TestKey& center = house.devices[CENTER].workingKey;
    Assert::IsTrue(take(house.rootKeys[0].Sign(name)) == RecordVerdict::Refused, L"the root key's alone");
    Assert::IsTrue(take(center.Sign(name)) == RecordVerdict::Refused, L"the device's alone: no click replaces a key");
    Assert::IsTrue(take(Household::SignedByBoth(name, center, house.devices[LAPTOP].workingKey)) != RecordVerdict::Taken);
    Assert::IsTrue(take(Household::SignedByBoth(name, center, house.strangeKey)) != RecordVerdict::Taken);
    Assert::IsTrue(take(Household::SignedByBoth(name, house.rootKeys[0], house.rootKeys[1])) != RecordVerdict::Taken);
    Assert::IsTrue(take(Household::SignedByBoth(name, center, house.rootKeys[1])) == RecordVerdict::Refused,
                   L"it names the other root key");
    Assert::IsTrue(take(Household::SignedByBoth(name, house.devices[LAPTOP].workingKey, house.rootKeys[0])) == RecordVerdict::Refused,
                   L"another device's");
    Assert::IsTrue(take(Household::SignedByBoth(Filled(9), center, house.rootKeys[0])) == RecordVerdict::Refused, L"over something else");
    Assert::IsNull(books.identity->credentials.FindApproval(name));
    Assert::IsTrue(take(Bytes(whole.signatures)) == RecordVerdict::Taken);
    Assert::IsNotNull(books.identity->credentials.FindApproval(name));
  }
};

} // namespace Neuron::BrokerCoreTests
