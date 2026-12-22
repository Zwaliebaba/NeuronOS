// Tests/BrokerCoreTests/SyncScopeTests.cpp
//
// What two devices may both have, and what may leave for a node in a sync message.
#include "pch.h"
#include "BrokerCore/SyncScopeFinder.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::ScopeFault;
using Encoding::RIGHT_INVOKE;
using Encoding::ScopeReach;

/// The books of one device, with the edge hosting the starter.
struct Scene
{
  explicit Scene(std::size_t _self = CENTER)
    : books(house, _self)
  {
    books.Hold(house.Hosting(CENTER, house.starter, EDGE, house.task));
  }

  [[nodiscard]] std::optional<ScopeReach> ReachOf(const Hash256& _object, std::size_t _device = EDGE) const
  {
    const auto scope = finder.Find(house.devices[_device].name, true);
    Assert::IsTrue(scope.has_value());
    const auto* named = std::get_if<Encoding::NamedObjects>(&*scope);
    Assert::IsNotNull(named);
    const auto found = std::ranges::find(named->objects, _object, &Encoding::ScopedObject::object);
    return found == named->objects.end() ? std::nullopt : std::optional(found->reach);
  }
  [[nodiscard]] std::size_t Count(std::size_t _device = EDGE) const
  {
    const auto scope = finder.Find(house.devices[_device].name, true);
    return std::get<Encoding::NamedObjects>(*scope).objects.size();
  }
  [[nodiscard]] bool MayLeave(const std::vector<Hash256>& _objects, const std::vector<Hash256>& _described, bool _isQuestion,
                              std::size_t _device = EDGE) const
  {
    return finder.MayLeave(house.devices[_device].name, {.objects = _objects, .described = _described, .isQuestion = _isQuestion}, true)
      .value_or(false);
  }

  Household house;
  Books books;
  BrokerCore::SyncScopeFinder finder{*books.identity};
};

} // namespace

TEST_CLASS(SyncScopeTests)
{
public:
  TEST_METHOD(TwoHomeDevicesShareEverything)
  {
    const Scene scene;
    const auto scope = scene.finder.Find(scene.house.devices[LAPTOP].name, false);
    Assert::IsTrue(scope.has_value() && std::holds_alternative<Encoding::EveryObject>(*scope));
    Assert::IsTrue(scene.MayLeave({scene.house.ledger}, {scene.house.stranger}, false, LAPTOP));
  }

  TEST_METHOD(ANodeSharesWhatItHostsAndKnowsItsTask)
  {
    const Scene scene;
    Assert::IsTrue(scene.ReachOf(scene.house.starter) == ScopeReach::Content);
    Assert::IsTrue(scene.ReachOf(scene.house.task) == ScopeReach::Described);
    Assert::AreEqual(std::size_t{2}, scene.Count());
  }

  TEST_METHOD(ANodeKnowsWhatItsObjectsHoldTokensFor)
  {
    Scene scene;
    scene.books.Hold(scene.house.Token(CENTER, ObjectPrincipal(scene.house.starter), scene.house.ledger, RIGHT_INVOKE));
    scene.books.Hold(scene.house.Token(CENTER, ObjectPrincipal(scene.house.counter), scene.house.stranger, RIGHT_INVOKE));
    Assert::IsTrue(scene.ReachOf(scene.house.ledger) == ScopeReach::Described);
    Assert::IsFalse(scene.ReachOf(scene.house.stranger).has_value(), L"its holder is not hosted there");
  }

  TEST_METHOD(ANodeLearnsNothingByATokenOfItsOwn)
  {
    Scene scene;
    scene.books.Hold(scene.house.Token(EDGE, ObjectPrincipal(scene.house.starter), scene.house.stranger, RIGHT_INVOKE));
    Assert::IsFalse(scene.ReachOf(scene.house.stranger).has_value());
  }

  TEST_METHOD(ANodeGainsNothingByADecisionOfItsOwn)
  {
    Scene scene;
    scene.books.Hold(scene.house.Hosting(EDGE, scene.house.counter, EDGE, scene.house.task));
    scene.books.Hold(scene.house.Hosting(CENTER, scene.house.stranger, EDGE, scene.house.task));
    Assert::AreEqual(std::size_t{2}, scene.Count());
  }

  TEST_METHOD(WhatANodeNoLongerHostsIsWithheld)
  {
    Scene scene;
    scene.books.SetWallClock(WALL_START + 31 * DAY);
    Assert::IsTrue(scene.ReachOf(scene.house.starter) == ScopeReach::Withheld);
    Assert::IsTrue(scene.MayLeave({scene.house.starter}, {}, true), L"what it made may still be asked for");
    Assert::IsFalse(scene.MayLeave({scene.house.starter}, {}, false));
    Assert::IsFalse(scene.MayLeave({}, {scene.house.starter}, false));

    scene.books.Hold(scene.house.Hosting(CENTER, scene.house.starter, EDGE, scene.house.task,
                                         {.issuedAtNanoseconds = WALL_START, .expiresAtNanoseconds = WALL_START + 60 * DAY}));
    Assert::IsTrue(scene.ReachOf(scene.house.starter) == ScopeReach::Content, L"one decision in force is enough");
  }

  TEST_METHOD(ANodeKeepsNothingFromAHomeDevice)
  {
    Scene scene(EDGE);
    scene.books.SetWallClock(WALL_START + 31 * DAY);
    Assert::IsTrue(scene.ReachOf(scene.house.starter, CENTER) == ScopeReach::Content);
    Assert::IsTrue(scene.ReachOf(scene.house.task, CENTER) == ScopeReach::Described);
    Assert::IsTrue(scene.MayLeave({scene.house.starter}, {scene.house.task}, false, CENTER));
  }

  TEST_METHOD(OnlyTheCreationOfADescribedObjectLeaves)
  {
    const Scene scene;
    Assert::IsTrue(scene.MayLeave({scene.house.starter}, {scene.house.task}, false));
    Assert::IsTrue(scene.MayLeave({}, {scene.house.starter}, false));
    Assert::IsFalse(scene.MayLeave({scene.house.task}, {}, false));
    Assert::IsFalse(scene.MayLeave({scene.house.task}, {}, true));
    Assert::IsFalse(scene.MayLeave({scene.house.starter}, {scene.house.ledger}, false));
    Assert::IsTrue(scene.MayLeave({}, {}, false), L"key events and credentials concern every device");
  }

  TEST_METHOD(NothingLeavesForASuspendedDevice)
  {
    Scene scene;
    scene.books.TakeEvent(scene.house.Suspension(CENTER, EDGE, {}));
    Assert::IsFalse(scene.MayLeave({}, {}, false));
    Assert::IsFalse(scene.finder.MayLeave(Filled(9), {}, true).value_or(false));
  }

  TEST_METHOD(AMissingCreationIsAskedForAndThenLeftOut)
  {
    Scene scene;
    const Hash256 unknown = Filled(0x77);
    scene.books.Hold(scene.house.Hosting(CENTER, unknown, EDGE, scene.house.task));
    const auto scope = scene.finder.Find(scene.house.devices[EDGE].name, false);
    Assert::IsTrue(!scope && scope.error() == ScopeFault::CreationMissing);
    Assert::IsTrue(scene.books.identity->creations.TakeMissing() == std::vector{unknown});
    Assert::IsFalse(scene.ReachOf(unknown).has_value());
    Assert::IsTrue(scene.ReachOf(scene.house.starter) == ScopeReach::Content);
  }
};

