// Tests/BrokerCoreTests/DeviceAddressTests.cpp
//
// Where a broker learns that its other devices are, whom it tells, and what a device that says something false can
// make it do (ADR-140).
#include "pch.h"
#include "CppUnitTest.h"

#include "BrokerCore/AddressBook.h"
#include "Encoding/DeviceAddresses.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <cstdint>
#include <format>
#include <optional>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;
using Microsoft::VisualStudio::CppUnitTestFramework::Logger;

namespace Neuron::BrokerCoreTests
{
namespace
{

constexpr std::uint64_t MINUTE = 60 * SECOND;

/// An address at which nobody is: a third machine's, which never asked for anything.
[[nodiscard]] Encoding::PeerAddress Victim()
{
  Encoding::PeerAddress address{.ipv6 = {}, .portNumber = 9000};
  address.ipv6[15] = 200;
  return address;
}

/// The center's broker, and the laptop played by the test. The edge is a device of yours that is away.
struct Scene
{
  Scene()
    : machine(house, {CENTER}, true)
  {
    machine.around.onSent = [this](const Encoding::PeerAddress& _address, std::size_t _count)
    {
      if (_address == Victim())
      {
        toVictimCount += _count;
      }
    };
  }

  [[nodiscard]] Encoding::DeviceAddresses Kept()
  {
    const auto kept = machine.At(0).store.brokerValues.find(Encoding::KEPT_DEVICE_ADDRESSES);
    if (kept == machine.At(0).store.brokerValues.end())
    {
      return {};
    }
    const auto addresses = Encoding::ReadDeviceAddresses(kept->second);
    Assert::IsTrue(addresses.has_value(), L"the broker kept addresses that do not read");
    return *addresses;
  }
  [[nodiscard]] const Encoding::AddressesOfDevice* KeptOf(const Encoding::DeviceAddresses& _kept, std::size_t _device) const
  {
    const auto found = std::ranges::find(_kept.devices, house.devices[_device].name, &Encoding::AddressesOfDevice::device);
    return found == _kept.devices.end() ? nullptr : &*found;
  }
  /// The laptop says where a device is.
  [[nodiscard]] Session::RequestEnded Tell(std::size_t _device, const Encoding::PeerAddress& _address)
  {
    return machine.AskAsStranger(
      0, *Encoding::WritePeerRequest(Encoding::PeerAddresses{.addresses = {{.device = house.devices[_device].name, .address = _address}}}));
  }

