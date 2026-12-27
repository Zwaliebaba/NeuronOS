// Tests/ObjectStoreCoreTests/VersionDroppingTests.cpp
//
// Old versions going after a time, between the object stores of one owner's devices on simulated machines (ADR-130).
// The period is two days here, and a day is ten minutes of the stores' own count of the time they ran.
#include "pch.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <cstddef>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <set>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

constexpr std::uint64_t DAY = 24 * 3600 * SECOND;
constexpr ObjectStoreCore::HistoryRule SHORT{.isDroppingOn = true, .periodDays = 2};
/// A day of ten minutes, kept every minute: playing a real day takes the simulation more than a minute.
constexpr ObjectStoreCore::DayCountRule SHORT_DAYS{.awayDaysMax = 7, .keepEveryNanoseconds = 60 * SECOND, .dayNanoseconds = 600 * SECOND};

/// The versions of an object in the order a store holds them.
[[nodiscard]] std::vector<Hash256> WritesOf(SyncWorld& _world, std::size_t _node, const Hash256& _object)
{
  const auto index = _world.Index(_node);
  const ObjectStoreCore::HeldObject* object = index->FindObject(_object);
  return object == nullptr ? std::vector<Hash256>{} : object->writes;
}

[[nodiscard]] ObjectStoreCore::HeldVersionNotes NotesOf(SyncWorld& _world, std::size_t _node, const Hash256& _version)
{
  const auto index = _world.Index(_node);
  const ObjectStoreCore::HeldVersionNotes* noted = index->FindVersionNotes(_version);
  return noted == nullptr ? ObjectStoreCore::HeldVersionNotes{} : *noted;
}

/// Every machine is on, and its runtime has stated its tasks, as one does when it starts: before that a store reads
/// nothing back, and nothing goes.
void Begin(SyncWorld& _world)
{
  _world.StartAll();
  for (std::size_t node = 0; node != _world.NodeCount(); ++node)
  {
    SyncWorld::Require(node, _world.Ask(node, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
  }
}

} // namespace

TEST_CLASS(VersionDroppingTests)
{
public:
  TEST_METHOD(AnOldVersionGoesOnEveryDeviceAndTheValueStays)
  {
    SyncWorld world(1, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, SHORT, SHORT_DAYS);
    Begin(world);
    const Hash256 value = world.MustCreateValue(0);
    for (std::size_t version = 0; version != 4; ++version)
    {
      Assert::IsTrue(world.Write(0, value));
      world.RunFor(2 * SECOND);
    }
    Assert::IsTrue(world.RunUntilHolds(1, value, 4, 60 * SECOND));
    // The count begins with the broker's yes, runs for the period, and the content goes on the second yes.
    world.RunFor(4 * SHORT_DAYS.dayNanoseconds);
    for (std::size_t node = 0; node != 2; ++node)
    {
      const std::vector<Hash256> writes = WritesOf(world, node, value);
      Assert::AreEqual(std::size_t{4}, writes.size());
      Assert::IsTrue(NotesOf(world, node, writes[1]).content == ObjectStoreCore::VersionContent::GivenUp &&
                       NotesOf(world, node, writes[2]).content == ObjectStoreCore::VersionContent::GivenUp,
                     std::format(L"machine {}: a version that was replaced at once is still kept", node).c_str());
      Assert::IsTrue(NotesOf(world, node, writes[3]).content == ObjectStoreCore::VersionContent::Here, L"the value went");
      world.RequireWhole(node);
      Assert::IsTrue(world.NodeAt(node).versionsAskedCount >= 2);
      Assert::IsFalse(world.NodeAt(node).isBroken);
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
