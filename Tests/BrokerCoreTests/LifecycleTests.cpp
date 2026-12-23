// Tests/BrokerCoreTests/LifecycleTests.cpp
//
// What a device does when the events of its own life reach it (Design/Identity.md, "Device lifecycle"): suspended it
// signs nothing, and after a lift it makes a new working key and serves again under it.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using BrokerCore::DetailOf;
using Encoding::ChangeVerdict;
using PCode::Detail;
using PCode::Outcome;

/// A broker on the laptop, which hears of key events as its store hands them over.
struct Life
{
  explicit Life(const Household& _house, std::size_t _self = LAPTOP)
    : machine(_house, {_self})
  {
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("is ready"); }), L"the broker did not start");
  }

  /// The store hands an event over and then holds it, as it does with what sync brought.
  void Hear(const Encoding::SignedRecord& _event)
  {
    const auto answer = machine.AskAsStore(0, Encoding::TakeKeyEvents{{_event}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(answer).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    Store().events.push_back(_event);
  }

  /// A version of the counter, which any home device writes.
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer Write(const Household& _house)
  {
    Encoding::ManifestChunk chunk{.address = Filled(1), .epoch = Filled(2), .writer = Filled(3)};
    const auto epoch = machine.Ask(0, Encoding::FindEpoch{.object = _house.counter, .epoch = {}});
    if (epoch.outcome == Outcome::Done)
    {
      chunk.epoch = ResultOf<Encoding::EpochFound>(epoch).epoch;
      chunk.writer = ResultOf<Encoding::EpochFound>(epoch).writer;
    }
    return machine.Ask(0, Encoding::CommitVersion{.object = _house.counter,
                                                  .follows = {_house.counter},
                                                  .delegation = {},
                                                  .intent = {},
                                                  .objectType = 2,
                                                  .contentVersion = 1,
                                                  .chunks = {chunk},
                                                  .served = {},
                                                  .kept = {}});
  }

  /// Offers the events in this order, again and again, until each was taken or nothing more is: one that rests on
  /// another waits for it, as it does when sync brings them.
  void HearAll(std::vector<Encoding::SignedRecord> _events)
  {
    for (bool wasTaken = true; wasTaken && !_events.empty();)
    {
      wasTaken = false;
      for (auto event = _events.begin(); event != _events.end();)
      {
        const auto answer = machine.AskAsStore(0, Encoding::TakeKeyEvents{{*event}});
        if (ResultOf<Encoding::KeyEventsTaken>(answer).verdicts != std::vector{Encoding::RecordVerdict::Taken})
        {
          ++event;
          continue;
        }
        Store().events.push_back(*event);
        event = _events.erase(event);
        wasTaken = true;
      }
    }
    Assert::IsTrue(_events.empty(), L"an event was never taken");
  }

  /// What the person at the screen is shown of their devices.
  [[nodiscard]] Encoding::DevicesKnown Devices()
  {
    const auto answer = machine.Ask(0, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                                         {.desk = Encoding::OwnerDesk::Identity,
                                          .body = *Encoding::WriteIdentityRequest(Encoding::IdentityRequest{Encoding::AskDevices{}})})});
    const auto read = Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
    return std::get<Encoding::DevicesKnown>(*Encoding::ReadIdentityResult(read->body));
  }

  [[nodiscard]] StoreStandIn& Store() const
  {
    return machine.At(0).store;
  }

  Machine machine;
};

} // namespace

