// Tests/SystemTests/LifecycleTests.cpp
//
// The events of a device's life between two whole installations (Design/Identity.md, "Device lifecycle"; ADR-076,
// ADR-077). The person at the screen is played by the fixture tool, which leaves requests for a stopped installation's
// identity broker, and a root key's holder by the fixture's software root keys, which are not secrets.
#include "pch.h"
#include "CppUnitTest.h"

#include "Encoding/KeyEvent.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/StoreRecord.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/FixtureCore/OwnerBox.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <variant>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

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
struct Home
{
  explicit Home(std::uint64_t _seed)
    : pair(_seed)
  {
  }

  [[nodiscard]] static Bytes Request(const Encoding::IdentityRequest& _request)
  {
    return *Encoding::WriteOwnerRequest({.desk = Encoding::OwnerDesk::Identity, .body = *Encoding::WriteIdentityRequest(_request)});
  }

  /// The outbox a machine's broker last made durable.
  [[nodiscard]] Encoding::OwnerOutbox OutboxOf(Side _side) const
  {
    Encoding::OwnerOutbox outbox;
    for (const Bytes& bytes : pair.StoreRecordsOf(_side))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      if (commit == nullptr)
      {
        continue;
      }
      for (const Encoding::StoreEntry& entry : commit->entries)
      {
        const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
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
      records.push_back(Request(request));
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

  /// A root key's holder has the broker at one machine prepare an event, signs it, and hands it to the brokers named.
  /// Every machine named is stopped when this is called, and runs when it returns.
  Encoding::SignedRecord SignAndSubmit(Side _preparer, const Encoding::KeyEventWish& _wish, std::initializer_list<Side> _submitAt)
  {
    const Crypto::Hash256 rootKey = FixtureCore::RootKeyName(FIXTURE_SEED, FixtureCore::FixtureRootKey::One).value_or(Crypto::Hash256{});
    const auto prepared = Done<Encoding::EventPrepared>(Ask(_preparer, {Encoding::AskPrepare{.rootKey = rootKey, .wish = _wish}}).front());
    const auto event = FixtureCore::SignWithRootKey(FIXTURE_SEED, FixtureCore::FixtureRootKey::One, prepared.event);
    Assert::IsTrue(event.has_value());
    StopAt(_preparer);
    for (const Side side : _submitAt)
    {
      const auto submitted = Done<Encoding::EventSubmitted>(Ask(side, {Encoding::AskSubmit{*event}}).front());
      Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts);
    }
    if (std::ranges::find(_submitAt, _preparer) == _submitAt.end())
    {
      pair.Launch(_preparer);
    }
    return *event;
  }

  /// The event that adds one more node: the edge's own, with other keys. The fixture's keys are not secrets.
  [[nodiscard]] Encoding::KeyEventWish SecondNode() const
  {
    for (const Bytes& bytes : pair.StoreRecordsOf(Side::Center))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      const auto* held =
        commit != nullptr && !commit->entries.empty() ? std::get_if<Encoding::KeyEventEntry>(&commit->entries.front()) : nullptr;
      const auto event = held != nullptr ? Encoding::ReadKeyEvent(held->event) : std::unexpected(Encoding::EncodingFault::Truncated);
      const auto* added = event ? std::get_if<Encoding::AddDevice>(&event->body) : nullptr;
      if (added != nullptr && added->role == Encoding::DeviceRole::Node)
      {
        Encoding::AddDevice second = *added;
        for (Encoding::PublicKey& key : second.signingKeys.keys)
        {
          key.bytes.front() ^= 1u; // a key nobody holds: the device is known, and never heard from
        }
        return second;
      }
    }
    pair.Fail("the fixture has no node");
    return Encoding::AddDevice{};
  }

  /// Whether a machine's store holds this key event.
  [[nodiscard]] bool HoldsEvent(Side _side, const Bytes& _event) const
  {
    for (const Bytes& bytes : pair.StoreRecordsOf(_side))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      if (commit != nullptr && std::ranges::any_of(commit->entries,
                                                   [&_event](const Encoding::StoreEntry& _entry)
                                                   {
                                                     const auto* held = std::get_if<Encoding::KeyEventEntry>(&_entry);
                                                     return held != nullptr && held->event == _event;
                                                   }))
      {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] Encoding::KnownDevice Known(const Encoding::DevicesKnown& _known, const Crypto::Hash256& _device) const
  {
    const auto found = std::ranges::find(_known.devices, _device, &Encoding::KnownDevice::device);
    if (found == _known.devices.end())
    {
      pair.Fail("a device is not known");
    }
    return found != _known.devices.end() ? *found : Encoding::KnownDevice{};
  }

  SimulatedPair pair;
  const FixtureCore::FixtureNames& names = Fixture().names;
};

} // namespace

