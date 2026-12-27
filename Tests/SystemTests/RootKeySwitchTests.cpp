// Tests/SystemTests/RootKeySwitchTests.cpp
//
// The switch to new root keys between two whole installations (Design/Identity.md, "The fallback key"; ADR-078). The
// person at the screen is played by the fixture tool, as in LifecycleTests.cpp, and so are the holders of the root
// keys and of the fallback key, none of which is a secret in a fixture.
#include "pch.h"
#include "CppUnitTest.h"

#include "Crypto/HashKind.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/StoreRecord.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/FixtureCore/OwnerBox.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string_view>
#include <variant>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
using Microsoft::VisualStudio::CppUnitTestFramework::Logger;

namespace Neuron::SystemTests
{
namespace
{

using Bytes = std::vector<std::uint8_t>;

constexpr FixtureCore::FixtureSeed FIXTURE_SEED = 1;
constexpr std::uint64_t ANSWER_NANOSECONDS_MAX = 120 * SECOND;
constexpr std::uint64_t CALLER_NANOSECONDS_MAX = 300 * SECOND;
constexpr std::string_view CALLER_IS_DONE = "caller: record: done";

/// Two installations and the person who owns them.
struct Owner
{
  explicit Owner(std::uint64_t _seed)
    : pair(_seed)
  {
  }

  /// Every key event a machine's store was given, in the order it was.
  [[nodiscard]] std::vector<Bytes> EventsOf(Side _side) const
  {
    std::vector<Bytes> events;
    for (const Bytes& bytes : pair.StoreRecordsOf(_side))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (std::size_t index = 0; commit != nullptr && index < commit->entries.size(); ++index)
      {
        if (const auto* held = std::get_if<Encoding::KeyEventEntry>(&commit->entries[index]))
        {
          events.push_back(held->event);
        }
      }
    }
    return events;
  }

  [[nodiscard]] bool HoldsEvent(Side _side, const Bytes& _event) const
  {
    return std::ranges::contains(EventsOf(_side), _event);
  }

  /// The outbox a machine's broker last made durable.
  [[nodiscard]] Encoding::OwnerOutbox OutboxOf(Side _side) const
  {
    Encoding::OwnerOutbox outbox;
    for (const Bytes& bytes : pair.StoreRecordsOf(_side))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (std::size_t index = 0; commit != nullptr && index < commit->entries.size(); ++index)
      {
        const auto* kept = std::get_if<Encoding::KeptValueEntry>(&commit->entries[index]);
        if (kept != nullptr && kept->service == Encoding::KeepingService::Broker && kept->name == Encoding::KEPT_OWNER_OUTBOX &&
            kept->value)
        {
          outbox = Encoding::ReadOwnerOutbox(*kept->value).value_or(outbox);
        }
      }
    }
    return outbox;
  }