TEST_CLASS(LifecycleTests)
{
public:
  TEST_METHOD(ALiftedDeviceServesAgainUnderANewWorkingKey)
  {
    Household house;
    const Hash256 laptop = house.devices[LAPTOP].name;
    Life life(house);
    life.Start();
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(life.Write(house).outcome));
    const Encoding::DeviceKeys before = *Encoding::ReadDeviceKeys(life.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS));

    // The center suspends the laptop, and the laptop signs nothing from then on.
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    house.Show(suspension);
    life.Hear(suspension);
    Assert::AreEqual(DetailOf(Detail::CapabilityRevoked), life.Write(house).detail);

    // A root key lifts it and accepts nothing of what the laptop signed meanwhile. The laptop makes a new working key,
    // has the store keep it with its certificate, and ends to start again under it.
    const Encoding::SignedRecord lift =
      house.RootEvent(Encoding::LiftSuspension{.device = laptop, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    const Hash256 liftName = Crypto::HashOf(Crypto::HashKind::KeyEvent, lift.record);
    const std::size_t credentialsBefore = life.Store().credentials.size();
    static_cast<void>(life.machine.AskAsStore(0, Encoding::TakeKeyEvents{{lift}}));
    life.Store().events.push_back(lift);
    Assert::IsTrue(life.machine.RunUntil([&life] { return life.machine.At(0).exitStatus.has_value(); }), L"the broker went on");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(life.machine.At(0).exitStatus));

    const Encoding::DeviceKeys after = *Encoding::ReadDeviceKeys(life.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsTrue(after.deviceKeys == before.deviceKeys && after.unwrappingKeys == before.unwrappingKeys);
    Assert::IsFalse(after.workingKeys == before.workingKeys);
    Assert::IsFalse(after.certificate == before.certificate);
    Assert::AreEqual(credentialsBefore + 1, life.Store().credentials.size());
    const Credential& kept = life.Store().credentials.back();
    Assert::IsTrue(Encoding::NameOf(kept) == after.certificate);
    const auto certificate = Encoding::ReadWorkingKeyCertificate(kept.item);
    Assert::IsTrue(certificate->device == laptop && certificate->position == Encoding::LogPosition{liftName});
    Assert::IsFalse(life.Store().isBroken);

    // Started again from what the store holds, it writes, and its own judgment admits what it wrote.
    Life again(house);
    again.Store() = life.Store();
    again.Start();
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(again.Write(house).outcome));
    const auto judged = again.machine.Ask(0, Encoding::JudgeChanges{{again.Store().changes.back()}});
    Assert::IsTrue(ResultOf<Encoding::ChangesJudged>(judged).verdicts == std::vector{ChangeVerdict::Admitted});
    Assert::IsFalse(again.machine.At(0).exitStatus.has_value(), L"it made a second key");
  }

  TEST_METHOD(ALiftThatAcceptsEverythingNeedsNoNewKey)
  {
    Household house;
    Life life(house);
    life.Start();
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    house.Show(suspension);
    life.Hear(suspension);
    const Bytes keys = life.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    life.Hear(house.RootEvent(
      Encoding::LiftSuspension{.device = house.devices[LAPTOP].name, .accepted = Encoding::AcceptEverything{}, .reaches = {}}));
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(life.Write(house).outcome));
    Assert::IsTrue(life.Store().brokerValues.at(Encoding::KEPT_DEVICE_KEYS) == keys);
    Assert::IsFalse(life.machine.At(0).exitStatus.has_value());
  }

  TEST_METHOD(TheSameEventsGiveTheSameDevicesInAnyOrder)
  {
    // The laptop is suspended, the suspension is lifted, and the laptop is removed. The node hears of it.
    Household house;
    const Hash256 laptop = house.devices[LAPTOP].name;
    const Encoding::SignedRecord suspension = house.Suspension(CENTER, LAPTOP, house.chains[LAPTOP].end);
    house.Show(suspension);
    const Encoding::SignedRecord lift =
      house.RootEvent(Encoding::LiftSuspension{.device = laptop, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    house.Show(lift);
    const Encoding::SignedRecord removal =
      house.RootEvent(Encoding::RemoveDevice{.device = laptop, .cut = house.chains[LAPTOP].end, .heir = {}, .keeps = {}});

    std::optional<Encoding::DevicesKnown> first;
    for (const std::vector<Encoding::SignedRecord>& order :
         {std::vector{suspension, lift, removal}, std::vector{removal, lift, suspension}, std::vector{lift, removal, suspension}})
    {
      Life life(house, EDGE);
      life.Start();
      life.HearAll(order);
      const Encoding::DevicesKnown devices = life.Devices();
      const auto known = std::ranges::find(devices.devices, laptop, &Encoding::KnownDevice::device);
      Assert::IsTrue(known != devices.devices.end() && known->isRemoved && known->decidesNothing);
      Assert::IsTrue(!first || *first == devices, L"another order, other devices");
      first = devices;
    }
  }
};

} // namespace Neuron::BrokerCoreTests