TEST_CLASS(LifecycleTests)
{
public:
  TEST_METHOD(ASuspendedDeviceIsRefusedUntilARootKeyLiftsIt)
  {
    Home home(1);
    // The person at the center suspends the edge before the edge has asked for anything.
    const auto suspended = home.Ask(Side::Center, {Encoding::AskSuspend{.device = home.names.edgeDevice}, Encoding::AskDevices{}});
    Assert::IsTrue(suspended[0].outcome == PCode::Outcome::Done);
    Assert::IsTrue(home.Known(home.Done<Encoding::DevicesKnown>(suspended[1]), home.names.edgeDevice).isSuspended);
    home.pair.Launch(Side::Edge);
    // The edge has not heard, and asks. The center takes nothing from it and sends it nothing.
    home.pair.RequireSaid(Side::Edge, "caller: record: done, the tally is 1, the post is owed", CALLER_NANOSECONDS_MAX);
    home.pair.Simulation().RunFor(30 * SECOND);
    Assert::IsTrue(home.pair.WritesOf(Side::Center, home.names.mergeObject).empty(), L"the center took a suspended device's write");
    Assert::IsTrue(home.pair.WritesOf(Side::Center, home.names.centralObject).empty(), L"the center served a suspended device's call");

    // You come back with a root key and lift the suspension, accepting everything the edge signed meanwhile. The
    // suspended device is told at its own screen: nobody speaks to it.
    home.StopAt(Side::Center);
    home.StopAt(Side::Edge);
    home.SignAndSubmit(Side::Center, Encoding::LiftWish{.device = home.names.edgeDevice, .accepted = Encoding::AcceptEverything{}},
                       {Side::Center, Side::Edge});
    if (!home.pair.Simulation().RunUntil([&home] { return home.pair.IsReconciled(); }, CALLER_NANOSECONDS_MAX))
    {
      home.pair.Fail("after the lift the two did not come to hold the same");
    }
    Assert::IsTrue(home.pair.Lines(Side::Edge, "new working key").empty(), L"a lift that accepts everything needs no new key");
  }

  TEST_METHOD(AfterALiftThatAcceptsNothingADeviceServesUnderANewKey)
  {
    Home home(2);
    const auto suspended = home.Ask(Side::Center, {Encoding::AskSuspend{.device = home.names.edgeDevice}});
    Assert::IsTrue(suspended[0].outcome == PCode::Outcome::Done);
    home.StopAt(Side::Center);
    home.SignAndSubmit(Side::Center, Encoding::LiftWish{.device = home.names.edgeDevice, .accepted = Encoding::AcceptNothing{}},
                       {Side::Center, Side::Edge});
    home.pair.RequireSaid(Side::Edge, "starts again under a new working key", ANSWER_NANOSECONDS_MAX);
    // Under the new key the center hears it again and serves it: what the caller asks for arrives.
    if (!home.pair.Simulation().RunUntil([&home] { return home.pair.IsReconciled(); }, CALLER_NANOSECONDS_MAX))
    {
      home.pair.Fail("under its new working key the edge was not served");
    }
    Assert::AreEqual(std::size_t{1}, home.pair.Lines(Side::Edge, "starts again under a new working key").size());
  }

  TEST_METHOD(WhatARootKeySaysReachesTheOtherAndARemovedDeviceIsToldNoMore)
  {
    Home home(3);
    home.pair.LaunchBoth();
    home.pair.RequireSaid(Side::Edge, CALLER_IS_DONE, CALLER_NANOSECONDS_MAX);
    if (!home.pair.Simulation().RunUntil([&home] { return home.pair.IsReconciled(); }, CALLER_NANOSECONDS_MAX))
    {
      home.pair.Fail("the two did not reconcile before anything was asked");
    }
    // A root key lowers the time floor at the center, and the edge hears of it by sync.
    home.StopAt(Side::Center);
    const Encoding::SignedRecord lowered =
      home.SignAndSubmit(Side::Center, Encoding::LowerTimeFloor{.timeNanoseconds = 1'800'000'000 * SECOND}, {Side::Center});
    if (!home.pair.Simulation().RunUntil([&home, &lowered] { return home.HoldsEvent(Side::Edge, lowered.record); }, ANSWER_NANOSECONDS_MAX))
    {
      home.pair.Fail("a root key's event did not reach the other installation");
    }
    // A root key adds a device, a second node whose keys the person brought along, and the edge hears of that too.
    home.StopAt(Side::Center);
    const Encoding::SignedRecord added = home.SignAndSubmit(Side::Center, home.SecondNode(), {Side::Center});
    if (!home.pair.Simulation().RunUntil([&home, &added] { return home.HoldsEvent(Side::Edge, added.record); }, ANSWER_NANOSECONDS_MAX))
    {
      home.pair.Fail("the event that adds a device did not reach the other installation");
    }
    // The edge is removed, and the center takes over what it decided. The center serves it no more, so the edge is not told.
    home.StopAt(Side::Center);
    const Encoding::SignedRecord removal = home.SignAndSubmit(
      Side::Center, Encoding::RemoveWish{.device = home.names.edgeDevice, .isInherited = true, .keeps = {}}, {Side::Center});
    home.StopAt(Side::Center);
    const auto known = home.Done<Encoding::DevicesKnown>(home.Ask(Side::Center, {Encoding::AskDevices{}}).front());
    const Encoding::KnownDevice edge = home.Known(known, home.names.edgeDevice);
    Assert::IsTrue(edge.isRemoved && edge.heir == home.names.centerDevice);
    Assert::IsFalse(known.isContested);
    Assert::AreEqual(std::size_t{3}, known.devices.size());
    Assert::IsTrue(home.HoldsEvent(Side::Center, removal.record));
    home.pair.Simulation().RunFor(30 * SECOND);
    Assert::IsFalse(home.HoldsEvent(Side::Edge, removal.record));
  }

  TEST_METHOD(TheFixtureToolsStepsSuspendLiftAndRemoveTheOtherMachine)
  {
    // What Fixture.exe --identity leaves in a stopped center, carried out by its broker when it starts.
    using Step = FixtureCore::IdentityStep;
    Home home(5);
    const auto take = [&](Step _step)
    {
      const auto done = home.pair.IdentityStep(Side::Center, _step);
      Assert::IsTrue(done.has_value() && *done);
      home.pair.Launch(Side::Center);
      home.pair.Simulation().RunFor(10 * SECOND);
      home.StopAt(Side::Center);
      const auto checked = home.pair.IdentityStep(Side::Center, Step::Check);
      Assert::IsTrue(checked.has_value() && *checked, L"the broker did not do what the tool left");
    };
    const auto suspended = [&] { return home.Done<Encoding::DevicesKnown>(home.Ask(Side::Center, {Encoding::AskDevices{}}).front()); };
    take(Step::Suspend);
    Assert::IsTrue(home.Known(suspended(), home.names.edgeDevice).isSuspended);
    home.StopAt(Side::Center);
    take(Step::PrepareLift);
    take(Step::Submit);
    Assert::IsFalse(home.Known(suspended(), home.names.edgeDevice).isSuspended);
    home.StopAt(Side::Center);
    take(Step::PrepareRemove);
    take(Step::Submit);
    Assert::IsTrue(home.Known(suspended(), home.names.edgeDevice).isRemoved);
  }

  TEST_METHOD(ALiftSubmittedAtOneMachineReachesTheSuspendedOneByItself)
  {
    // The two-machine test's order (Design/Demonstrator.md): the other machine keeps running all the way.
    Home home(5);
    const auto suspended = home.Ask(Side::Center, {Encoding::AskSuspend{.device = home.names.edgeDevice}});
    Assert::IsTrue(suspended[0].outcome == PCode::Outcome::Done);
    home.pair.Launch(Side::Edge);
    home.pair.RequireSaid(Side::Edge, "the post is owed", CALLER_NANOSECONDS_MAX);
    home.StopAt(Side::Center);
    home.SignAndSubmit(Side::Center, Encoding::LiftWish{.device = home.names.edgeDevice, .accepted = Encoding::AcceptNothing{}},
                       {Side::Center});
    home.pair.RequireSaid(Side::Edge, "starts again under a new working key", CALLER_NANOSECONDS_MAX);
    if (!home.pair.Simulation().RunUntil([&home] { return home.pair.IsReconciled(); }, CALLER_NANOSECONDS_MAX))
    {
      home.pair.Fail("after the lift the two did not come to hold the same");
    }
    Microsoft::VisualStudio::CppUnitTestFramework::Logger::WriteMessage(
      std::format("writes at the center: {} merge, {} central\n", home.pair.WritesOf(Side::Center, home.names.mergeObject).size(),
                  home.pair.WritesOf(Side::Center, home.names.centralObject).size())
        .c_str());
  }

  TEST_METHOD(TheStolenBag)
  {
    // A thief holds the device you sit at, and suspends the other with it. That is all it can do.
    Home home(4);
    const auto suspended = home.Ask(Side::Center, {Encoding::AskSuspend{.device = home.names.edgeDevice}});
    Assert::IsTrue(suspended[0].outcome == PCode::Outcome::Done);
    home.pair.Launch(Side::Edge);
    home.pair.RequireSaid(Side::Edge, "the post is owed", CALLER_NANOSECONDS_MAX);

    // You return with a root key, to the device that is left, and remove what was stolen. The suspension it signed is
    // above the cut, which is the end of its chain as the edge holds it, so it never bites here.
    home.StopAt(Side::Edge);
    const Encoding::SignedRecord removal = home.SignAndSubmit(
      Side::Edge, Encoding::RemoveWish{.device = home.names.centerDevice, .isInherited = false, .keeps = {}}, {Side::Edge});
    home.StopAt(Side::Edge);
    const auto known = home.Done<Encoding::DevicesKnown>(home.Ask(Side::Edge, {Encoding::AskDevices{}}).front());
    Assert::IsTrue(home.Known(known, home.names.centerDevice).isRemoved);
    Assert::IsFalse(home.Known(known, home.names.edgeDevice).isSuspended);
    Assert::IsTrue(home.HoldsEvent(Side::Edge, removal.record));
    // The stolen device is told nothing more.
    home.pair.Simulation().RunFor(60 * SECOND);
    Assert::IsFalse(home.HoldsEvent(Side::Center, removal.record));
  }
};

} // namespace Neuron::SystemTests