  /// Leaves requests at a machine that is stopped, starts it, and gives the broker's answers once it has carried all out.
  [[nodiscard]] std::vector<Encoding::OwnerAnswer> Ask(Side _side, const std::vector<Encoding::IdentityRequest>& _requests)
  {
    std::vector<Bytes> records;
    records.reserve(_requests.size());
    for (const Encoding::IdentityRequest& request : _requests)
    {
      records.push_back(
        *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(request)}));
    }
    const FixtureCore::OwnerBoxes boxes = pair.ExchangeOwnerBoxes(_side, records);
    pair.Launch(_side);
    const std::uint64_t until = pair.Simulation().NowNanoseconds() + ANSWER_NANOSECONDS_MAX;
    Encoding::OwnerOutbox outbox;
    while (outbox.doneThrough < boxes.lastNumber && pair.Simulation().NowNanoseconds() < until)
    {
      pair.Simulation().RunFor(250 * MILLISECOND);
      outbox = OutboxOf(_side);
    }
    if (outbox.doneThrough < boxes.lastNumber)
    {
      pair.Fail("the broker did not carry out what the person asked");
    }
    std::vector<Encoding::OwnerAnswer> answers;
    for (const Encoding::NumberedRecord& answer : outbox.answers)
    {
      if (answer.number >= boxes.firstNumber)
      {
        answers.push_back(Encoding::ReadOwnerAnswer(answer.record).value_or(Encoding::OwnerAnswer{}));
      }
    }
    Assert::AreEqual(_requests.size(), answers.size());
    return answers;
  }

  template <class Result> [[nodiscard]] Result Done(const Encoding::OwnerAnswer& _answer) const
  {
    if (_answer.outcome != PCode::Outcome::Done)
    {
      pair.Fail(std::format("the broker refused what the person asked, with detail {}", _answer.detail));
    }
    const auto result = Encoding::ReadIdentityResult(_answer.body);
    Assert::IsTrue(result.has_value() && std::holds_alternative<Result>(*result));
    return std::get<Result>(*result);
  }

  void StopAt(Side _side)
  {
    Assert::IsTrue(pair.Stop(_side).has_value(), L"the installation did not stop");
  }

  void Reconcile(std::string_view _otherwise)
  {
    if (!pair.Simulation().RunUntil([this] { return pair.IsReconciled(); }, CALLER_NANOSECONDS_MAX))
    {
      pair.Fail(_otherwise);
    }
  }

  /// A node nobody of the household added: the edge's own event, with keys that nobody holds.
  [[nodiscard]] Encoding::AddDevice StrangersNode() const
  {
    for (const Bytes& bytes : EventsOf(Side::Center))
    {
      const auto event = Encoding::ReadKeyEvent(bytes);
      const auto* added = event ? std::get_if<Encoding::AddDevice>(&event->body) : nullptr;
      if (added != nullptr && added->role == Encoding::DeviceRole::Node)
      {
        Encoding::AddDevice second = *added;
        for (Encoding::PublicKey& key : second.signingKeys.keys)
        {
          key.bytes.front() ^= 1u;
        }
        return second;
      }
    }
    pair.Fail("the fixture has no node");
    return Encoding::AddDevice{};
  }

  SimulatedPair pair;
  const FixtureCore::FixtureNames& names = Fixture().names;
};

} // namespace

