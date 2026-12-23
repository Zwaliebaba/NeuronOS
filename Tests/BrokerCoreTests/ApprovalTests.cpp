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
using Encoding::ObjectIsStopped;
using Encoding::RecordVerdict;
using Encoding::TaskIsSensitive;

// Open with the owner (ADR-086): built as recommended, a touch alone is enough.
static_assert(BrokerCore::IsEnoughToApprove(BrokerCore::KeyPresence::Touched));
static_assert(BrokerCore::IsEnoughToApprove(BrokerCore::KeyPresence::TouchedWithPin));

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
  [[nodiscard]] ObjectIsStopped OnTheEdge() const
  {
    return {.object = house.stranger, .host = house.devices[EDGE].name};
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
    scene.books.Hold(house.Withdrawn(CENTER, TaskIsSensitive{house.otherTask}));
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
    const auto byNode = scene.books.identity->credentials.Take(Household::Together({house.Withdrawn(EDGE, scene.OnTheEdge())}));
    Assert::IsTrue(byNode.verdicts.front() == RecordVerdict::Refused);
    Assert::IsTrue(scene.HostWith(approval) == std::nullopt);
    // One that was suspended since: it only takes away, and to look at that would let the order matter.
    scene.books.TakeEvent(house.Suspension(CENTER, LAPTOP, {}));
    scene.books.Hold(house.Withdrawn(LAPTOP, scene.OnTheEdge()));
    Assert::IsTrue(scene.HostWith(approval) == Refusal::Revoked);
  }

  TEST_METHOD(ADecisionEndsWithEveryRenewalOfIt)
  {
    Scene scene;
    const Household& house = scene.house;
    const Credential first = house.Hosting(CENTER, house.stranger, LAPTOP, house.otherTask);
    // Dated so long after the withdrawal that it would stand by itself.
    const std::uint64_t later = WALL_START + 3 * DAY;
    scene.books.SetWallClock(later);
    const Hash256 renewal = scene.books.Hold(
      house.Hosting(CENTER, house.stranger, LAPTOP, house.otherTask, {.issuedAtNanoseconds = later, .renewalOf = Encoding::NameOf(first)}));
    Assert::IsTrue(scene.Refused(renewal, LAPTOP) == Refusal::NotHeld, L"only the first says when it was decided");
    scene.books.Hold(first);
    Assert::IsTrue(scene.Refused(renewal, LAPTOP) == std::nullopt);
    scene.books.Hold(house.Withdrawn(LAPTOP, ObjectIsStopped{.object = house.stranger, .host = house.devices[LAPTOP].name}));
    Assert::IsTrue(scene.Refused(renewal, LAPTOP) == Refusal::Revoked);
  }

  TEST_METHOD(ARenewalIsOfTheSameHosting)
  {
    Scene scene;
    const Household& house = scene.house;
    const auto renewalOf = [&](const Credential& _first)
    {
      return house.Hosting(CENTER, house.stranger, LAPTOP, house.otherTask,
                           {.issuedAtNanoseconds = WALL_START, .renewalOf = scene.books.Hold(_first)});
    };
    Assert::IsTrue(scene.Refused(scene.books.Hold(renewalOf(house.Hosting(CENTER, house.starter, LAPTOP, house.task))), LAPTOP) ==
                   Refusal::Invalid);
    const Credential renewal = renewalOf(house.Hosting(CENTER, house.stranger, LAPTOP, house.otherTask));
    Assert::IsTrue(scene.Refused(scene.books.Hold(renewal), LAPTOP) == std::nullopt);
  }

  TEST_METHOD(StoppingEndsTheDecisionAndTheApproval)
  {
    Scene scene;
    const Household& house = scene.house;
    const Hash256 approval = scene.Approve(scene.ForTheEdge());
    const Credential decision = house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = approval});
    const Credential stopped = house.Withdrawn(CENTER, scene.OnTheEdge());
    scene.books.Hold(stopped);
    Assert::IsTrue(scene.Refused(scene.books.Hold(decision)) == Refusal::Revoked, L"although it came first");
    Assert::IsTrue(scene.books.identity->authority.ReachOf(Encoding::NameOf(decision)) == Encoding::ScopeReach::Withheld);
    const Encoding::GivenAfter after{Encoding::NameOf(stopped)};
    const auto isRefusedWith = [&](const Hash256& _approval)
    {
      return scene.Refused(
        scene.books.Hold(house.Hosting(CENTER, house.stranger, EDGE, house.otherTask,
                                       {.issuedAtNanoseconds = WALL_START + SECOND, .approval = _approval, .after = after})));
    };
    Assert::IsTrue(isRefusedWith(approval) == Refusal::Revoked, L"decided anew, on the approval that ended");
    const Hash256 anew = scene.books.Hold(house.Approved(house.otherTask, scene.ForTheEdge(), 0, CENTER, WALL_START + SECOND, after));
    Assert::IsTrue(isRefusedWith(anew) == std::nullopt);
  }

  // No date decides: only what names the withdrawal was given in knowledge of it.
  TEST_METHOD(AWithdrawalEndsWhateverDoesNotNameIt)
  {
    Scene scene;
    const Household& house = scene.house;
    const auto isReleasedBy = [&](std::uint64_t _issuedAtNanoseconds, const Encoding::GivenAfter& _after)
    {
      Books books(house);
      books.SetWallClock(WALL_START + 40 * DAY);
      books.Hold(house.Withdrawn(LAPTOP, TaskIsSensitive{house.otherTask}));
      books.Hold(house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, _issuedAtNanoseconds, _after));
      return books.identity->authority.IsSensitive(house.otherTask) == false;
    };
    const Encoding::GivenAfter known{Encoding::NameOf(house.Withdrawn(LAPTOP, TaskIsSensitive{house.otherTask}))};
    for (const std::uint64_t issued : {WALL_START - HOUR, WALL_START + HOUR, WALL_START + DAY + 1, WALL_START + 30 * DAY})
    {
      Assert::IsFalse(isReleasedBy(issued, {}), L"its date says nothing: the clock that wrote it may be wrong");
      Assert::IsTrue(isReleasedBy(issued, known), L"whoever gave it had heard");
      Assert::IsFalse(isReleasedBy(issued, {Filled(3)}));
    }
  }

  TEST_METHOD(AWithdrawalIsAboutOneMatter)
  {
    Scene scene;
    const Household& house = scene.house;
    scene.books.Hold(house.Withdrawn(LAPTOP, TaskIsSensitive{house.otherTask}));
    scene.books.Hold(house.Withdrawn(LAPTOP, ObjectIsStopped{.object = house.counter, .host = house.devices[EDGE].name}));
    scene.books.Hold(house.Withdrawn(LAPTOP, ObjectIsStopped{.object = house.stranger, .host = house.devices[CENTER].name}));
    Assert::IsTrue(scene.HostWith(scene.Approve(scene.ForTheEdge())) == std::nullopt);
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.task) == false);
  }

  // It may have signed withdrawals for years to come before you removed it.
  TEST_METHOD(ARemovedDeviceEndsNothingGivenSince)
  {
    Scene scene;
    const Household& house = scene.house;
    BrokerCore::LocalIdentity& identity = *scene.books.identity;
    const Hash256 before = scene.Approve(MarkNotSensitive{});
    const auto removal = house.RootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}});
    scene.books.TakeEvent(removal);
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    const auto after = identity.credentials.WhatIsKnownToEnd({&matter, 1});
    Assert::IsTrue(after.has_value() && after->size() == 1);
    const Credential since = house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START, Held(after));
    scene.books.Hold(house.Withdrawn(LAPTOP, matter));
    Assert::IsTrue(identity.credentials.IsWithdrawn(before), L"you may have withdrawn it with the device you then lost");
    scene.books.Hold(since);
    Assert::IsTrue(identity.authority.IsSensitive(house.otherTask) == false);
  }

  TEST_METHOD(ARemovedDecidingDeviceReleasesNothing)
  {
    const Household house;
    Books books(house, LAPTOP);
    const Credential before = house.Approved(house.otherTask, MarkNotSensitive{});
    books.Hold(before);
    books.Hold(house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = Encoding::NameOf(before)}));
    const BrokerCore::Authority& rules = books.identity->authority;
    Assert::IsTrue(rules.FindHosting(house.stranger, house.devices[EDGE].name).has_value());
    books.TakeEvent(house.RootEvent(Encoding::RemoveDevice{.device = house.devices[CENTER].name,
                                                           .cut = {},
                                                           .heir = Encoding::Heir{.device = house.devices[LAPTOP].name, .start = {}},
                                                           .keeps = {}}));
    // Also with a touch that it had kept back.
    static_cast<void>(books.identity->credentials.Take(Household::Together({house.Approved(house.otherTask, MarkNotSensitive{}, 1)})));
    Assert::IsTrue(rules.IsSensitive(house.otherTask) == true);
    Assert::IsFalse(rules.FindHosting(house.stranger, house.devices[EDGE].name).has_value());
  }

  // ── In any order ──

  TEST_METHOD(EveryOrderOfArrivalEndsTheSame)
  {
    const Household house;
    const Books books(house);
    const Credential earlier = house.Withdrawn(LAPTOP, TaskIsSensitive{house.otherTask});
    const Credential withdrawal = house.Withdrawn(LAPTOP, TaskIsSensitive{house.otherTask}, {Encoding::NameOf(earlier)}, 2);
    const Credential released = house.Approved(house.otherTask, MarkNotSensitive{});
    const Credential again = house.Approved(house.otherTask, MarkNotSensitive{}, 1, CENTER, WALL_START, {Encoding::NameOf(withdrawal)});
    const Credential decision = house.Hosting(CENTER, house.stranger, EDGE, house.otherTask, {.approval = Encoding::NameOf(released)});
    const std::array<const Credential*, 5> items{&released, &again, &decision, &withdrawal, &earlier};
    std::array<std::size_t, 5> order{};
    std::iota(order.begin(), order.end(), std::size_t{0});
    do
    {
      BrokerCore::LocalIdentity& identity = *books.identity;
      BrokerCore::CredentialBook book(identity.log);
      const BrokerCore::Authority rules(identity.log, book, identity.creations, identity.chains, identity.clock, identity.orders);
      std::array<bool, 5> has{};
      for (const std::size_t item : order)
      {
        Assert::IsTrue(book.Take(Household::Together({*items[item]})).verdicts.front() == RecordVerdict::Taken);
        has[item] = true;
        // What is held decides, and not the way it came to be held. The later withdrawal stands for the earlier one, and
        // what was given after the later is given after both.
        const bool isReleased = has[0] && !has[3] && !has[4];
        const bool isReleasedAgain = has[1] && (has[3] || !has[4]);
        Assert::IsTrue(rules.IsSensitive(house.otherTask) == !(isReleased || isReleasedAgain));
        Assert::AreEqual(isReleased && has[2], rules.FindHosting(house.stranger, house.devices[EDGE].name).has_value());
      }
    } while (std::ranges::next_permutation(order).found);
  }

  // ── What the book takes ──

  TEST_METHOD(AWithdrawalStandsUntilItsDeviceReplacesIt)
  {
    Scene scene;
    const Household& house = scene.house;
    BrokerCore::CredentialBook& book = scene.books.identity->credentials;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    const Hash256& laptop = house.devices[LAPTOP].name;
    const Hash256 first = scene.books.Hold(house.Withdrawn(LAPTOP, matter));
    Assert::IsTrue(book.WhatReplaces(laptop, matter) == std::vector{first});
    Assert::IsTrue(book.WhatReplaces(house.devices[CENTER].name, matter).empty(), L"each device replaces its own");
    const Hash256 second = scene.books.Hold(house.Withdrawn(LAPTOP, matter, {first}, 2));
    Assert::IsTrue(book.WhatReplaces(laptop, matter) == std::vector{second});
    Assert::IsTrue(Held(book.WhatIsKnownToEnd({&matter, 1})) == Encoding::GivenAfter{second},
                   L"the one that was replaced need not be named");
    scene.books.Hold(house.Withdrawn(LAPTOP, matter));
    Assert::IsTrue(book.WhatReplaces(laptop, matter) == std::vector{second}, L"offered again, the replaced one does not stand");
  }

  // A copied key, or a store that was put back: the device made two that did not know of each other.
  TEST_METHOD(TwoWithdrawalsThatDidNotKnowOfEachOtherBothStand)
  {
    Scene scene;
    const Household& house = scene.house;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    const Hash256 thiefs = scene.books.Hold(house.Withdrawn(LAPTOP, matter, {}, 9));
    scene.books.Hold(house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START, {thiefs}));
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.otherTask) == false);
    const Hash256 owners = scene.books.Hold(house.Withdrawn(LAPTOP, matter));
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.otherTask) == true, L"the laptop took it back");
    Encoding::GivenAfter both{thiefs, owners};
    std::ranges::sort(both);
    Assert::IsTrue(Held(scene.books.identity->credentials.WhatIsKnownToEnd({&matter, 1})) == both);
    scene.books.Hold(house.Approved(house.otherTask, MarkNotSensitive{}, 1, CENTER, WALL_START, both));
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.otherTask) == false, L"given in knowledge of both");
  }

  // Only a device's own withdrawals about the same matter are replaced, whatever a withdrawal names.
  TEST_METHOD(AWithdrawalReplacesNothingOfAnotherDeviceOrMatter)
  {
    Scene scene;
    const Household& house = scene.house;
    BrokerCore::CredentialBook& book = scene.books.identity->credentials;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    const Encoding::WithdrawnMatter onTheEdge = scene.OnTheEdge();
    const Encoding::WithdrawnMatter onTheCenter = ObjectIsStopped{.object = house.stranger, .host = house.devices[CENTER].name};
    const Hash256 laptops = scene.books.Hold(house.Withdrawn(LAPTOP, matter));
    const Hash256 stopped = scene.books.Hold(house.Withdrawn(LAPTOP, onTheEdge));
    scene.books.Hold(house.Withdrawn(CENTER, matter, {laptops}));
    scene.books.Hold(house.Withdrawn(LAPTOP, TaskIsSensitive{house.task}, {laptops, stopped}));
    scene.books.Hold(house.Withdrawn(LAPTOP, onTheCenter, {stopped}));
    Assert::IsTrue(book.WhatReplaces(house.devices[LAPTOP].name, matter) == std::vector{laptops});
    Assert::IsTrue(book.WhatReplaces(house.devices[LAPTOP].name, onTheEdge) == std::vector{stopped});
    Assert::AreEqual(std::size_t{2}, Held(book.WhatIsKnownToEnd({&matter, 1})).size());
  }

  // In whatever order three of a row arrive, and with the middle one missing, nothing is released that should not be.
  TEST_METHOD(ARowOfWithdrawalsWithoutItsMiddleErrsTowardsSensitive)
  {
    const Household house;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    const Credential first = house.Withdrawn(LAPTOP, matter);
    const Credential middle = house.Withdrawn(LAPTOP, matter, {Encoding::NameOf(first)}, 2);
    const Credential last = house.Withdrawn(LAPTOP, matter, {Encoding::NameOf(middle)}, 3);
    const Credential given = house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START, {Encoding::NameOf(last)});
    const std::array<const Credential*, 4> items{&first, &middle, &last, &given};
    std::array<std::size_t, 4> order{};
    std::iota(order.begin(), order.end(), std::size_t{0});
    do
    {
      Books books(house);
      std::array<bool, 4> has{};
      for (const std::size_t item : order)
      {
        books.Hold(*items[item]);
        has[item] = true;
        // The first stands until the middle one says that it is replaced. The last alone does not say so.
        const bool isFirstStanding = has[0] && !has[1];
        const bool isMiddleStanding = has[1] && !has[2];
        Assert::IsTrue(books.identity->authority.IsSensitive(house.otherTask) == !(has[3] && !isFirstStanding && !isMiddleStanding));
      }
    } while (std::ranges::next_permutation(order).found);
  }

  // A copied key makes more than an approval can name. Nothing is drafted that names a part of them.
  TEST_METHOD(MoreWithdrawalsThanCanBeNamedLeaveNothingToGive)
  {
    Scene scene;
    const Household& house = scene.house;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    for (std::size_t count = 0; count < Encoding::GIVEN_AFTER_MAX; ++count)
    {
      scene.books.Hold(house.Withdrawn(LAPTOP, matter, {}, static_cast<std::uint8_t>(count + 1)));
    }
    Assert::IsTrue(scene.books.identity->credentials.WhatIsKnownToEnd({&matter, 1}).has_value());
    scene.books.Hold(house.Withdrawn(LAPTOP, matter, {}, 200));
    Assert::IsFalse(scene.books.identity->credentials.WhatIsKnownToEnd({&matter, 1}).has_value());
    // Removing the device is the way out: what is given then names the removal, and none of them.
    scene.books.TakeEvent(
      house.RootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}}));
    Assert::AreEqual(std::size_t{1}, Held(scene.books.identity->credentials.WhatIsKnownToEnd({&matter, 1})).size());
  }

  // A removal that the log does not hold, or that is of another device, saves nothing.
  TEST_METHOD(ARemovalIsNamedInVainUnlessItIsHeldAndOfThatDevice)
  {
    Scene scene;
    const Household& house = scene.house;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    scene.books.Hold(house.Withdrawn(LAPTOP, matter));
    const auto removal = house.RootEvent(Encoding::RemoveDevice{.device = house.devices[EDGE].name, .cut = {}, .heir = {}, .keeps = {}});
    const Hash256 ofTheEdge = Crypto::HashOf(Crypto::HashKind::KeyEvent, removal.record);
    scene.books.Hold(house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START, {ofTheEdge}));
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.otherTask) == true, L"the log does not hold it");
    scene.books.TakeEvent(removal);
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.otherTask) == true, L"it removes another device");
  }

  // A device that was taken over fills its own room and nobody else's. The store keeps whatever the book takes, so those
  // that were replaced count too.
  TEST_METHOD(EachDeviceHasItsOwnRoomForWithdrawals)
  {
    Scene scene;
    const Household& house = scene.house;
    BrokerCore::CredentialBook& book = scene.books.identity->credentials;
    book.Limit({.itemsMax = 0, .withdrawalsPerDeviceMax = 3});
    const auto take = [&](std::size_t _device, const Encoding::WithdrawnMatter& _matter, std::vector<Hash256> _replaces = {})
    { return book.Take(Household::Together({house.Withdrawn(_device, _matter, std::move(_replaces))})).verdicts.front(); };
    Assert::IsTrue(take(LAPTOP, TaskIsSensitive{Filled(1)}) == RecordVerdict::Taken);
    Assert::IsTrue(take(LAPTOP, TaskIsSensitive{Filled(2)}) == RecordVerdict::Taken);
    Assert::IsTrue(take(LAPTOP, TaskIsSensitive{Filled(2)}) == RecordVerdict::Taken, L"offered again it takes no room");
    const Hash256 second = Encoding::NameOf(house.Withdrawn(LAPTOP, TaskIsSensitive{Filled(2)}));
    Assert::IsTrue(take(LAPTOP, TaskIsSensitive{Filled(2)}, {second}) == RecordVerdict::Taken, L"the one that fills the room");
    Assert::IsTrue(take(LAPTOP, TaskIsSensitive{Filled(3)}) == RecordVerdict::Spent);
    Assert::IsTrue(take(CENTER, TaskIsSensitive{Filled(3)}) == RecordVerdict::Taken);
  }

  // Nor may it fill the room for what another device gives.
  TEST_METHOD(EachDeviceHasItsOwnRoomForWhatItGives)
  {
    constexpr std::size_t ROOM = 16; // more than the household's own items, which the center signed
    Scene scene;
    const Household& house = scene.house;
    BrokerCore::CredentialBook& book = scene.books.identity->credentials;
    book.Limit({.itemsMax = ROOM});
    const auto take = [&book](const Credential& _item) { return book.Take(Household::Together({_item})).verdicts.front(); };
    const auto byTheLaptop = [&house](std::uint64_t _count)
    { return house.Hosting(LAPTOP, house.stranger, LAPTOP, house.otherTask, {.issuedAtNanoseconds = WALL_START - _count}); };
    std::size_t takenCount = 0;
    for (std::uint64_t count = 0; count < ROOM + 2; ++count)
    {
      const RecordVerdict verdict = take(byTheLaptop(count));
      Assert::IsTrue(verdict == RecordVerdict::Taken || verdict == RecordVerdict::Spent, L"nobody waits for what finds no room");
      takenCount += verdict == RecordVerdict::Taken ? 1 : 0;
    }
    Assert::IsTrue(takenCount > 0 && takenCount <= ROOM);
    Assert::IsTrue(take(byTheLaptop(0)) == RecordVerdict::Taken, L"what is held is held");
    Assert::IsTrue(take(house.Token(CENTER, ObjectPrincipal(house.stranger), house.stranger, Encoding::RIGHT_INVOKE)) ==
                   RecordVerdict::Taken);
    Assert::IsTrue(take(house.Approved(house.otherTask, scene.ForTheEdge())) == RecordVerdict::Taken);
    // In another device's name it takes that one's room only with its signature.
    Credential forged = house.Hosting(CENTER, house.stranger, LAPTOP, house.otherTask);
    forged.signatures = house.devices[LAPTOP].workingKey.Sign(Encoding::NameOf(forged));
    Assert::IsTrue(take(forged) == RecordVerdict::Refused);
  }

  // What a device signs once its room is full can't be held, and may be about anything. So it ends everything, and that
  // follows from what the store keeps: it is so after a start too, and whether or not something was refused.
  TEST_METHOD(ADeviceWhoseRoomIsFullEndsEverything)
  {
    const Household house;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    const Credential known = house.Withdrawn(LAPTOP, matter);
    const Credential other = house.Withdrawn(LAPTOP, TaskIsSensitive{Filled(7)});
    const Credential given = house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START, {Encoding::NameOf(known)});
    Books books(house);
    books.identity->credentials.Limit({.withdrawalsPerDeviceMax = 2});
    books.Hold(known);
    books.Hold(given);
    Assert::IsTrue(books.identity->authority.IsSensitive(house.otherTask) == false);
    books.Hold(other);
    Assert::IsTrue(books.identity->authority.IsSensitive(house.otherTask) == true, L"the laptop's next one would find no room");
    Assert::IsFalse(books.identity->credentials.WhatIsKnownToEnd({&matter, 1}).has_value(), L"nothing given now would count");
    const auto refused =
      books.identity->credentials.Take(Household::Together({house.Withdrawn(LAPTOP, matter, {Encoding::NameOf(known)}, 2)}));
    Assert::IsTrue(refused.verdicts.front() == RecordVerdict::Spent, L"the store is not to keep it");
    // After a start the book holds what the store kept, in another order, and has heard of no refusal.
    Books again(house);
    again.identity->credentials.Limit({.withdrawalsPerDeviceMax = 2});
    again.Hold(given);
    again.Hold(other);
    again.Hold(known);
    Assert::IsTrue(again.identity->authority.IsSensitive(house.otherTask) == true);
    // Removing the device is the way out.
    again.TakeEvent(house.RootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}}));
    const auto after = again.identity->credentials.WhatIsKnownToEnd({&matter, 1});
    again.Hold(house.Approved(house.otherTask, MarkNotSensitive{}, 1, CENTER, WALL_START, Held(after)));
    Assert::IsTrue(again.identity->authority.IsSensitive(house.otherTask) == false);
  }

  // Whoever has a copy of the laptop's device key fills its room for certificates at the center. What the laptop then
  // withdraws under its next certificate can't be checked there and is set aside, so the full room itself has to end
  // what the laptop may end (review of P27, N5).
  TEST_METHOD(ADeviceWhoseRoomForCertificatesIsFullEndsEverything)
  {
    Household house;
    const Encoding::WithdrawnMatter matter = TaskIsSensitive{house.otherTask};
    const Credential given = house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START, {});
    const auto certificate = [&house](std::uint64_t _count)
    {
      return Household::Signed(Encoding::CredentialKind::WorkingKeyCertificate,
                               *Encoding::WriteWorkingKeyCertificate({.device = house.devices[LAPTOP].name,
                                                                      .position = {},
                                                                      .workingKeys = house.devices[LAPTOP].workingKey.Group(),
                                                                      .issuedAtNanoseconds = WALL_START - HOUR + 1 + _count,
                                                                      .expiresAtNanoseconds = WALL_START + 365 * DAY}),
                               house.devices[LAPTOP].deviceKey);
    };
    std::vector<Credential> copies;
    copies.reserve(BrokerCore::CERTIFICATES_PER_DEVICE_MAX);
    for (std::size_t count = 0; count < BrokerCore::CERTIFICATES_PER_DEVICE_MAX; ++count)
    {
      copies.push_back(certificate(count));
    }
    Household withNext = house;
    withNext.devices[LAPTOP].certificate = certificate(BrokerCore::CERTIFICATES_PER_DEVICE_MAX);
    withNext.devices[LAPTOP].certificateName = Encoding::NameOf(withNext.devices[LAPTOP].certificate);
    const Credential withdrawn = withNext.Withdrawn(LAPTOP, matter);
    const auto fill = [&copies](Books& _books)
    {
      const auto taken = _books.identity->credentials.Take(Household::Together(copies));
      // The laptop's own certificate has a place, so the last copy finds none.
      Assert::IsTrue(std::ranges::count(taken.verdicts, RecordVerdict::Taken) == BrokerCore::CERTIFICATES_PER_DEVICE_MAX - 1);
    };
    Books books(house);
    books.Hold(given);
    Assert::IsTrue(books.identity->authority.IsSensitive(house.otherTask) == false);
    fill(books);
    Assert::IsTrue(books.identity->authority.IsSensitive(house.otherTask) == true, L"the laptop's next withdrawal can't be checked here");
    Assert::IsFalse(books.identity->credentials.WhatIsKnownToEnd({&matter, 1}).has_value(), L"nothing given now would count");
    const auto aside = books.identity->credentials.Take(Household::Together({withNext.devices[LAPTOP].certificate, withdrawn}));
    Assert::IsTrue(aside.verdicts == std::vector{RecordVerdict::Spent, RecordVerdict::Spent}, L"neither is kept or waited for");
    // After a start the book holds what the store kept.
    Books again(house);
    again.Hold(given);
    fill(again);
    Assert::IsTrue(again.identity->authority.IsSensitive(house.otherTask) == true);
    // Removing the device is the way out, and a new approval that names the removal.
    again.TakeEvent(house.RootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}}));
    const auto after = again.identity->credentials.WhatIsKnownToEnd({&matter, 1});
    again.Hold(house.Approved(house.otherTask, MarkNotSensitive{}, 1, CENTER, WALL_START, Held(after)));
    Assert::IsTrue(again.identity->authority.IsSensitive(house.otherTask) == false);
  }

  // An approval names the laptop's removal, and the other root key, which had not seen that removal, then replaces the key
  // that signed it. The removal is void and the laptop is yours again, so what it withdrew counts again too.
  TEST_METHOD(ReviewARemovalThatBecameVoidSavesNothing)
  {
    Scene scene;
    const Household& house = scene.house;
    const auto removal =
      house.RootEvent(Encoding::RemoveDevice{.device = house.devices[LAPTOP].name, .cut = {}, .heir = {}, .keeps = {}}, 1);
    scene.books.Hold(house.Withdrawn(LAPTOP, TaskIsSensitive{house.otherTask}));
    scene.books.TakeEvent(removal);
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, removal.record);
    scene.books.Hold(house.Approved(house.otherTask, MarkNotSensitive{}, 0, CENTER, WALL_START, {name}));
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.otherTask) == false);
    scene.books.TakeEvent(
      house.RootEvent(Encoding::ReplaceRootKey{.removedKey = house.rootKeys[1].Name(), .addedKey = TestKey(6).Group()}));
    Assert::IsFalse(scene.books.identity->log.Judged().isContested);
    Assert::IsTrue(scene.books.identity->log.RemovalsOf(house.devices[LAPTOP].name).empty());
    Assert::IsTrue(scene.books.identity->authority.IsSensitive(house.otherTask) == true, L"the laptop was never removed");
  }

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