  Household house;
  Machine machine;
  std::uint64_t toVictimCount = 0;
};

} // namespace

TEST_CLASS(DeviceAddressTests)
{
public:
  TEST_METHOD(ADeviceIsKeptWhereItsSessionCameFromAndIsThereAfterAStart)
  {
    Scene scene;
    scene.machine.Start();
    Assert::IsTrue(scene.machine.ReachAsStranger(0));
    Assert::IsTrue(scene.machine.RunUntil(
                     [&scene]
                     {
                       const Encoding::DeviceAddresses kept = scene.Kept();
                       const auto* laptop = scene.KeptOf(kept, LAPTOP);
                       return laptop != nullptr && laptop->seen == std::vector{AddressAt(1)};
                     },
                     5 * MINUTE),
                   L"the broker did not keep where the laptop's session came from");
    Assert::IsTrue(scene.KeptOf(scene.Kept(), EDGE) == nullptr, L"it keeps an address of a device it never saw");
  }

  // Whoever holds a locked device may be a thief, and where a thief is is not where the device is to be looked for
  // (ADR-144).
  TEST_METHOD(ALockedDeviceIsNotKeptWhereItsSessionCameFrom)
  {
    Scene scene;
    Held(scene.machine.around.stranger).isLocked = true;
    scene.machine.Start();
    Assert::IsTrue(
      scene.machine.AskAsStranger(0, *Encoding::WritePeerRequest(Encoding::PeerSync{.timeLeftNanoseconds = 10 * SECOND, .message = {1}}))
          .outcome == Session::RequestOutcome::Answered,
      L"the locked laptop got no session");
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 5 * MINUTE));
    Assert::IsTrue(scene.KeptOf(scene.Kept(), LAPTOP) == nullptr, L"the broker kept where a locked device's session came from");
  }

  TEST_METHOD(WhatItSawOfOneDeviceIsPassedOnToAnotherThatIsThere)
  {
    Scene scene;
    Encoding::PeerAddress edgeWas = AddressAt(7);
    edgeWas.portNumber = 4777;
    scene.machine.At(0).store.brokerValues[Encoding::KEPT_DEVICE_ADDRESSES] =
      *Encoding::WriteDeviceAddresses({.devices = {{.device = scene.house.devices[EDGE].name, .seen = {edgeWas}, .heard = {}}}});
    Stranger& laptop = Held(scene.machine.around.stranger);
    laptop.answer = [](const Session::RequestArrived&)
    { return std::optional(*Encoding::WritePeerAnswer(Encoding::PeerAddressesTaken{})); };
    scene.machine.Start();
    Assert::IsTrue(scene.machine.ReachAsStranger(0));
    const auto told = [&laptop]() -> std::optional<Encoding::PeerAddresses>
    {
      for (const Session::RequestArrived& arrived : laptop.arrived)
      {
        const auto request = Encoding::ReadPeerRequest(arrived.request);
        if (const auto* addresses = request ? std::get_if<Encoding::PeerAddresses>(&*request) : nullptr)
        {
          return *addresses;
        }
      }
      return std::nullopt;
    };
    Assert::IsTrue(scene.machine.RunUntil([&told] { return told().has_value(); }, 5 * MINUTE),
                   L"the laptop was not told where the edge is");
    // Where the edge was seen, and not where the laptop is itself: that it knows.
    const Encoding::PeerAddresses addresses = told().value_or(Encoding::PeerAddresses{});
    Assert::AreEqual<std::size_t>(1, addresses.addresses.size());
    Assert::IsTrue(addresses.addresses.front().device == scene.house.devices[EDGE].name && addresses.addresses.front().address == edgeWas);
    // And once: nothing changed, so nothing is said again.
    const std::size_t toldCount = laptop.arrived.size();
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * MINUTE));
    Assert::AreEqual(toldCount, laptop.arrived.size(), L"the same was passed on again");
  }

  TEST_METHOD(WhatADeviceSaysOfAnotherIsKeptAsWhatItSaidAndNeverAsSeen)
  {
    Scene scene;
    scene.machine.Start();
    Assert::IsTrue(scene.Tell(EDGE, Victim()).outcome == Session::RequestOutcome::Answered);
    // Of itself it is heard as of any other: its word does not move where this device saw it.
    Assert::IsTrue(scene.Tell(LAPTOP, Victim()).outcome == Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.KeptOf(scene.Kept(), EDGE) != nullptr; }, 5 * MINUTE));
    const Encoding::DeviceAddresses kept = scene.Kept();
    const auto* edge = scene.KeptOf(kept, EDGE);
    Assert::IsTrue(edge->seen.empty(), L"what another device said counts as seen");
    Assert::AreEqual<std::size_t>(1, edge->heard.size());
    Assert::IsTrue(edge->heard.front().teller == scene.house.devices[LAPTOP].name && edge->heard.front().address == Victim());
    const auto* laptop = scene.KeptOf(kept, LAPTOP);
    Assert::IsTrue(laptop != nullptr && laptop->seen == std::vector{AddressAt(1)}, L"a device's word about itself moved where it was seen");
  }

  TEST_METHOD(AFalseAddressFromADeviceThatWasStolenCostsAFewDatagramsAMinute)
  {
    Scene scene;
    scene.machine.Start();
    // The laptop was stolen and is still accepted. It says the edge, which is away, is at a third machine's address,
    // and says so again every minute. The store asks for the edge every ten seconds, which is far oftener than it
    // does for a device that is away.
    const Hash256 edge = scene.house.devices[EDGE].name;
    const auto countFor = [&](std::uint64_t _nanoseconds)
    {
      const std::uint64_t before = scene.toVictimCount;
      const std::uint64_t end = scene.machine.Simulation().NowNanoseconds() + _nanoseconds;
      std::uint64_t nextTell = 0;
      while (scene.machine.Simulation().NowNanoseconds() < end)
      {
        if (scene.machine.Simulation().NowNanoseconds() >= nextTell)
        {
          nextTell = scene.machine.Simulation().NowNanoseconds() + MINUTE;
          Assert::IsTrue(scene.Tell(EDGE, Victim()).outcome == Session::RequestOutcome::Answered);
        }
        const auto carried = scene.machine.AskAsStore(0, Encoding::CarrySync{edge, {}, {5, 6}});
        Assert::IsTrue(carried.outcome != PCode::Outcome::Done, L"somebody answered for a device that is away");
        static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * SECOND));
      }
      return scene.toVictimCount - before;
    };
    // First while the pause still doubles, then when it is as long as it gets.
    const std::uint64_t early = countFor(4 * MINUTE);
    const std::uint64_t late = countFor(8 * MINUTE);
    Logger::WriteMessage(std::format("datagrams to the third machine: {} in the first 4 minutes, {} in the next 8", early, late).c_str());
    Assert::IsTrue(early > 0, L"the address was never tried, so the test shows nothing");
    // One try every two minutes, and a try is a few hellos.
    const std::uint64_t tryCount = 8 * MINUTE / BrokerCore::DIAL_PAUSE_LAST_NANOSECONDS + 1;
    Assert::IsTrue(late <= tryCount * DATAGRAMS_PER_TRY_MAX, L"more datagrams than the pause allows");
    Assert::IsTrue(early <= 8 * DATAGRAMS_PER_TRY_MAX, L"more datagrams than the first tries allow");
  }

  TEST_METHOD(AStolenDeviceThatAnswersOnceDoesNotMakeTheBrokerForgetWhereAnotherIs)
  {
    // The edge was seen at 1, and nothing else is known of it. The stolen laptop stands there for a moment and answers.
    Scene scene;
    scene.machine.At(0).store.brokerValues[Encoding::KEPT_DEVICE_ADDRESSES] =
      *Encoding::WriteDeviceAddresses({.devices = {{.device = scene.house.devices[EDGE].name, .seen = {AddressAt(1)}, .heard = {}}}});
    scene.machine.Start();
    static_cast<void>(scene.machine.AskAsStore(0, Encoding::CarrySync{scene.house.devices[EDGE].name, {}, {5, 6}}));
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 5 * MINUTE));
    const Encoding::DeviceAddresses kept = scene.Kept();
    Assert::IsTrue(scene.KeptOf(kept, LAPTOP) != nullptr, L"the laptop did not answer, so the test shows nothing");
    Assert::IsTrue(scene.KeptOf(kept, EDGE) != nullptr, L"the only address of the edge is gone, in the store too");
  }

  // Whoever has a copy of the edge's standing key stands where the edge was seen last. The edge itself has moved, and
  // another device said where to. The broker has to look there too, or a copy keeps the two apart (ADR-144).
  static void RequireOtherAddressTried(bool _isSessionMade)
  {
    Scene scene;
    const Hash256 edge = scene.house.devices[EDGE].name;
    scene.machine.At(0).store.brokerValues[Encoding::KEPT_DEVICE_ADDRESSES] = *Encoding::WriteDeviceAddresses(
      {.devices = {
         {.device = edge, .seen = {AddressAt(1)}, .heard = {{.teller = scene.house.devices[LAPTOP].name, .address = Victim()}}}}});
    Stranger& copy = Held(scene.machine.around.stranger);
    copy.device = EDGE;
    copy.isLocked = true;
    copy.answer = [](const Session::RequestArrived&)
    {
      return std::optional(
        *Encoding::WritePeerAnswer(Encoding::PeerSyncAnswer{.outcome = PCode::Outcome::Done, .detail = 0, .message = {1}}));
    };
    scene.machine.Start();
    for (int round = 0; round != 60; ++round)
    {
      if (_isSessionMade)
      {
        static_cast<void>(scene.machine.AskAsStranger(
          0, *Encoding::WritePeerRequest(Encoding::PeerSync{.timeLeftNanoseconds = 10 * SECOND, .message = {1}})));
      }
      static_cast<void>(scene.machine.AskAsStore(0, Encoding::CarrySync{edge, {}, {5, 6}}));
      static_cast<void>(scene.machine.RunUntil([] { return false; }, 20 * SECOND));
    }
    Assert::IsTrue(scene.toVictimCount > 0, L"the edge was never looked for at the other address that is known of it");
  }

  TEST_METHOD(ReviewALockedAnswerAtOneAddressDoesNotKeepTheDeviceFromBeingLookedForAtAnother)
  {
    RequireOtherAddressTried(false);
  }

  TEST_METHOD(ReviewALockedSessionDoesNotKeepTheDeviceFromBeingLookedFor)
  {
    RequireOtherAddressTried(true);
  }

  TEST_METHOD(ADeviceThatLostWhatItWasToldIsToldAgain)
  {
    Scene scene;
    Encoding::PeerAddress edgeWas = AddressAt(7);
    scene.machine.At(0).store.brokerValues[Encoding::KEPT_DEVICE_ADDRESSES] =
      *Encoding::WriteDeviceAddresses({.devices = {{.device = scene.house.devices[EDGE].name, .seen = {edgeWas}, .heard = {}}}});
    Stranger& laptop = Held(scene.machine.around.stranger);
    laptop.answer = [](const Session::RequestArrived&)
    { return std::optional(*Encoding::WritePeerAnswer(Encoding::PeerAddressesTaken{})); };
    scene.machine.Start();
    const auto toldCount = [&laptop]
    {
      return std::ranges::count_if(laptop.arrived,
                                   [](const Session::RequestArrived& _arrived)
                                   {
                                     const auto request = Encoding::ReadPeerRequest(_arrived.request);
                                     return request && std::holds_alternative<Encoding::PeerAddresses>(*request);
                                   });
    };
    Assert::IsTrue(scene.machine.ReachAsStranger(0));
    Assert::IsTrue(scene.machine.RunUntil([&] { return toldCount() == 1; }, 5 * MINUTE));
    // It ends before its store was given what it heard, and starts again with nothing.
    laptop.isAnotherMachine = true;
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 5 * SECOND));
    Assert::IsTrue(scene.machine.ReachAsStranger(0));
    Assert::IsTrue(scene.machine.RunUntil([&] { return toldCount() == 2; }, 30 * MINUTE), L"it is never told again");
  }

private:
  /// What one try that nobody answers sends: the session's hellos until it gives the try up.
  static constexpr std::uint64_t DATAGRAMS_PER_TRY_MAX = 16;
};

} // namespace Neuron::BrokerCoreTests