TEST_CLASS(RootKeySwitchTests)
{
public:
  TEST_METHOD(AForgedDeviceIsUndoneOnBothMachinesByASwitch)
  {
    Owner owner(5);
    owner.pair.LaunchBoth();
    owner.pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
    owner.Reconcile("the two did not reconcile before anything was asked");

    // Somebody who can sign as the first root key adds a node of their own at the center. Nothing tells that signature
    // from yours, so both machines take the node for a device of yours.
    const FixtureCore::FixtureRootKey one = FixtureCore::FixtureRootKey::One;
    const Crypto::Hash256 rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, one).value_or(Crypto::Hash256{});
    owner.StopAt(Side::Center);
    const auto forgedEvent = owner.Done<Encoding::EventPrepared>(
      owner.Ask(Side::Center, {Encoding::AskPrepare{.rootKey = rootKey, .wish = owner.StrangersNode()}}).front());
    const auto forged = FixtureCore::SignWithRootKey(FIXTURE_SEED, one, forgedEvent.event);
    Assert::IsTrue(forged.has_value());
    const Crypto::Hash256 forgedDevice = Crypto::HashOf(Crypto::HashKind::KeyEvent, forged->record);
    owner.StopAt(Side::Center);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {Encoding::AskSubmit{*forged}}).front()).counts);
    if (!owner.pair.Simulation().RunUntil([&] { return owner.HoldsEvent(Side::Edge, forged->record); }, ANSWER_NANOSECONDS_MAX))
    {
      owner.pair.Fail("the forged event did not reach the other installation");
    }

    // You see a device that is not yours, and take the fallback key out. The center shows what a switch that leaves
    // that event out would void, before anything is signed.
    const auto wish = FixtureCore::SwitchWishFor(FIXTURE_SEED, {forgedDevice});
    Assert::IsTrue(wish.has_value());
    owner.StopAt(Side::Center);
    const auto prepared = owner.Done<Encoding::SwitchPrepared>(
      owner.Ask(Side::Center, {Encoding::AskDevices{}, Encoding::AskPrepare{.rootKey = rootKey, .wish = *wish}}).back());
    Assert::IsTrue(prepared.devicesLost == std::vector{forgedDevice});
    Assert::IsTrue(prepared.eventsVoided == std::vector{forgedDevice});
    Assert::AreEqual(std::size_t{2}, prepared.rootKeys.size());
    Assert::AreEqual(std::size_t{2}, prepared.rootKeysEnded.size());
    Assert::IsTrue(prepared.devicesBack.empty() && !prepared.endsContest);

    // The fallback key and a root key sign it, the new root keys show themselves, and the center takes it.
    const auto signedSwitch = FixtureCore::SignSwitch(FIXTURE_SEED, one, prepared.event);
    Assert::IsTrue(signedSwitch.has_value());
    owner.StopAt(Side::Center);
    const auto answers = owner.Ask(Side::Center, {*signedSwitch, Encoding::AskDevices{}});
    const auto submitted = owner.Done<Encoding::EventSubmitted>(answers[0]);
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
    const auto atCenter = owner.Done<Encoding::DevicesKnown>(answers[1]);
    Assert::IsTrue(atCenter.rootKeys == prepared.rootKeys);
    Assert::IsFalse(std::ranges::contains(atCenter.devices, forgedDevice, &Encoding::KnownDevice::device));
    Assert::AreEqual(std::size_t{2}, atCenter.devices.size());

    // The edge hears of the switch as of any event, and comes to the same: the forged node is no device of yours, the
    // root keys are the new ones, and the two of you go on as before.
    if (!owner.pair.Simulation().RunUntil([&] { return owner.HoldsEvent(Side::Edge, prepared.event); }, ANSWER_NANOSECONDS_MAX))
    {
      owner.pair.Fail("the switch did not reach the other installation");
    }
    owner.Reconcile("after the switch the two did not come to hold the same");
    owner.StopAt(Side::Edge);
    const auto atEdge = owner.Done<Encoding::DevicesKnown>(owner.Ask(Side::Edge, {Encoding::AskDevices{}}).front());
    Assert::IsTrue(atEdge.rootKeys == prepared.rootKeys);
    Assert::IsFalse(atEdge.isContested);
    Assert::IsFalse(std::ranges::contains(atEdge.devices, forgedDevice, &Encoding::KnownDevice::device));
    Assert::AreEqual(std::size_t{2}, atEdge.devices.size());
    Assert::IsTrue(owner.pair.Lines(Side::Edge, "no longer a device of yours").empty());
    Assert::IsTrue(owner.pair.Lines(Side::Center, "no longer a device of yours").empty());
  }

  TEST_METHOD(ReviewARivalSwitchContestsOnBothMachinesWhicheverHeardOfWhatFirst)
  {
    Owner owner(9);
    owner.pair.LaunchBoth();
    owner.pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
    owner.Reconcile("the two did not reconcile before anything was asked");

    // A thief holds the second root key and the paper of the fallback key. While the edge is off they add a node of
    // their own at the center, and sign a switch there that rests on it.
    const FixtureCore::FixtureRootKey one = FixtureCore::FixtureRootKey::One;
    const FixtureCore::FixtureRootKey two = FixtureCore::FixtureRootKey::Two;
    const Crypto::Hash256 ownersKey = FixtureCore::RootKeyName(FIXTURE_SEED, one).value_or(Crypto::Hash256{});
    const Crypto::Hash256 thiefsKey = FixtureCore::RootKeyName(FIXTURE_SEED, two).value_or(Crypto::Hash256{});
    const auto wish = FixtureCore::SwitchWishFor(FIXTURE_SEED, {});
    Assert::IsTrue(wish.has_value());
    owner.StopAt(Side::Edge);
    owner.StopAt(Side::Center);
    const auto forgedEvent = owner.Done<Encoding::EventPrepared>(
      owner.Ask(Side::Center, {Encoding::AskPrepare{.rootKey = thiefsKey, .wish = owner.StrangersNode()}}).front());
    const auto forged = FixtureCore::SignWithRootKey(FIXTURE_SEED, two, forgedEvent.event);
    Assert::IsTrue(forged.has_value());
    owner.StopAt(Side::Center);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {Encoding::AskSubmit{*forged}}).front()).counts);
    owner.StopAt(Side::Center);
    const auto rival =
      owner.Done<Encoding::SwitchPrepared>(owner.Ask(Side::Center, {Encoding::AskPrepare{.rootKey = thiefsKey, .wish = *wish}}).front());
    const auto signedRival = FixtureCore::SignSwitch(FIXTURE_SEED, two, rival.event);
    Assert::IsTrue(signedRival.has_value());
    owner.StopAt(Side::Center);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {*signedRival}).front()).verdict ==
                   Encoding::RecordVerdict::Taken);
    owner.StopAt(Side::Center);

    // The owner is at the edge, which has heard of neither, and switches there.
    const auto owners =
      owner.Done<Encoding::SwitchPrepared>(owner.Ask(Side::Edge, {Encoding::AskPrepare{.rootKey = ownersKey, .wish = *wish}}).front());
    Assert::IsFalse(owners.event == rival.event, L"the two switches are one event: the test is wrong");
    const auto signedOwners = FixtureCore::SignSwitch(FIXTURE_SEED, one, owners.event);
    Assert::IsTrue(signedOwners.has_value());
    owner.StopAt(Side::Edge);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Edge, {*signedOwners}).front()).counts);

    // Then the two reach each other.
    owner.pair.Launch(Side::Center);
    owner.pair.Simulation().RunFor(600 * SECOND);
    const auto knownAt = [&](Side _side)
    {
      owner.StopAt(_side);
      return owner.Done<Encoding::DevicesKnown>(owner.Ask(_side, {Encoding::AskDevices{}}).front());
    };
    const auto atCenter = knownAt(Side::Center);
    const auto atEdge = knownAt(Side::Edge);
    Logger::WriteMessage(atCenter.isContested ? L"center: contested" : L"center: not contested");
    Logger::WriteMessage(atEdge.isContested ? L"edge: contested" : L"edge: not contested");
    Logger::WriteMessage(owner.HoldsEvent(Side::Edge, rival.event) ? L"edge holds the rival switch"
                                                                   : L"edge does not hold the rival switch");
    Logger::WriteMessage(owner.HoldsEvent(Side::Center, owners.event) ? L"center holds the owner's switch"
                                                                      : L"center does not hold the owner's switch");
    Assert::IsTrue(atCenter.isContested == atEdge.isContested, L"the two machines disagree about the contest");
    Assert::IsTrue(atCenter.rootKeys == atEdge.rootKeys, L"the two machines disagree about the root keys");
  }

  TEST_METHOD(ReviewARivalSwitchThatIsHandedInAfterBothTookTheOwnersSwitchContestsOnBoth)
  {
    Owner owner(9);
    owner.pair.LaunchBoth();
    owner.pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
    owner.Reconcile("the two did not reconcile before anything was asked");

    // A thief holds the second root key and the paper of the fallback key. While the edge is off they add a node of
    // their own at the center, and sign a switch there that rests on it.
    const FixtureCore::FixtureRootKey one = FixtureCore::FixtureRootKey::One;
    const FixtureCore::FixtureRootKey two = FixtureCore::FixtureRootKey::Two;
    const Crypto::Hash256 ownersKey = FixtureCore::RootKeyName(FIXTURE_SEED, one).value_or(Crypto::Hash256{});
    const Crypto::Hash256 thiefsKey = FixtureCore::RootKeyName(FIXTURE_SEED, two).value_or(Crypto::Hash256{});
    const auto wish = FixtureCore::SwitchWishFor(FIXTURE_SEED, {});
    Assert::IsTrue(wish.has_value());
    owner.StopAt(Side::Edge);
    owner.StopAt(Side::Center);
    const auto forgedEvent = owner.Done<Encoding::EventPrepared>(
      owner.Ask(Side::Center, {Encoding::AskPrepare{.rootKey = thiefsKey, .wish = owner.StrangersNode()}}).front());
    const auto forged = FixtureCore::SignWithRootKey(FIXTURE_SEED, two, forgedEvent.event);
    Assert::IsTrue(forged.has_value());
    owner.StopAt(Side::Center);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {Encoding::AskSubmit{*forged}}).front()).counts);
    owner.StopAt(Side::Center);
    const auto rival =
      owner.Done<Encoding::SwitchPrepared>(owner.Ask(Side::Center, {Encoding::AskPrepare{.rootKey = thiefsKey, .wish = *wish}}).front());
    const auto signedRival = FixtureCore::SignSwitch(FIXTURE_SEED, two, rival.event);
    Assert::IsTrue(signedRival.has_value());
    owner.StopAt(Side::Center);

    // The owner is at the edge, which has heard of neither, and switches there.
    const auto owners =
      owner.Done<Encoding::SwitchPrepared>(owner.Ask(Side::Edge, {Encoding::AskPrepare{.rootKey = ownersKey, .wish = *wish}}).front());
    Assert::IsFalse(owners.event == rival.event, L"the two switches are one event: the test is wrong");
    const auto signedOwners = FixtureCore::SignSwitch(FIXTURE_SEED, one, owners.event);
    Assert::IsTrue(signedOwners.has_value());
    owner.StopAt(Side::Edge);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Edge, {*signedOwners}).front()).counts);

    // Then the two reach each other.
    owner.pair.Launch(Side::Center);
    owner.pair.Simulation().RunFor(600 * SECOND);
    Logger::WriteMessage(owner.HoldsEvent(Side::Center, owners.event) ? L"center took the owner's switch" : L"center did not take it");
    // Only now the thief hands the rival switch in, at the center.
    owner.StopAt(Side::Center);
    const auto handed = owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {*signedRival}).front());
    Logger::WriteMessage(std::format(L"the rival switch at the center: verdict {}", static_cast<int>(handed.verdict)).c_str());
    owner.pair.Simulation().RunFor(600 * SECOND);
    const auto knownAt = [&](Side _side)
    {
      owner.StopAt(_side);
      return owner.Done<Encoding::DevicesKnown>(owner.Ask(_side, {Encoding::AskDevices{}}).front());
    };
    const auto atCenter = knownAt(Side::Center);
    const auto atEdge = knownAt(Side::Edge);
    Logger::WriteMessage(atCenter.isContested ? L"center: contested" : L"center: not contested");
    Logger::WriteMessage(atEdge.isContested ? L"edge: contested" : L"edge: not contested");
    Logger::WriteMessage(owner.HoldsEvent(Side::Edge, rival.event) ? L"edge holds the rival switch"
                                                                   : L"edge does not hold the rival switch");
    Logger::WriteMessage(owner.HoldsEvent(Side::Center, owners.event) ? L"center holds the owner's switch"
                                                                      : L"center does not hold the owner's switch");
    Assert::IsTrue(atCenter.isContested == atEdge.isContested, L"the two machines disagree about the contest");
    Assert::IsTrue(atCenter.rootKeys == atEdge.rootKeys, L"the two machines disagree about the root keys");
  }

  TEST_METHOD(ReviewARivalSwitchThatRestsOnAForgedReplacementContestsOnBoth)
  {
    Owner owner(11);
    owner.pair.LaunchBoth();
    owner.pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
    owner.Reconcile("the two did not reconcile before anything was asked");

    // A thief holds the second root key and the paper of the fallback key. While the edge is off they replace the
    // first root key at the center by a key of their own, and write a switch by that key and the fallback key. That
    // switch rests on the forged replacement. They keep it back.
    const FixtureCore::FixtureRootKey one = FixtureCore::FixtureRootKey::One;
    const FixtureCore::FixtureRootKey two = FixtureCore::FixtureRootKey::Two;
    const FixtureCore::FixtureRootKey three = FixtureCore::FixtureRootKey::Three;
    const Crypto::Hash256 ownersKey = FixtureCore::RootKeyName(FIXTURE_SEED, one).value_or(Crypto::Hash256{});
    const Crypto::Hash256 stolenKey = FixtureCore::RootKeyName(FIXTURE_SEED, two).value_or(Crypto::Hash256{});
    const Crypto::Hash256 thiefsKey = FixtureCore::RootKeyName(FIXTURE_SEED, three).value_or(Crypto::Hash256{});
    const auto wish = FixtureCore::SwitchWishFor(FIXTURE_SEED, {});
    Assert::IsTrue(wish.has_value());
    Encoding::KeyGroup thiefsGroup;
    for (const Encoding::KeyGroup& group : wish->rootKeys)
    {
      if (Encoding::NameOf(group).value_or(Crypto::Hash256{}) == thiefsKey)
      {
        thiefsGroup = group;
      }
    }
    Assert::IsFalse(thiefsGroup.keys.empty(), L"the fixture's third key is not in its switch: the test is wrong");
    owner.StopAt(Side::Edge);
    owner.StopAt(Side::Center);
    const auto forgedEvent = owner.Done<Encoding::EventPrepared>(
      owner
        .Ask(Side::Center, {Encoding::AskPrepare{.rootKey = stolenKey,
                                                 .wish = Encoding::ReplaceRootKey{.removedKey = ownersKey, .addedKey = thiefsGroup}}})
        .front());
    const auto forged = FixtureCore::SignWithRootKey(FIXTURE_SEED, two, forgedEvent.event);
    Assert::IsTrue(forged.has_value());
    owner.StopAt(Side::Center);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {Encoding::AskSubmit{*forged}}).front()).counts);
    owner.StopAt(Side::Center);
    const auto rival =
      owner.Done<Encoding::SwitchPrepared>(owner.Ask(Side::Center, {Encoding::AskPrepare{.rootKey = thiefsKey, .wish = *wish}}).front());
    const auto signedRival = FixtureCore::SignSwitch(FIXTURE_SEED, three, rival.event);
    Assert::IsTrue(signedRival.has_value());
    const auto rivalRead = Encoding::ReadKeyEvent(rival.event);
    Assert::IsTrue(rivalRead.has_value() &&
                     std::ranges::contains(rivalRead->restsOn, Crypto::HashOf(Crypto::HashKind::KeyEvent, forged->record)),
                   L"the rival switch does not rest on the forged replacement: the test is wrong");
    owner.StopAt(Side::Center);

    // The owner is at the edge, which has heard of neither, and switches there with the first root key.
    const auto owners =
      owner.Done<Encoding::SwitchPrepared>(owner.Ask(Side::Edge, {Encoding::AskPrepare{.rootKey = ownersKey, .wish = *wish}}).front());
    const auto signedOwners = FixtureCore::SignSwitch(FIXTURE_SEED, one, owners.event);
    Assert::IsTrue(signedOwners.has_value());
    owner.StopAt(Side::Edge);
    Assert::IsTrue(owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Edge, {*signedOwners}).front()).counts);

    // The two meet. The edge hears of the forged replacement after its switch, and the center takes the switch.
    owner.pair.Launch(Side::Center);
    owner.pair.Simulation().RunFor(600 * SECOND);
    Logger::WriteMessage(owner.HoldsEvent(Side::Center, owners.event) ? L"center took the owner's switch" : L"center did not take it");
    // Only now the thief hands the rival switch in, at the center.
    owner.StopAt(Side::Center);
    const auto before = owner.Done<Encoding::DevicesKnown>(owner.Ask(Side::Center, {Encoding::AskDevices{}}).front());
    Logger::WriteMessage(before.isContested ? L"center before the rival: contested" : L"center before the rival: not contested");
    Logger::WriteMessage(owner.HoldsEvent(Side::Edge, forged->record) ? L"edge holds the forgery" : L"edge does not hold the forgery");
    owner.StopAt(Side::Center);
    const auto handed = owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {*signedRival}).front());
    Logger::WriteMessage(std::format(L"the rival switch at the center: verdict {}", static_cast<int>(handed.verdict)).c_str());
    owner.pair.Simulation().RunFor(1200 * SECOND);
    const auto knownAt = [&](Side _side)
    {
      owner.StopAt(_side);
      return owner.Done<Encoding::DevicesKnown>(owner.Ask(_side, {Encoding::AskDevices{}}).front());
    };
    const auto atCenter = knownAt(Side::Center);
    const auto atEdge = knownAt(Side::Edge);
    Logger::WriteMessage(atCenter.isContested ? L"center: contested" : L"center: not contested");
    Logger::WriteMessage(atEdge.isContested ? L"edge: contested" : L"edge: not contested");
    Assert::IsTrue(atCenter.isContested == atEdge.isContested, L"the two machines disagree about the contest");
    Assert::IsTrue(atCenter.rootKeys == atEdge.rootKeys, L"the two machines disagree about the root keys");
  }

  TEST_METHOD(ThreeReplacementsOfOneRootKeyLeaveBothMachinesOnTheSameRootKeys)
  {
    Owner owner(7);
    owner.pair.LaunchBoth();
    owner.pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
    owner.Reconcile("the two did not reconcile before anything was asked");

    // The first root key replaces the second three times. The center writes the first as any device would. The other
    // two are the same event with another new key, and the third also says that it had seen the first.
    const FixtureCore::FixtureRootKey one = FixtureCore::FixtureRootKey::One;
    const Crypto::Hash256 rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, one).value_or(Crypto::Hash256{});
    const Crypto::Hash256 replaced = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::Two).value_or(Crypto::Hash256{});
    const auto keyNumbered = [](std::uint8_t _number)
    {
      Bytes key(32, 0x66);
      key[0] = _number;
      return Encoding::KeyGroup{
        .keys = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = std::move(key)}}};
    };
    owner.StopAt(Side::Center);
    const auto prepared = owner.Done<Encoding::EventPrepared>(
      owner
        .Ask(Side::Center, {Encoding::AskPrepare{.rootKey = rootKey,
                                                 .wish = Encoding::ReplaceRootKey{.removedKey = replaced, .addedKey = keyNumbered(0)}}})
        .front());
    const auto nameOf = [](const Bytes& _event) { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event); };
    const auto remade = [&](std::uint8_t _number, const Crypto::Hash256* _names)
    {
      Encoding::KeyEvent event = Encoding::ReadKeyEvent(prepared.event).value_or(Encoding::KeyEvent{});
      std::get<Encoding::ReplaceRootKey>(event.body).addedKey = keyNumbered(_number);
      if (_names != nullptr)
      {
        event.hadSeen.push_back(*_names);
        std::ranges::sort(event.hadSeen);
      }
      return Encoding::WriteKeyEvent(event).value_or(Bytes{});
    };
    // Real hashes: a second below the first, and a third below the second.
    const Bytes first = prepared.event;
    const Crypto::Hash256 firstName = nameOf(first);
    Bytes second;
    Bytes third;
    for (std::uint8_t number = 1; number != 0 && third.empty(); ++number)
    {
      Bytes made = remade(number, second.empty() ? nullptr : &firstName);
      if (second.empty() && nameOf(made) < firstName)
      {
        second = std::move(made);
      }
      else if (!second.empty() && nameOf(made) < nameOf(second))
      {
        third = std::move(made);
      }
    }
    Assert::IsFalse(second.empty() || third.empty());
    const auto submit = [&](const Bytes& _event, bool _counts)
    {
      const auto signedEvent = FixtureCore::SignWithRootKey(FIXTURE_SEED, one, _event);
      Assert::IsTrue(signedEvent.has_value());
      owner.StopAt(Side::Center);
      const auto submitted = owner.Done<Encoding::EventSubmitted>(owner.Ask(Side::Center, {Encoding::AskSubmit{*signedEvent}}).front());
      Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts == _counts);
    };
    // The desk refuses one whose key was replaced meanwhile, so whoever signs a second gets it to the center without the
    // desk. Here the store of the stopped center is given it, as a commit of its own.
    const auto bringWithoutTheDesk = [&](const Bytes& _event)
    {
      const auto signedEvent = FixtureCore::SignWithRootKey(FIXTURE_SEED, one, _event);
      Assert::IsTrue(signedEvent.has_value());
      owner.StopAt(Side::Center);
      Assert::AreEqual(static_cast<std::uint32_t>(Encoding::ServiceDetail::KeyIsNoRootKey),
                       owner.Ask(Side::Center, {Encoding::AskSubmit{*signedEvent}}).front().detail);
      Assert::IsFalse(owner.HoldsEvent(Side::Center, _event));
      owner.StopAt(Side::Center);
      Encoding::StoreCommit commit;
      commit.entries.emplace_back(Encoding::KeyEventEntry{_event});
      commit.entries.emplace_back(Encoding::SignatureEntry{signedEvent->signatures});
      owner.pair.AppendRecord(Side::Center, Encoding::WriteStoreRecord(commit).value_or(Bytes{}));
      owner.pair.Launch(Side::Center);
    };
    const auto rootKeysAt = [&](Side _side)
    {
      owner.StopAt(_side);
      const auto known = owner.Done<Encoding::DevicesKnown>(owner.Ask(_side, {Encoding::AskDevices{}}).front());
      Assert::IsFalse(known.isContested);
      return known.rootKeys;
    };

    const auto keyOf = [](const Bytes& _event)
    {
      return Encoding::NameOf(
               std::get<Encoding::ReplaceRootKey>(Encoding::ReadKeyEvent(_event).value_or(Encoding::KeyEvent{}).body).addedKey)
        .value_or(Crypto::Hash256{});
    };
    const auto requireBothAt = [&](const Bytes& _event)
    {
      for (const Bytes* other : std::array<const Bytes*, 3>{&first, &second, &third})
      {
        const bool isRootKey = other == &_event;
        Assert::IsTrue(std::ranges::contains(rootKeysAt(Side::Center), keyOf(*other)) == isRootKey);
        Assert::IsTrue(std::ranges::contains(rootKeysAt(Side::Edge), keyOf(*other)) == isRootKey);
      }
    };

    // Both machines hear of the first. Then the edge is off while the center hears of the second, which has the lower
    // hash and takes the first's place, and of the third, which has the lowest. As the rules were, the center had dropped
    // the first by then, the third counted there although it names the first, and the edge, which held the first, never
    // took the third: when the edge came back both ended on the first, and handing the old events in again turned both
    // round. Now the center holds all three, and so does the edge once it is back (ADR-151).
    submit(first, true);
    if (!owner.pair.Simulation().RunUntil([&] { return owner.HoldsEvent(Side::Edge, first); }, ANSWER_NANOSECONDS_MAX))
    {
      owner.pair.Fail("the first replacement did not reach the other installation");
    }
    owner.StopAt(Side::Edge);
    bringWithoutTheDesk(second);
    Assert::IsTrue(std::ranges::contains(rootKeysAt(Side::Center), keyOf(second)));
    bringWithoutTheDesk(third);
    Assert::IsTrue(std::ranges::contains(rootKeysAt(Side::Center), keyOf(third)));
    owner.pair.Launch(Side::Edge);
    owner.pair.Simulation().RunFor(300 * SECOND);
    requireBothAt(third);
    Assert::IsTrue(owner.HoldsEvent(Side::Edge, second) && owner.HoldsEvent(Side::Edge, third));

    // Whoever has the three events hands them in again. They are held already, and nothing changes.
    for (const Bytes* event : std::array<const Bytes*, 3>{&second, &third, &first})
    {
      submit(*event, event == &third);
      owner.pair.Simulation().RunFor(60 * SECOND);
      requireBothAt(third);
    }
  }
};

} // namespace Neuron::SystemTests