/// Two nodes, of which the household has only one: the laptop is made a node too.
TEST_CLASS(TwoNodesTests)
{
public:
  TEST_METHOD(TwoNodesShareWhatBothHost)
  {
    Household house;
    Household::Device second;
    second.deviceKey = TestKey(60);
    second.workingKey = TestKey(61);
    Encoding::AddDevice added{.role = Encoding::DeviceRole::Node,
                              .nodePlace = Encoding::NodePlace::OnPremises,
                              .isInteractive = false,
                              .signingKeys = second.deviceKey.Group(),
                              .unwrappingKeys = {.keys = {{.algorithm = 257, .bytes = Bytes(32, 62)}}}};
    second.name = house.AddRootEvent(added);
    house.devices[LAPTOP] = second;
    house.chains[LAPTOP] = {};
    for (Household::Device& device : house.devices)
    {
      house.Certify(device, WALL_START - DAY, WALL_START + 365 * DAY);
    }

    Books books(house, EDGE);
    const BrokerCore::SyncScopeFinder finder(*books.identity);
    books.Hold(house.Hosting(CENTER, house.starter, EDGE, house.task));
    books.Hold(house.Hosting(CENTER, house.starter, LAPTOP, house.task));
    books.Hold(house.Hosting(CENTER, house.counter, LAPTOP, house.task));
    const auto scope = finder.Find(second.name, true);
    const Encoding::NamedObjects& named = std::get<Encoding::NamedObjects>(*scope);
    std::vector<Encoding::ScopedObject> expected{{house.starter, ScopeReach::Content}, {house.task, ScopeReach::Described}};
    std::ranges::sort(expected, {}, &Encoding::ScopedObject::object);
    Assert::IsTrue(named.objects == expected);
  }

  TEST_METHOD(MoreThanAScopeHoldsIsRefused)
  {
    // Counted here and not hosted: to sign so many decisions takes minutes.
    BrokerCore::SyncScopeFinder::Reaches reaches;
    for (std::uint32_t number = 0; number < Encoding::SYNC_SCOPE_OBJECTS_MAX; ++number)
    {
      Hash256 name{};
      name[0] = static_cast<std::uint8_t>(number / 256);
      name[1] = static_cast<std::uint8_t>(number % 256);
      reaches[name] = ScopeReach::Content;
    }
    const auto full = BrokerCore::SyncScopeFinder::ScopeOf(reaches);
    Assert::IsTrue(full && std::get<Encoding::NamedObjects>(*full).objects.size() == Encoding::SYNC_SCOPE_OBJECTS_MAX);
    reaches[Filled(0xFF)] = ScopeReach::Described;
    const auto over = BrokerCore::SyncScopeFinder::ScopeOf(reaches);
    Assert::IsTrue(!over && over.error() == ScopeFault::TooLarge);
  }
};

} // namespace Neuron::BrokerCoreTests
