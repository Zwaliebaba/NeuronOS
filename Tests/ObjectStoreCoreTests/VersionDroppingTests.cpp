// Tests/ObjectStoreCoreTests/VersionDroppingTests.cpp
//
// Old versions going after a time, between the object stores of one owner's devices on simulated machines (ADR-130).
// The period is two days here, and a day is ten minutes of the stores' own count of the time they ran.
#include "pch.h"
#include "Encoding/Change.h"
#include "Sync/SyncMessage.h"
#include "Tests/ObjectStoreCoreTests/SyncWorld.h"

#include <cstddef>
#include <algorithm>
#include <cstdint>
#include <format>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{
namespace
{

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

/// Every machine is on, its broker has said which device it is and its runtime has stated its tasks, as they do when
/// they start: before that a store reads nothing back and counts as the decider of no object, and nothing goes.
void Begin(SyncWorld& _world)
{
  _world.StartAll();
  for (std::size_t node = 0; node != _world.NodeCount(); ++node)
  {
    _world.StateSelf(node);
    SyncWorld::Require(node, _world.Ask(node, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
  }
}

/// Has every answer with changes that reaches this machine from that one say that the versions those changes came
/// after stood long there, whether they did or not; or these versions, where some are given. Gives the number of
/// versions it was made to speak of.
std::shared_ptr<std::size_t> SayStoodLong(SyncWorld& _world, std::size_t _asker, std::size_t _answerer,
                                          const std::vector<Hash256>& _versions = {})
{
  const auto saidCount = std::make_shared<std::size_t>(0);
  _world.NodeAt(_asker).rewriteFrom = _answerer;
  _world.NodeAt(_asker).rewriteAnswer = [_versions, saidCount](const Bytes&, Bytes _answer)
  {
    auto read = Sync::ReadSyncAnswer(_answer);
    auto* fetched = read ? std::get_if<Sync::ChangesFetched>(&*read) : nullptr;
    if (fetched == nullptr || fetched->changes.empty())
    {
      return _answer;
    }
    std::set<Hash256> said(_versions.begin(), _versions.end());
    for (const Bytes& bytes : fetched->changes)
    {
      const auto change = Encoding::ReadChange(bytes);
      const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
      if (write != nullptr && _versions.empty() && said.size() < fetched->changes.size())
      {
        said.insert(write->follows.begin(), write->follows.end());
      }
    }
    fetched->stoodLong.assign(said.begin(), said.end());
    *saidCount += said.size();
    return Sync::WriteSyncAnswer(*read).value_or(_answer);
  };
  return saidCount;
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

  TEST_METHOD(AStoreThatTakesNothingForThePeriodStillLetsOldVersionsGo)
  {
    // One device alone: after its last write nothing is stored but its own count of the days, which is what has it
    // look, and which must not come between a question to the broker and the answer.
    SyncWorld world(5, 1, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, SHORT, SHORT_DAYS);
    Begin(world);
    const Hash256 value = world.MustCreateValue(0);
    for (std::size_t version = 0; version != 3; ++version)
    {
      Assert::IsTrue(world.Write(0, value));
    }
    // It starts once more, as a device does: from then on the count is kept and the look taken at the same intervals.
    world.RunFor(MINUTE);
    world.SwitchOff(0);
    world.SwitchOn(0);
    world.StateSelf(0);
    SyncWorld::Require(0, world.Ask(0, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
    world.RunFor(5 * SHORT_DAYS.dayNanoseconds);
    const std::vector<Hash256> writes = WritesOf(world, 0, value);
    Assert::AreEqual(std::size_t{3}, writes.size());
    Assert::IsTrue(NotesOf(world, 0, writes[1]).content == ObjectStoreCore::VersionContent::GivenUp,
                   L"nothing went in a store that was left alone for the period");
    Assert::IsTrue(NotesOf(world, 0, writes[2]).content == ObjectStoreCore::VersionContent::Here);
    world.RequireWhole(0);
  }

  TEST_METHOD(AVersionThatStoodLongOnTheDeviceThatWroteItStaysOnADeviceThatSawItForNoTime)
  {
    SyncWorld world(2, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, SHORT, SHORT_DAYS);
    Begin(world);
    const Hash256 value = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, value));
    Assert::IsTrue(world.RunUntilHolds(1, value, 1, 60 * SECOND));
    world.RunFor(2 * MINUTE); // both have noted the first version, which each keeps as the first it saw
    // The second version is the value for three days, which the other device does not see.
    world.Cut(0, 1);
    Assert::IsTrue(world.Write(0, value));
    world.RunFor(3 * SHORT_DAYS.dayNanoseconds);
    Assert::IsTrue(world.Write(0, value));
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(world.Write(0, value));
    world.Cut(0, 1, false);
    Assert::IsTrue(world.RunUntilHolds(1, value, 4, 5 * MINUTE));
    world.RunFor(2 * MINUTE);
    const std::vector<Hash256> writes = WritesOf(world, 1, value);
    Assert::IsTrue(NotesOf(world, 0, writes[1]).hasStoodLong, L"the device that wrote it did not note that it stood long");
    Assert::IsTrue(NotesOf(world, 1, writes[1]).stoodLongBy == std::set{world.NodeAt(0).device},
                   L"the word of the device on which it stood long was not taken");
    Assert::IsTrue(NotesOf(world, 1, writes[2]).stoodLongBy.empty(), L"a version that stood for two minutes is kept on a word");
    // After the period the short one is gone on both, and the long one is on both.
    world.RunFor(4 * SHORT_DAYS.dayNanoseconds);
    for (std::size_t node = 0; node != 2; ++node)
    {
      Assert::IsTrue(NotesOf(world, node, writes[1]).content == ObjectStoreCore::VersionContent::Here,
                     std::format(L"machine {}: a version that was current for the period went", node).c_str());
      Assert::IsTrue(NotesOf(world, node, writes[2]).content == ObjectStoreCore::VersionContent::GivenUp,
                     std::format(L"machine {}: a version that was current for two minutes stayed", node).c_str());
      world.RequireWhole(node);
      Assert::IsFalse(world.NodeAt(node).isBroken);
    }
  }

  TEST_METHOD(ADeviceThatDoesNotReachTheDecidingDeviceKeepsEveryVersionUntilItDoes)
  {
    SyncWorld world(4, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, SHORT, SHORT_DAYS);
    Begin(world);
    const Hash256 value = world.MustCreateValue(0);
    for (std::size_t version = 0; version != 4; ++version)
    {
      Assert::IsTrue(world.Write(0, value));
    }
    Assert::IsTrue(world.RunUntilHolds(1, value, 4, 60 * SECOND));
    // The device that wrote them is out of reach for longer than the period.
    world.Cut(0, 1);
    world.RunFor(4 * SHORT_DAYS.dayNanoseconds);
    const std::vector<Hash256> writes = WritesOf(world, 1, value);
    Assert::AreEqual(std::size_t{4}, writes.size());
    Assert::IsTrue(NotesOf(world, 0, writes[1]).content == ObjectStoreCore::VersionContent::GivenUp,
                   L"the deciding device needs nobody's word and dropped nothing");
    for (std::size_t version = 0; version != 4; ++version)
    {
      Assert::IsTrue(NotesOf(world, 1, writes[version]).content == ObjectStoreCore::VersionContent::Here,
                     L"a version went on a device that never heard from the deciding device");
    }
    Assert::IsTrue(NotesOf(world, 1, writes[1]).countBeganDay.has_value(), L"the count never began, and the test shows nothing");
    // It is back, says that the two in the middle did not stand long, and they go.
    world.Cut(0, 1, false);
    world.RunFor(SHORT_DAYS.dayNanoseconds);
    Assert::IsTrue(NotesOf(world, 1, writes[1]).notLongBy == world.NodeAt(0).device);
    Assert::IsTrue(NotesOf(world, 1, writes[1]).content == ObjectStoreCore::VersionContent::GivenUp &&
                     NotesOf(world, 1, writes[2]).content == ObjectStoreCore::VersionContent::GivenUp,
                   L"nothing went once the deciding device had answered");
    Assert::IsTrue(NotesOf(world, 1, writes[3]).content == ObjectStoreCore::VersionContent::Here);
    world.RequireWhole(1);
    Assert::IsFalse(world.NodeAt(0).isBroken || world.NodeAt(1).isBroken);
  }

  TEST_METHOD(NothingGoesOnTheAnswerOfADecidingDeviceThatIsLocked)
  {
    // Whoever has the locked device could say that no version stood long (ADR-144), and the others would drop them.
    SyncWorld world(4, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, SHORT, SHORT_DAYS);
    Begin(world);
    const Hash256 value = world.MustCreateValue(0);
    for (std::size_t version = 0; version != 4; ++version)
    {
      Assert::IsTrue(world.Write(0, value));
    }
    Assert::IsTrue(world.RunUntilHolds(1, value, 4, 60 * SECOND));
    world.NodeAt(0).isLocked = true;
    const auto answeredCount = std::make_shared<std::size_t>(0);
    world.NodeAt(1).rewriteFrom = 0;
    world.NodeAt(1).rewriteAnswer = [answeredCount](const Bytes&, Bytes _answer)
    {
      const auto read = Sync::ReadSyncAnswer(_answer);
      const auto* stood = read ? std::get_if<Sync::StoodAnswered>(&*read) : nullptr;
      *answeredCount += stood != nullptr && std::ranges::contains(stood->answers, Sync::Stood::NotLong) ? 1 : 0;
      return _answer;
    };
    world.RunFor(4 * SHORT_DAYS.dayNanoseconds);
    const std::vector<Hash256> writes = WritesOf(world, 1, value);
    Assert::AreEqual(std::size_t{4}, writes.size());
    Assert::IsTrue(*answeredCount != 0, L"the locked device was not asked or let nothing go, and the test shows nothing");
    for (const Hash256& version : writes)
    {
      Assert::IsTrue(NotesOf(world, 1, version).content == ObjectStoreCore::VersionContent::Here,
                     L"a version went on a locked device's word");
      Assert::IsFalse(NotesOf(world, 1, version).notLongBy.has_value(), L"a locked device's word was noted");
    }
    // Unlocked it says the same, and they go.
    world.NodeAt(0).isLocked = false;
    world.RunFor(SHORT_DAYS.dayNanoseconds);
    Assert::IsTrue(NotesOf(world, 1, writes[1]).content == ObjectStoreCore::VersionContent::GivenUp &&
                     NotesOf(world, 1, writes[2]).content == ObjectStoreCore::VersionContent::GivenUp,
                   L"nothing went once the deciding device was unlocked");
    Assert::IsTrue(NotesOf(world, 1, writes[3]).content == ObjectStoreCore::VersionContent::Here);
    world.RequireWhole(1);
    Assert::IsFalse(world.NodeAt(0).isBroken || world.NodeAt(1).isBroken);
  }

  TEST_METHOD(AWordIsTakenFromAHomeDeviceAndNotFromACacheDeviceOrASuspendedOne)
  {
    enum class Speaker : std::uint8_t
    {
      Home,
      Cache,
      Suspended
    };
    for (const Speaker speaker : {Speaker::Home, Speaker::Cache, Speaker::Suspended})
    {
      const bool isCache = speaker == Speaker::Cache;
      SyncWorld world(3, 3, {}, ObjectStoreCore::HELD_BYTES_MAX, isCache ? std::set<std::size_t>{2} : std::set<std::size_t>{}, {}, SHORT,
                      SHORT_DAYS);
      Begin(world);
      const Hash256 value = world.MustCreateValue(0);
      Assert::IsTrue(world.Write(0, value));
      Assert::IsTrue(world.Write(0, value));
      Assert::IsTrue(world.RunUntilHolds(1, value, 2, 2 * MINUTE) && world.RunUntilHolds(2, value, 2, 2 * MINUTE));
      // The third version reaches the second machine by way of the third, which says that the second stood long.
      world.Cut(0, 1);
      const auto saidCount = SayStoodLong(world, 1, 2);
      if (speaker == Speaker::Suspended)
      {
        // The brokers here carry on all the same, as if this one did not know of it yet: the store's own check is tested.
        Author& author = world.AuthorOf(1);
        const Encoding::ChainPlace place{.number = author.Last().number + 1, .previous = author.Last().hash};
        const auto event =
          Encoding::WriteKeyEvent({.restsOn = {},
                                   .hadSeen = {},
                                   .body = Encoding::SuspendDevice{.signer = {.device = author.Device(), .certificate = Name(0x12)},
                                                                   .place = place,
                                                                   .device = world.NodeAt(2).device,
                                                                   .cut = {}}});
        Assert::IsTrue(event.has_value());
        const Bytes bytes = event.value_or(Bytes{});
        const Hash256 link = Encoding::LinkOf(author.Device(), place, Encoding::LinkKind::KeyEvent, KeyEventName(bytes));
        SyncWorld::Require(1, world.Ask(1, Encoding::BrokerToStore{Encoding::CommitEntries{
                                             {Encoding::CommitKeyEvent{bytes}, Encoding::CommitSignatures{SignaturesOver(link)}}}}));
      }
      Assert::IsTrue(world.Write(0, value));
      // A cache device holds the change and not what it leads to, so the version itself does not get through it.
      Assert::IsTrue(isCache || world.RunUntilHolds(1, value, 3, 5 * MINUTE));
      world.RunFor(5 * MINUTE);
      Assert::IsTrue(*saidCount != 0, L"the third machine was not asked for the change");
      const std::vector<Hash256> writes = WritesOf(world, 1, value);
      const std::set<Hash256> by = NotesOf(world, 1, writes[1]).stoodLongBy;
      Assert::IsTrue(speaker == Speaker::Home ? by == std::set{world.NodeAt(2).device} : by.empty(),
                     std::format(L"speaker {}: its word was taken, or a home device's was not", static_cast<int>(speaker)).c_str());
      Assert::IsFalse(world.NodeAt(1).isBroken);
    }
  }

  TEST_METHOD(ALockedDevicesWordIsNotTakenAndPutsOutNoneThatItSaidBefore)
  {
    // As above, by way of a home device that is locked (ADR-144). Whoever has it could speak of many versions, and of
    // one device's words only the latest stand: those it said itself would no longer keep what they kept.
    SyncWorld world(3, 3, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, SHORT, SHORT_DAYS);
    Begin(world);
    const Hash256 value = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, value));
    Assert::IsTrue(world.Write(0, value));
    Assert::IsTrue(world.RunUntilHolds(1, value, 2, 2 * MINUTE) && world.RunUntilHolds(2, value, 2, 2 * MINUTE));
    world.Cut(0, 1);
    const std::set<Hash256> third{world.NodeAt(2).device};
    const auto saidCount = SayStoodLong(world, 1, 2);
    Assert::IsTrue(world.Write(0, value));
    Assert::IsTrue(world.RunUntilHolds(1, value, 3, 5 * MINUTE));
    world.RunFor(2 * MINUTE);
    const std::size_t saidBefore = *saidCount;
    Assert::IsTrue(NotesOf(world, 1, WritesOf(world, 1, value)[1]).stoodLongBy == third, L"the word it said unlocked was not taken");

    world.NodeAt(2).isLocked = true;
    Assert::IsTrue(world.Write(0, value));
    Assert::IsTrue(world.RunUntilHolds(1, value, 4, 5 * MINUTE), L"the locked device's items were not taken");
    world.RunFor(2 * MINUTE);
    Assert::IsTrue(*saidCount > saidBefore, L"the locked device said nothing");
    const std::vector<Hash256> writes = WritesOf(world, 1, value);
    Assert::IsTrue(NotesOf(world, 1, writes[2]).stoodLongBy.empty(), L"a locked device's word was taken");
    Assert::IsTrue(NotesOf(world, 1, writes[1]).stoodLongBy == third, L"what the device said unlocked was put out");
    Assert::IsFalse(world.NodeAt(1).isBroken);
  }

  TEST_METHOD(AnAnswerThatSaysAVersionStoodLongThatItCouldNotSpeakOfIsNotTaken)
  {
    SyncWorld world(4, 2, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, {}, SHORT, SHORT_DAYS);
    Begin(world);
    const Hash256 value = world.MustCreateValue(0);
    Assert::IsTrue(world.Write(0, value));
    Assert::IsTrue(world.Write(0, value));
    Assert::IsTrue(world.RunUntilHolds(1, value, 2, 2 * MINUTE));
    const std::vector<Hash256> writes = WritesOf(world, 1, value);
    // With the third version it speaks of the first, which that version did not come after.
    const auto saidCount = SayStoodLong(world, 1, 0, {writes[0]});
    Assert::IsTrue(world.Write(0, value));
    world.RunFor(5 * MINUTE);
    Assert::IsTrue(*saidCount != 0);
    Assert::AreEqual(std::size_t{2}, WritesOf(world, 1, value).size(), L"something of the answer was taken");
    Assert::IsTrue(NotesOf(world, 1, writes[0]).stoodLongBy.empty());
    world.NodeAt(1).rewriteAnswer = nullptr;
    Assert::IsTrue(world.RunUntilHolds(1, value, 3, 30 * MINUTE), L"the store did not take the honest answer later");
  }

  TEST_METHOD(StoresThatLetOldVersionsGoAreWrittenAnewAndGoDownAndEndWhole)
  {
    // Written anew whenever a store has grown by a tenth, a little in each turn: so a version is due while a copy is
    // made, a copy begins right after a version went, and a machine goes down between the two, in either order.
    constexpr ObjectStoreCore::RewriteRule OFTEN{.storeBytesMin = 1, .deadPercentMin = 0, .growthPercent = 10, .turnBytesMax = 4000};
    for (std::uint64_t seed = 1; seed != 4; ++seed)
    {
      SyncWorld world(seed, 3, {}, ObjectStoreCore::HELD_BYTES_MAX, {}, OFTEN, SHORT, SHORT_DAYS);
      Begin(world);
      world.ComeBackOn(true);
      const Hash256 value = world.MustCreateValue(0);
      std::uint64_t chosen = seed * 0x9E3779B97F4A7C15u;
      const auto choose = [&chosen](std::uint64_t _below)
      {
        chosen = chosen * 6364136223846793005u + 1442695040888963407u;
        return (chosen >> 33u) % _below;
      };
      const auto state = [&world]
      {
        for (std::size_t node = 0; node != world.NodeCount(); ++node)
        {
          if (world.IsOn(node))
          {
            // As a broker and a runtime that start.
            world.StateSelfIfOn(node);
            static_cast<void>(world.Ask(node, Encoding::RuntimeToStore{Encoding::StatePinned{}}));
          }
        }
      };
      // Six days, a version every quarter of a day, and a machine down somewhere in each quarter.
      for (std::size_t quarter = 0; quarter != 24; ++quarter)
      {
        if (world.IsOn(0))
        {
          static_cast<void>(world.Write(0, value));
        }
        world.PlanCrash(static_cast<std::size_t>(choose(world.NodeCount())), 1 + choose(40'000));
        world.RunFor(SHORT_DAYS.dayNanoseconds / 4);
        state();
      }
      world.RunFor(MINUTE);
      state();
      Assert::IsTrue(world.Write(0, value));
      world.RunFor(4 * SHORT_DAYS.dayNanoseconds);
      const std::vector<Hash256> writes = WritesOf(world, 0, value);
      Assert::IsTrue(writes.size() > 8, std::format(L"seed {}: hardly a version was written", seed).c_str());
      for (std::size_t node = 0; node != world.NodeCount(); ++node)
      {
        const std::wstring where = std::format(L"seed {}, machine {}: ", seed, node);
        Assert::IsTrue(world.IsOn(node) && !world.NodeAt(node).isBroken && !world.NodeAt(node).storeExitStatus,
                       (where + L"the store is not up, or said what does not read").c_str());
        world.RequireWhole(node);
        Assert::IsTrue(WritesOf(world, node, value) == writes, (where + L"it holds other versions than the writer").c_str());
        Assert::IsTrue(NotesOf(world, node, writes.back()).content == ObjectStoreCore::VersionContent::Here,
                       (where + L"the value went").c_str());
        const auto givenUpCount = std::ranges::count_if(
          writes, [&](const Hash256& _write) { return NotesOf(world, node, _write).content == ObjectStoreCore::VersionContent::GivenUp; });
        Assert::IsTrue(givenUpCount > 3, (where + L"hardly a version went").c_str());
        Assert::IsTrue(world.Index(node)->Generation() > 2, (where + L"the store was hardly written anew").c_str());
        // The value reads.
        const auto read = world.Ask(node, Encoding::RuntimeToStore{Encoding::ReadObject{value}});
        Assert::IsTrue(SyncWorld::ResultsOf<Encoding::ObjectRead>(read) != nullptr, (where + L"the value does not read").c_str());
      }
    }
  }
};

} // namespace Neuron::ObjectStoreCoreTests
