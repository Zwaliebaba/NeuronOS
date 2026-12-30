// Tests/BrokerCoreTests/JoinTests.cpp
//
// A machine that is no device of anyone's becomes one by a code (ADR-076, "Pairing by code"; ADR-125), between whole
// brokers: the device that approves, the machine that joins, and whoever else is on the network.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/Pairing.h"
#include "BrokerCore/TakenMessages.h"
#include "CppUnitTest.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/LockDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/UnderLock.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using Encoding::OwnerAnswer;
using Encoding::ServiceDetail;
using PCode::Outcome;

constexpr std::string_view CODE_LINE = "Pairing code: ";

/// A device of the household that opens pairings, a machine with keys and an empty store, and what else the test asks for.
struct Scene
{
  /// The household's device at each place but the joining machine's, whose store is emptied.
  Scene(std::initializer_list<std::size_t> _devices, std::size_t _approver, std::size_t _joiner, bool _hasStranger = false)
    : machine(house, _devices, _hasStranger),
      approver(_approver),
      joiner(_joiner),
      brokerCount(_devices.size())
  {
    StoreStandIn& store = machine.At(joiner).store;
    store.events.clear();
    store.credentials.clear();
    store.creations.clear();
    for (auto& [device, chain] : store.chains)
    {
      chain = {};
    }
    store.brokerValues.clear();
    const std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> seed{9};
    store.brokerValues[Encoding::KEPT_MACHINE_KEYS] =
      *Encoding::WriteMachineKeys({.sealing = Encoding::KeySealing::Open,
                                   .signingKeys = {own.Secret()},
                                   .unwrappingKeys = {Encoding::SigningSecret(Crypto::WRAP_ALGORITHM_XWING, seed)}});
    if (_hasStranger)
    {
      Held(machine.around.stranger).machineKey = attacker;
      Held(machine.around.stranger).alsoPeers = {{.kind = Session::PeerKind::Machine, .name = own.Name()}};
    }
  }
  Scene()
    : Scene({CENTER, LAPTOP}, 0, 1)
  {
  }

  [[nodiscard]] std::size_t SaidCount(std::string_view _words)
  {
    return static_cast<std::size_t>(std::ranges::count_if(
      machine.Simulation().ConsoleLines(), [_words](const SimulatedPlatform::ConsoleLine& _line) { return _line.text.contains(_words); }));
  }
  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return SaidCount("is ready") == brokerCount; }), L"the brokers did not start");
    Assert::IsTrue(machine.HasSaid("no device of anyone's yet"));
  }

  [[nodiscard]] OwnerAnswer Ask(std::size_t _place, Encoding::OwnerDesk _desk, Bytes _body)
  {
    const auto answer = machine.Ask(_place, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = _desk, .body = std::move(_body)})});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return *Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(answer).answer);
  }
  [[nodiscard]] OwnerAnswer Ask(std::size_t _place, const Encoding::PairingRequest& _request)
  {
    return Ask(_place, Encoding::OwnerDesk::Pairing, *Encoding::WritePairingRequest(_request));
  }
  template <class Result> [[nodiscard]] Result Done(std::size_t _place, const Encoding::PairingRequest& _request)
  {
    const OwnerAnswer answer = Ask(_place, _request);
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return std::get<Result>(*Encoding::ReadPairingResult(answer.body));
  }

  // ── What the person does ──

  /// At the approving device. The number it shows.
  [[nodiscard]] std::uint32_t Open()
  {
    return Done<Encoding::PairingIsOpen>(approver, Encoding::AskOpenPairing{}).number;
  }
  /// At the joining machine.
  void Join(std::size_t _at, std::uint32_t _number)
  {
    // A machine is busy until it has read whom it serves, and joins only then.
    const Encoding::AskJoin join{.address = AddressAt(_at), .number = _number};
    static_cast<void>(machine.RunUntil([this, &join] { return Ask(joiner, join).outcome != Outcome::Busy; }));
  }
  /// At the joining machine, with the number alone: the device is on its local network.
  void JoinNearby(std::uint32_t _number)
  {
    const Encoding::AskJoinNear join{.number = _number};
    static_cast<void>(machine.RunUntil([this, &join] { return Ask(joiner, join).outcome != Outcome::Busy; }));
  }
  [[nodiscard]] Encoding::JoinState JoinState()
  {
    return Done<Encoding::JoinState>(joiner, Encoding::AskJoinState{});
  }
  /// Reads the code off the joining machine's console.
  [[nodiscard]] std::uint32_t Code()
  {
    Assert::IsTrue(machine.RunUntil([this] { return SaidCount(CODE_LINE) > codesRead; }), L"the joining machine showed no code");
    codesRead = SaidCount(CODE_LINE);
    std::uint32_t code = 0;
    for (const SimulatedPlatform::ConsoleLine& line : machine.Simulation().ConsoleLines())
    {
      if (const std::size_t at = line.text.find(CODE_LINE); at != std::string::npos)
      {
        const std::string_view digits = std::string_view(line.text).substr(at + CODE_LINE.size(), 6);
        std::from_chars(digits.data(), digits.data() + digits.size(), code);
      }
    }
    return code;
  }
  [[nodiscard]] Encoding::CodeTyped TypeOnce(std::uint32_t _code)
  {
    return Done<Encoding::CodeTyped>(approver, Encoding::AskTypeCode{_code});
  }
  /// The machine shows its code before what it opened has arrived at the device, so a code typed at once may have to wait.
  [[nodiscard]] Encoding::CodeTyped Type(std::uint32_t _code)
  {
    Encoding::CodeTyped typed = TypeOnce(_code);
    for (int attempt = 0; attempt < 10 && typed.verdict == Encoding::CodeVerdict::Waiting; ++attempt)
    {
      static_cast<void>(machine.RunUntil([] { return false; }, SECOND));
      typed = TypeOnce(_code);
    }
    return typed;
  }
  /// A root key signs the event that adds the keys, at the approving device. The new device's name.
  Hash256 Add(const Encoding::AdmittedKeys& _keys)
  {
    const auto identity = [this](const Encoding::IdentityRequest& _request)
    {
      const OwnerAnswer answer = Ask(approver, Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(_request));
      Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
      return *Encoding::ReadIdentityResult(answer.body);
    };
    const auto prepared = std::get<Encoding::EventPrepared>(
      identity(Encoding::AskPrepare{.rootKey = house.rootKeys[0].Name(),
                                    .wish = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                .nodePlace = {},
                                                                .isInteractive = false,
                                                                .signingKeys = _keys.signingKeys,
                                                                .unwrappingKeys = _keys.unwrappingKeys}}));
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, prepared.event);
    const auto submitted = std::get<Encoding::EventSubmitted>(
      identity(Encoding::AskSubmit{{.record = prepared.event, .signatures = house.rootKeys[0].Sign(name)}}));
    Assert::IsTrue(submitted.verdict == Encoding::RecordVerdict::Taken && submitted.counts,
                   L"the event that adds the machine does not count");
    return name;
  }
  [[nodiscard]] OwnerAnswer AskIdentity(const Encoding::IdentityRequest& _request)
  {
    return Ask(approver, Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(_request));
  }
  /// A root key signed for the joining machine's keys, and the pairing ended before the machine took the log.
  [[nodiscard]] Hash256 AddAndLetThePairingEnd()
  {
    Join(approver, Open());
    const Encoding::CodeTyped first = Type(Code());
    Assert::IsTrue(first.verdict == Encoding::CodeVerdict::Matches && Held(first.admitted).standing == Encoding::KeysStanding::New);
    const Hash256 device = Add(Held(first.admitted));
    static_cast<void>(machine.RunUntil([] { return false; }, BrokerCore::PAIRING_NANOSECONDS + SECOND));
    return device;
  }
  /// The same machine asks again, with the keys it has. What the device says of them, and that nothing adds them again.
  void RequireNoSecondAdding(const Hash256& _device, Encoding::KeysStanding _standing, Encoding::ServiceDetail _detail)
  {
    Join(approver, Open());
    const Encoding::CodeTyped again = Type(Code());
    Assert::IsTrue(again.verdict == Encoding::CodeVerdict::Matches);
    const Encoding::AdmittedKeys& keys = Held(again.admitted);
    Assert::IsTrue(keys.device == _device, L"the device does not say which device these keys are");
    Assert::IsTrue(keys.standing == _standing, L"the device does not say how the device with these keys stands");
    const OwnerAnswer prepared = AskIdentity(Encoding::AskPrepare{.rootKey = house.rootKeys[0].Name(),
                                                                  .wish = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                              .nodePlace = {},
                                                                                              .isInteractive = false,
                                                                                              .signingKeys = keys.signingKeys,
                                                                                              .unwrappingKeys = keys.unwrappingKeys}});
    Assert::IsTrue(prepared.outcome == Outcome::Rejected && prepared.detail == static_cast<std::uint32_t>(_detail),
                   L"an event that adds these keys a second time was prepared");
    // The right second number brings the machine nothing either: the log goes only to an accepted device's keys.
    Assert::IsTrue(Confirm(keys.confirmation));
    static_cast<void>(machine.RunUntil([] { return false; }, 30 * SECOND));
    RequireStillNoDevice();
  }
  /// The approving device's store hands an event over and then holds it, as it does with what sync brought.
  void Hear(const Encoding::SignedRecord& _event)
  {
    const auto answer = machine.AskAsStore(approver, Encoding::TakeKeyEvents{{_event}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(answer).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    machine.At(approver).store.events.push_back(_event);
  }
  /// At the joining machine, which takes the number once the other device has taken what it opened.
  [[nodiscard]] bool Confirm(std::uint32_t _confirmation)
  {
    OwnerAnswer answer = Ask(joiner, Encoding::AskConfirmJoin{_confirmation});
    for (int attempt = 0; attempt < 10 && answer.outcome == Outcome::Rejected; ++attempt)
    {
      static_cast<void>(machine.RunUntil([] { return false; }, SECOND));
      answer = Ask(joiner, Encoding::AskConfirmJoin{_confirmation});
    }
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Done), static_cast<std::uint32_t>(answer.outcome));
    return std::get<Encoding::JoinConfirmed>(*Encoding::ReadPairingResult(answer.body)).isRight;
  }

  [[nodiscard]] StoreStandIn& JoinerStore() const
  {
    return machine.At(joiner).store;
  }
  /// Nothing of an identity is in the joining machine's store, and it is still the machine it was.
  void RequireStillNoDevice() const
  {
    Assert::IsTrue(JoinerStore().events.empty() && JoinerStore().credentials.empty());
    Assert::IsFalse(JoinerStore().brokerValues.contains(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsTrue(JoinerStore().brokerValues.contains(Encoding::KEPT_MACHINE_KEYS));
    Assert::IsFalse(machine.At(joiner).exitStatus.has_value());
  }

  Household house;
  TestKey own{50};
  TestKey attacker{91};
  Machine machine;
  std::size_t approver;
  std::size_t joiner;
  std::size_t brokerCount;
  std::size_t codesRead = 0;
};

[[nodiscard]] Session::RequestEnded AskAsAttacker(Scene& _scene, const Encoding::PeerRequest& _request)
{
  return _scene.machine.AskAsStranger(_scene.approver, *Encoding::WritePeerRequest(_request));
}

[[nodiscard]] BrokerCore::PairingNonce Nonce(std::uint8_t _fill)
{
  BrokerCore::PairingNonce nonce{};
  nonce.fill(_fill);
  return nonce;
}

} // namespace

TEST_CLASS(JoinTests)
{
public:
  TEST_METHOD(AMachineWhoseKeysAreUnderALockBecomesADeviceUnderTheSameLock)
  {
    // The keys the machine was added with were never in its store in the clear, and they are not after it has become a
    // device either: the device's record is under the lock the machine's was under (ADR-144).
    Scene scene;
    StoreStandIn& store = scene.JoinerStore();
    PutUnderLock(store);
    const auto asMachine = Encoding::ReadDeviceLockRecord(store.brokerValues.at(Encoding::KEPT_MACHINE_KEYS));
    Assert::IsTrue(asMachine.has_value());
    scene.Start();
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    const Hash256 device = scene.Add(Held(typed.admitted));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(scene.joiner).exitStatus));
    Assert::IsFalse(store.brokerValues.contains(Encoding::KEPT_MACHINE_KEYS));

    const Bytes kept = store.brokerValues.at(Encoding::KEPT_DEVICE_KEYS);
    const auto asDevice = Encoding::ReadDeviceLockRecord(kept);
    Assert::IsTrue(asDevice.has_value(), L"the device's keys lie open in the store");
    Assert::IsTrue(asDevice->locks == asMachine->locks && asDevice->machine == asMachine->machine && asDevice->machine == scene.own.Name());
    Assert::IsTrue(asDevice->identity == scene.house.identity && asDevice->device == device);
    const auto keys = Encoding::ReadKeptDeviceKeys(kept);
    Assert::IsTrue(keys.has_value() && keys->device == device && keys->deviceKeys == std::vector{scene.own.Secret()});
    for (const auto* secrets : {&Held(keys).deviceKeys, &Held(keys).workingKeys, &Held(keys).unwrappingKeys})
    {
      Assert::IsTrue(std::ranges::search(kept, secrets->front().Bytes().first(16)).empty(), L"a secret stands in the store in the clear");
    }
  }

  TEST_METHOD(AMachineWithAnEmptyStoreJoinsByACodeAndSyncs)
  {
    Scene scene;
    scene.Start();
    const std::uint32_t number = scene.Open();
    scene.Join(scene.approver, number);
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    Assert::IsTrue(typed.verdict == Encoding::CodeVerdict::Matches);
    Assert::IsTrue(Held(typed.admitted).signingKeys == scene.own.Group());

    // The code matched, and that adds nothing: the machine is handed no event before a root key has signed for its keys.
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * SECOND));
    scene.RequireStillNoDevice();

    const Hash256 device = scene.Add(Held(typed.admitted));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(scene.joiner).exitStatus));
    StoreStandIn& store = scene.JoinerStore();
    Assert::IsFalse(store.isBroken);
    Assert::IsFalse(store.brokerValues.contains(Encoding::KEPT_MACHINE_KEYS));
    const auto keys = Encoding::ReadDeviceKeys(store.brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsTrue(keys && keys->identity == scene.house.identity && keys->device == device);
    Assert::IsTrue(keys->deviceKeys == std::vector{scene.own.Secret()});
    Assert::IsTrue(std::ranges::any_of(store.events, [&device](const Encoding::SignedRecord& _event)
                                       { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record) == device; }));
    Assert::AreEqual(std::size_t{1}, store.credentials.size());
    Assert::IsTrue(Encoding::NameOf(store.credentials.front()) == keys->certificate);

    // It starts again as a device, and the two make a session as any two devices do.
    scene.machine.At(scene.joiner).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.SaidCount("is ready") == scene.brokerCount + 1; }),
                   L"the new device did not start");
    const auto carried = scene.machine.AskAsStore(scene.joiner, Encoding::CarrySync{scene.house.devices[CENTER].name, {}, {5, 6}});
    Assert::IsTrue(carried.outcome == Outcome::Done, L"the new device's store reached nobody");
    const std::vector<Encoding::ServeSync>& served = scene.machine.At(scene.approver).store.syncsServed;
    Assert::IsTrue(!served.empty() && served.back().device == device && served.back().message == Bytes{5, 6});
  }

  TEST_METHOD(AMachineOnTheSameNetworkJoinsWithTheNumberAlone)
  {
    Scene scene;
    scene.Start();
    const Installation& device = scene.machine.At(scene.approver);
    const Installation& joining = scene.machine.At(scene.joiner);
    Assert::IsFalse(device.waitsAt.has_value(), L"a device waits at a place while it shows no number");
    const std::uint32_t number = scene.Open();
    // The number names the place, and nothing else about the device does.
    Assert::IsTrue(scene.machine.RunUntil([&device] { return device.waitsAt.has_value(); }), L"the device waits nowhere");
    Assert::IsTrue(device.waitsAt == BrokerCore::PairingPlaceOf(number) && !device.asksFor);
    Assert::IsTrue(BrokerCore::PairingPlaceOf(number) != BrokerCore::PairingPlaceOf((number + 1) % Encoding::PAIRING_NUMBER_END));

    scene.JoinNearby(number);
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    Assert::IsTrue(typed.verdict == Encoding::CodeVerdict::Matches);
    Assert::IsTrue(Held(typed.admitted).signingKeys == scene.own.Group());
    Assert::IsTrue(joining.placeAnswers == std::vector<Encoding::PeerAddress>{AddressAt(scene.approver)});
    Assert::IsFalse(joining.asksFor.has_value(), L"the machine asks on after it found its device");

    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    const Hash256 added = scene.Add(Held(typed.admitted));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(joining.exitStatus));
    const auto keys = Encoding::ReadDeviceKeys(scene.JoinerStore().brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsTrue(keys && keys->identity == scene.house.identity && keys->device == added);

    // The pairing is over at the device, and it waits nowhere any more.
    static_cast<void>(scene.machine.RunUntil([] { return false; }, BrokerCore::PAIRING_NANOSECONDS + SECOND));
    Assert::IsFalse(device.waitsAt.has_value(), L"the device waits on at the place after its pairing is over");
  }

  TEST_METHOD(WhenTwoMachinesAnswerForTheNumberTheJoiningMachineAsksNeither)
  {
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    scene.Start();
    const Stranger& stranger = Held(scene.machine.around.stranger);
    // The machine that the test plays says it showed the number too.
    scene.machine.around.alsoAtEveryPlace = {AddressAt(2)};
    const std::uint32_t number = scene.Open();
    scene.JoinNearby(number);
    Assert::IsTrue(
      scene.machine.RunUntil([&scene] { return scene.JoinState().stage == Encoding::JoinStage::EndedTwoAnswered; }, 20 * SECOND),
      L"the machine did not stop when two answered");
    Assert::IsTrue(scene.machine.HasSaid("two machines on this network"));
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 20 * SECOND));
    Assert::IsTrue(stranger.arrived.empty(), L"the machine that the test plays was asked");
    Assert::AreEqual(std::size_t{0}, scene.SaidCount(CODE_LINE));
    Assert::IsFalse(scene.machine.At(scene.joiner).asksFor.has_value(), L"the machine asks on after it stopped");
    // The device heard nothing of it and still waits, and no attempt was used.
    Assert::IsTrue(scene.TypeOnce(0).verdict == Encoding::CodeVerdict::Waiting);
    Assert::IsTrue(scene.JoinState().stage == Encoding::JoinStage::EndedTwoAnswered, L"it says so until it is asked again");

    // With the address typed, nobody else is asked for it, and the machine joins.
    scene.Join(scene.approver, number);
    Assert::IsTrue(scene.JoinState().stage != Encoding::JoinStage::EndedTwoAnswered);
    Assert::IsTrue(scene.Type(scene.Code()).verdict == Encoding::CodeVerdict::Matches);
    scene.RequireStillNoDevice();
  }

  TEST_METHOD(OnAnotherNetworkNobodyAnswersAndTheAskingEndsAfterFiveMinutes)
  {
    Scene scene;
    scene.Start();
    scene.machine.At(scene.joiner).localNetwork = 1;
    const std::uint32_t number = scene.Open();
    scene.JoinNearby(number);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 30 * SECOND));
    Assert::IsTrue(scene.JoinState() == Encoding::JoinState{.stage = Encoding::JoinStage::Asking, .code = 0});
    Assert::IsTrue(scene.machine.At(scene.joiner).asksFor == BrokerCore::PairingPlaceOf(number));
    // Nothing was committed to at the device, and no attempt was used.
    Assert::IsTrue(scene.TypeOnce(0).verdict == Encoding::CodeVerdict::Waiting);

    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("five minutes have passed"); }, 6 * Machine::MINUTE));
    Assert::IsTrue(scene.JoinState().stage == Encoding::JoinStage::Ended);
    Assert::IsFalse(scene.machine.At(scene.joiner).asksFor.has_value(), L"the machine asks on after its five minutes");
    scene.RequireStillNoDevice();
  }

  TEST_METHOD(AnAnswerForAPlaceThatIsNotAskedForDialsNobody)
  {
    // Whoever is on the network makes its gate say what it likes: an answer counts only for the asking under way.
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    scene.Start();
    const Stranger& stranger = Held(scene.machine.around.stranger);
    const std::uint32_t number = scene.Open();
    Installation& joining = scene.machine.At(scene.joiner);
    // The gate of a machine that asked nothing tells of a place, and so does the gate of a device.
    joining.asksFor = BrokerCore::PairingPlaceOf(number);
    scene.machine.At(scene.approver).asksFor = BrokerCore::PairingPlaceOf(number);
    scene.machine.around.alsoAtEveryPlace = {AddressAt(2)};
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::IsTrue(joining.placeAnswers.size() == 2 && stranger.arrived.empty());
    Assert::IsTrue(scene.JoinState().stage == Encoding::JoinStage::NotAsked);
    Assert::IsFalse(scene.machine.At(scene.approver).exitStatus.has_value() || joining.exitStatus.has_value());

    // And one for another number than the one that was typed is not the device.
    scene.machine.around.alsoAtEveryPlace.clear();
    joining.asksFor.reset();
    scene.JoinNearby((number + 1) % Encoding::PAIRING_NUMBER_END);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::IsTrue(joining.placeAnswers.empty());
    Assert::AreEqual(std::size_t{0}, scene.SaidCount(CODE_LINE));
    Assert::IsTrue(scene.TypeOnce(0).verdict == Encoding::CodeVerdict::Waiting);
  }

  TEST_METHOD(TheJoiningMachineSaysHowItsAskingStands)
  {
    // For a screen, which reads no console: the code, and where the asking is.
    Scene scene;
    scene.Start();
    const auto state = [&scene] { return scene.Done<Encoding::JoinState>(scene.joiner, Encoding::AskJoinState{}); };
    Assert::IsTrue(state() == Encoding::JoinState{.stage = Encoding::JoinStage::NotAsked, .code = 0});
    // A device has no such asking.
    Assert::IsTrue(scene.Ask(scene.approver, Encoding::AskJoinState{}).outcome == Outcome::Rejected);

    scene.Join(scene.approver, scene.Open());
    Assert::IsTrue(state().stage == Encoding::JoinStage::Asking || state().stage == Encoding::JoinStage::CodeShown);
    const std::uint32_t code = scene.Code();
    Assert::IsTrue(state() == Encoding::JoinState{.stage = Encoding::JoinStage::CodeShown, .code = code});
    const Encoding::CodeTyped typed = scene.Type(code);
    Assert::IsTrue(typed.verdict == Encoding::CodeVerdict::Matches);
    Assert::IsTrue(state().stage == Encoding::JoinStage::CodeShown);
    Assert::IsFalse(scene.Confirm((Held(typed.admitted).confirmation + 1) % BrokerCore::PAIRING_CODE_END));
    Assert::IsTrue(state() == Encoding::JoinState{.stage = Encoding::JoinStage::CodeShown, .code = code});
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    // The number was right. It shows no code any more, and waits for a root key to sign.
    Assert::IsTrue(state() == Encoding::JoinState{.stage = Encoding::JoinStage::Confirmed, .code = 0});

    // Five minutes without the root key end it, and it says so until it is asked to join again.
    static_cast<void>(scene.machine.RunUntil([] { return false; }, BrokerCore::PAIRING_NANOSECONDS + SECOND));
    Assert::IsTrue(state().stage == Encoding::JoinStage::Ended);
    Assert::IsTrue(state().stage == Encoding::JoinStage::Ended);
    scene.Join(scene.approver, scene.Open());
    Assert::IsTrue(state().stage != Encoding::JoinStage::Ended && state().stage != Encoding::JoinStage::NotAsked);
    scene.RequireStillNoDevice();
  }

  TEST_METHOD(KeysThatARootKeySignedForAlreadyAreSaidToBeADevice)
  {
    // A root key signed, and the five minutes ended before the machine took the log. The person begins again at both.
    // The code matches the same keys, and the device says that they are a device of yours already: nothing is signed
    // twice, and the second number is all the machine waits for.
    Scene scene;
    scene.Start();
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped first = scene.Type(scene.Code());
    Assert::IsTrue(first.verdict == Encoding::CodeVerdict::Matches && !Held(first.admitted).device);
    const Hash256 device = scene.Add(Held(first.admitted));
    static_cast<void>(scene.machine.RunUntil([] { return false; }, BrokerCore::PAIRING_NANOSECONDS + SECOND));
    scene.RequireStillNoDevice();

    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped again = scene.Type(scene.Code());
    Assert::IsTrue(again.verdict == Encoding::CodeVerdict::Matches);
    Assert::IsTrue(Held(again.admitted).signingKeys == Held(first.admitted).signingKeys);
    Assert::IsTrue(Held(again.admitted).device == device, L"the device does not say that these keys were added before");
    Assert::IsTrue(scene.Confirm(Held(again.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    const auto keys = Encoding::ReadDeviceKeys(scene.JoinerStore().brokerValues.at(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsTrue(keys && keys->device == device);
  }

  TEST_METHOD(TheKeysOfASuspendedDeviceAreNoNewMachines)
  {
    // The review's finding 20. A machine that was added and then suspended asks again with the keys it has. Signed for
    // as a new machine it would be a second device, and the suspension would end without the lift that says which of
    // its work counts.
    Scene scene;
    scene.Start();
    const Hash256 device = scene.AddAndLetThePairingEnd();
    Assert::IsTrue(scene.AskIdentity(Encoding::AskSuspend{device}).outcome == Outcome::Done);
    scene.RequireNoSecondAdding(device, Encoding::KeysStanding::Suspended, Encoding::ServiceDetail::DeviceIsSuspended);
  }

  TEST_METHOD(TheKeysOfARemovedDeviceAreNoNewMachines)
  {
    // A removal says that these keys are yours no longer, whoever holds a copy of them. The machine comes back with new
    // ones.
    Scene scene;
    scene.Start();
    const Hash256 device = scene.AddAndLetThePairingEnd();
    const OwnerAnswer prepared = scene.AskIdentity(Encoding::AskPrepare{
      .rootKey = scene.house.rootKeys[0].Name(), .wish = Encoding::RemoveWish{.device = device, .isInherited = false, .keeps = {}}});
    Assert::IsTrue(prepared.outcome == Outcome::Done);
    const auto removal = std::get<Encoding::EventPrepared>(*Encoding::ReadIdentityResult(prepared.body));
    const Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, removal.event);
    const OwnerAnswer submitted =
      scene.AskIdentity(Encoding::AskSubmit{{.record = removal.event, .signatures = scene.house.rootKeys[0].Sign(name)}});
    Assert::IsTrue(submitted.outcome == Outcome::Done);
    scene.RequireNoSecondAdding(device, Encoding::KeysStanding::Removed, Encoding::ServiceDetail::DeviceWasRemoved);
  }

  TEST_METHOD(AMachineThatIsNoDeviceStartsLockedToo)
  {
    // The keys a machine shows before it is anyone's device are under the lock as well. Locked, it shows none, takes
    // no session and can't be asked to join. Unlocked, it is the machine it was (ADR-144).
    Scene scene;
    PutUnderLock(scene.JoinerStore(), LockSecretOfTheTests());
    const Bytes kept = scene.JoinerStore().brokerValues.at(Encoding::KEPT_MACHINE_KEYS);
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("this machine is locked"); }),
                   L"it did not start locked");
    Assert::IsFalse(scene.machine.HasSaid("no device of anyone's yet"));

    const auto refused = scene.machine.Ask(
      scene.joiner, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest(
                      {.desk = Encoding::OwnerDesk::Pairing, .body = *Encoding::WritePairingRequest(Encoding::AskNewKeys{})})});
    Assert::IsTrue(refused.outcome == Outcome::Rejected &&
                   refused.detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::DeviceLocked));
    Assert::IsTrue(scene.JoinerStore().brokerValues.at(Encoding::KEPT_MACHINE_KEYS) == kept, L"a locked machine made new keys");

    const OwnerAnswer unlocked =
      scene.Ask(scene.joiner, Encoding::OwnerDesk::Lock,
                *Encoding::WriteLockRequest(Encoding::AskUnlock{.kind = Encoding::DeviceLockKind::StandIn, .typed = TypedOfTheTests()}));
    Assert::IsTrue(unlocked.outcome == Outcome::Done);
    Assert::IsTrue(std::holds_alternative<Encoding::DeviceUnlocked>(*Encoding::ReadLockResult(unlocked.body)));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("no device of anyone's yet"); }),
                   L"the unlocked machine did not go on");
    const OwnerAnswer state = scene.Ask(scene.joiner, Encoding::OwnerDesk::Lock, *Encoding::WriteLockRequest(Encoding::AskLockState{}));
    Assert::IsTrue(std::get<Encoding::LockStateShown>(*Encoding::ReadLockResult(state.body)).standing == Encoding::LockStanding::Unlocked);
    // And it joins as the machine whose keys were under the lock.
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    Assert::IsTrue(Held(typed.admitted).signingKeys == scene.own.Group(), L"it shows other keys than those under the lock");
  }

  TEST_METHOD(ReviewTheKeysOfAnAcceptedDeviceAreNotAddedTwice)
  {
    // Two devices with the same keys: whoever removes one of them leaves the machine in as the other.
    Scene scene;
    scene.Start();
    static_cast<void>(scene.AddAndLetThePairingEnd());
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped again = scene.Type(scene.Code());
    const Encoding::AdmittedKeys& keys = Held(again.admitted);
    Assert::IsTrue(keys.standing == Encoding::KeysStanding::Yours);
    const auto prepare = [&scene](const Encoding::KeyGroup& _signing, const Encoding::KeyGroup& _unwrapping)
    {
      return scene.AskIdentity(Encoding::AskPrepare{.rootKey = scene.house.rootKeys[0].Name(),
                                                    .wish = Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                                .nodePlace = {},
                                                                                .isInteractive = false,
                                                                                .signingKeys = _signing,
                                                                                .unwrappingKeys = _unwrapping}});
    };
    const Outcome same = prepare(keys.signingKeys, keys.unwrappingKeys).outcome;
    // The same machine with other unwrapping keys is that machine too.
    const Outcome half = prepare(keys.signingKeys, Household::Wrapping(62)).outcome;
    Assert::IsTrue(same == Outcome::Rejected, L"the keys of an accepted device were prepared again");
    Assert::IsTrue(half == Outcome::Rejected, L"its signing keys were prepared again with other unwrapping keys");
  }

  TEST_METHOD(AMachineThatIsNoDeviceMakesNewKeysWhenAsked)
  {
    // The way on for a machine whose keys no device adds again. The new keys are kept in place of the old ones, and the
    // broker ends to start again as the machine with those.
    Scene scene;
    scene.Start();
    // A device's keys are named by its log. It makes none here.
    Assert::IsTrue(scene.Ask(scene.approver, Encoding::AskNewKeys{}).outcome == Outcome::Rejected);
    // An asking whose second number was not brought yet ends with the wish: nobody waits out its five minutes.
    scene.Join(scene.approver, scene.Open());
    static_cast<void>(scene.Code());

    const Bytes before = scene.JoinerStore().brokerValues.at(Encoding::KEPT_MACHINE_KEYS);
    static_cast<void>(scene.Done<Encoding::NewKeysMade>(scene.joiner, Encoding::AskNewKeys{}));
    const Bytes after = scene.JoinerStore().brokerValues.at(Encoding::KEPT_MACHINE_KEYS);
    // New keys are new secrets: they are under a lock, though the old ones lay open (ADR-144).
    const auto keys = Encoding::ReadKeptMachineKeys(after);
    Assert::IsTrue(keys.has_value() && after != before, L"the store does not hold new keys for the machine");
    Assert::IsTrue(Encoding::IsDeviceLockRecord(after), L"the new keys lie open in the store");
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the broker goes on with the old keys");
    Assert::IsTrue(scene.machine.At(scene.joiner).exitStatus == BrokerCore::EXIT_RENEWED);
    Assert::IsFalse(scene.JoinerStore().brokerValues.contains(Encoding::KEPT_DEVICE_KEYS));
  }

  TEST_METHOD(NoNewKeysOnceTheSecondNumberWasRight)
  {
    // From then on a root key may be signing for the keys the machine has.
    Scene scene;
    scene.Start();
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.Ask(scene.joiner, Encoding::AskNewKeys{}).outcome == Outcome::Busy);
  }

  TEST_METHOD(SomebodyInTheMiddleFailsTo)
  {
    // The joining machine reaches the attacker where it meant to reach your device. The attacker has learnt the number
    // from it, and asks your device to add keys of its own.
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    scene.Start();
    const std::uint32_t number = scene.Open();
    const BrokerCore::PairingOpening forged{
      .signingKeys = scene.attacker.Group(), .unwrappingKeys = Household::Wrapping(77), .joinerNonce = Nonce(0x33)};
    const auto committed = AskAsAttacker(scene, Encoding::PairingCommit{number, Held(BrokerCore::PairingCommitmentOf(forged))});
    Assert::IsTrue(committed.outcome == Session::RequestOutcome::Answered);
    const auto challenge = std::get<Encoding::PairingChallenge>(*Encoding::ReadPeerAnswer(committed.answer));

    std::size_t fetchCount = 0;
    Held(scene.machine.around.stranger).answer = [&](const Session::RequestArrived& _arrived) -> std::optional<Bytes>
    {
      const auto request = Encoding::ReadPeerRequest(_arrived.request);
      if (request && std::holds_alternative<Encoding::PairingCommit>(*request))
      {
        return *Encoding::WritePeerAnswer(challenge); // your device's own answer, passed on
      }
      if (request && std::holds_alternative<Encoding::PairingOpen>(*request))
      {
        return *Encoding::WritePeerAnswer(Encoding::PairingOpened{});
      }
      ++fetchCount;
      return std::nullopt;
    };
    scene.Join(2, number);
    const std::uint32_t code = scene.Code();
    const auto opened = AskAsAttacker(scene, Encoding::PairingOpen{.signingKeys = forged.signingKeys,
                                                                   .unwrappingKeys = forged.unwrappingKeys,
                                                                   .joinerRandom = forged.joinerNonce});
    Assert::IsTrue(opened.outcome == Session::RequestOutcome::Answered);

    // The code you read off the machine is not the code of the keys your device was sent: nothing is admitted.
    const Encoding::CodeTyped typed = scene.Type(code);
    Assert::IsTrue(typed.verdict == Encoding::CodeVerdict::Mismatch && !typed.admitted);
    // And the machine takes nothing from whoever answered it: you have no number to bring it, and a guess is wrong.
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::AreEqual(std::size_t{0}, fetchCount);
    for (std::uint32_t guess = 0; guess < BrokerCore::PAIRING_ATTEMPTS_MAX; ++guess)
    {
      Assert::IsFalse(scene.Confirm(guess));
    }
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("wrong three times"); }, SECOND));
    Assert::IsTrue(scene.Ask(scene.joiner, Encoding::AskConfirmJoin{0}).outcome == Outcome::Rejected);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 10 * SECOND));
    Assert::AreEqual(std::size_t{0}, fetchCount);
    scene.RequireStillNoDevice();
  }

  TEST_METHOD(TheJoiningMachineTakesNoLogOfAnotherIdentity)
  {
    // Whoever answers the machine hands it a log that truly adds its keys. It is taken only if it is the log of the
    // identity that the code was of, and if whoever answered is a device of that log. `_named` is the identity the
    // answer names; the log is the household's.
    const auto joins = [](const Hash256& _named, bool _isAnswererOfTheLog)
    {
      Scene scene({CENTER, LAPTOP}, 0, 1, true);
      Household log = scene.house;
      if (_isAnswererOfTheLog)
      {
        static_cast<void>(log.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                               .nodePlace = {},
                                                               .isInteractive = true,
                                                               .signingKeys = scene.attacker.Group(),
                                                               .unwrappingKeys = Household::Wrapping(77)}));
      }
      std::optional<Encoding::PairingOpen> opening;
      Held(scene.machine.around.stranger).answer = [&](const Session::RequestArrived& _arrived) -> std::optional<Bytes>
      {
        const auto request = Encoding::ReadPeerRequest(_arrived.request);
        if (request && std::holds_alternative<Encoding::PairingCommit>(*request))
        {
          return *Encoding::WritePeerAnswer(Encoding::PairingChallenge{.identity = _named, .approverRandom = Nonce(0x44)});
        }
        if (const auto* open = request ? std::get_if<Encoding::PairingOpen>(&*request) : nullptr)
        {
          if (!opening)
          {
            opening = *open;
            static_cast<void>(log.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                   .nodePlace = {},
                                                                   .isInteractive = false,
                                                                   .signingKeys = open->signingKeys,
                                                                   .unwrappingKeys = open->unwrappingKeys}));
          }
          return *Encoding::WritePeerAnswer(Encoding::PairingOpened{});
        }
        return *Encoding::WritePeerAnswer(Encoding::PairingLog{.isAdded = true, .events = log.events, .isLast = true});
      };
      scene.Start();
      scene.Join(2, 12'345'678);
      const std::uint32_t code = scene.Code();
      Assert::IsTrue(scene.machine.RunUntil([&opening] { return opening.has_value(); }));
      const Hash256 commitment = *BrokerCore::PairingCommitmentOf(
        {.signingKeys = opening->signingKeys, .unwrappingKeys = opening->unwrappingKeys, .joinerNonce = opening->joinerRandom});
      Assert::AreEqual(BrokerCore::PairingCodeOf(commitment, _named, scene.attacker.Name(), Nonce(0x44), opening->joinerRandom), code);
      // As if the code had matched somewhere, and the person had brought the number.
      Assert::IsTrue(
        scene.Confirm(BrokerCore::PairingConfirmationOf(commitment, _named, scene.attacker.Name(), Nonce(0x44), opening->joinerRandom)));
      const bool hasEnded = scene.machine.RunUntil(
        [&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value() || scene.machine.HasSaid("was not added"); });
      Assert::IsTrue(hasEnded, L"the machine neither joined nor gave up");
      if (!scene.machine.At(scene.joiner).exitStatus)
      {
        scene.RequireStillNoDevice();
        return false;
      }
      return true;
    };
    Assert::IsTrue(joins(Household().identity, true), L"the log of the identity it was told is not taken");
    Assert::IsFalse(joins(Filled(0x77), true), L"the log of another identity is taken");
    Assert::IsFalse(joins(Household().identity, false), L"a log was taken from somebody who is no device of it");
  }

  TEST_METHOD(AFloodOfStrangersStopsNeitherThePairingNorYourDevices)
  {
    // The edge, the center that approves, the machine that joins, and a stranger that asks the center all the while.
    Scene scene({EDGE, CENTER, LAPTOP}, 1, 2, true);
    scene.Start();
    const std::uint32_t number = scene.Open();
    Stranger& stranger = Held(scene.machine.around.stranger);
    const auto flood = [&](std::uint32_t _count)
    {
      for (std::uint32_t index = 0; index < _count; ++index)
      {
        // A number that is not the pairing's, a message that a pairing does not take, and bytes that are no message.
        Encoding::PeerRequest request = Encoding::PairingCommit{(number + 1 + index) % Encoding::PAIRING_NUMBER_END, Filled(0x66)};
        if (index % 3 == 1)
        {
          request = Encoding::PeerSync{10 * SECOND, {5, 6}};
        }
        stranger.requests.push_back(
          {.to = scene.approver, .bytes = index % 3 == 2 ? Bytes{0xFF, 0x00, 0x01} : *Encoding::WritePeerRequest(request)});
      }
    };
    flood(12);
    scene.Join(scene.approver, number);
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    Assert::IsTrue(typed.verdict == Encoding::CodeVerdict::Matches);
    flood(12);
    // A device of yours is served as ever.
    const Hash256 center = scene.house.devices[CENTER].name;
    Assert::IsTrue(scene.machine.AskAsStore(0, Encoding::CarrySync{center, {}, {5, 6}}).outcome == Outcome::Done);
    static_cast<void>(scene.Add(Held(typed.admitted)));
    flood(12);
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    Assert::AreEqual(BrokerCore::EXIT_RENEWED, Held(scene.machine.At(scene.joiner).exitStatus));
    Assert::IsTrue(scene.machine.AskAsStore(0, Encoding::CarrySync{center, {}, {7}}).outcome == Outcome::Done);
    // And the stranger was told nothing.
    Assert::IsTrue(scene.machine.RunUntil(
      [&stranger]
      { return std::ranges::all_of(stranger.requests, [](const Stranger::Request& _request) { return _request.end.has_value(); }); },
      2 * Machine::MINUTE));
    Assert::IsTrue(std::ranges::none_of(stranger.requests, [](const Stranger::Request& _request)
                                        { return Held(_request.end).outcome == Session::RequestOutcome::Answered; }));
    Assert::IsFalse(scene.machine.At(scene.approver).exitStatus.has_value());
  }

  TEST_METHOD(WithoutTheNumberNoPairingBegins)
  {
    Scene scene;
    scene.Start();
    const std::uint32_t number = scene.Open();
    scene.Join(scene.approver, (number + 1) % Encoding::PAIRING_NUMBER_END);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 20 * SECOND));
    Assert::AreEqual(std::size_t{0}, scene.SaidCount(CODE_LINE));
    // Nothing was committed to, so there is no code to compare with, and no attempt was used.
    Assert::IsTrue(scene.TypeOnce(0).verdict == Encoding::CodeVerdict::Waiting);
    // Asked again with the number, the machine begins again.
    scene.Join(scene.approver, number);
    Assert::IsTrue(scene.Type(scene.Code()).verdict == Encoding::CodeVerdict::Matches);
  }

  TEST_METHOD(AMachineBeginsOnlyWhenAPersonAsksAndBothStopAfterFiveMinutes)
  {
    // The stranger is where the machine dials, and answers nothing.
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    scene.Start();
    const Stranger& stranger = Held(scene.machine.around.stranger);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, 20 * SECOND));
    Assert::IsTrue(stranger.arrived.empty(), L"it dialled without being asked");

    const std::uint32_t number = scene.Open();
    scene.Join(2, number);
    Assert::IsTrue(scene.machine.RunUntil([&stranger] { return !stranger.arrived.empty(); }));
    Assert::IsTrue(scene.TypeOnce(0).verdict == Encoding::CodeVerdict::Waiting);
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("five minutes have passed"); }, 6 * Machine::MINUTE));

    // The machine asks nobody any more, and at the device nobody is a peer of a pairing, with the number or without.
    const std::size_t asked = stranger.arrived.size();
    Assert::IsTrue(scene.TypeOnce(0).verdict == Encoding::CodeVerdict::Ended);
    const auto late = AskAsAttacker(scene, Encoding::PairingCommit{number, Filled(0x66)});
    Assert::IsFalse(late.outcome == Session::RequestOutcome::Answered);
    Assert::AreEqual(asked, stranger.arrived.size());
    scene.RequireStillNoDevice();
  }

  TEST_METHOD(NobodyOpensAPairingForKeysItDoesNotHold)
  {
    // The attacker passes on what the joining machine would send: that machine's keys, in a session of its own.
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    scene.Start();
    const std::uint32_t number = scene.Open();
    const BrokerCore::PairingOpening passedOn{
      .signingKeys = scene.own.Group(), .unwrappingKeys = Household::Wrapping(77), .joinerNonce = Nonce(0x33)};
    const auto committed = AskAsAttacker(scene, Encoding::PairingCommit{number, Held(BrokerCore::PairingCommitmentOf(passedOn))});
    Assert::IsTrue(committed.outcome == Session::RequestOutcome::Answered);
    const auto opened = AskAsAttacker(scene, Encoding::PairingOpen{.signingKeys = passedOn.signingKeys,
                                                                   .unwrappingKeys = passedOn.unwrappingKeys,
                                                                   .joinerRandom = passedOn.joinerNonce});
    Assert::IsFalse(opened.outcome == Session::RequestOutcome::Answered);
    // The pairing is over: there is no code that would admit those keys.
    Assert::IsTrue(scene.TypeOnce(0).verdict == Encoding::CodeVerdict::Ended);
  }

  TEST_METHOD(OnlyADeviceSomebodySitsAtOpensAPairing)
  {
    Scene scene({EDGE, LAPTOP}, 0, 1);
    scene.Start();
    const OwnerAnswer answer = scene.Ask(scene.approver, Encoding::AskOpenPairing{});
    Assert::IsTrue(answer.outcome == Outcome::Rejected);
    Assert::AreEqual(static_cast<std::uint32_t>(ServiceDetail::NobodySitsHere), answer.detail);
    // And a device is not asked to join, nor a machine to open a pairing or to do anything else.
    Assert::IsTrue(scene.Ask(scene.approver, Encoding::AskJoin{.address = AddressAt(1), .number = 1}).outcome == Outcome::Rejected);
    Assert::IsTrue(scene.Ask(scene.joiner, Encoding::AskOpenPairing{}).outcome == Outcome::Rejected);
    const OwnerAnswer other =
      scene.Ask(scene.joiner, Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(Encoding::AskDevices{}));
    Assert::IsTrue(other.outcome == Outcome::Rejected);
    Assert::AreEqual(static_cast<std::uint32_t>(ServiceDetail::NoIdentity), other.detail);
  }

  TEST_METHOD(OnlyAPairingsMessagesAreTakenInAPairing)
  {
    using BrokerCore::IsTaken;
    using BrokerCore::Standing;
    using Session::PeerKind;
    const std::vector<Encoding::PeerRequest> ofAPairing{Encoding::PairingCommit{}, Encoding::PairingOpen{}, Encoding::PairingFetch{}};
    const std::vector<Encoding::PeerRequest> ofDevices{Encoding::PeerCall{}, Encoding::PeerSync{}, Encoding::PeerKeyAsk{}};
    for (const Encoding::PeerRequest& request : ofAPairing)
    {
      Assert::IsTrue(IsTaken(Standing::Device, PeerKind::Pairing, request));
      Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Device, request));
      Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Machine, request));
      for (const PeerKind kind : {PeerKind::Device, PeerKind::Machine, PeerKind::Pairing})
      {
        Assert::IsFalse(IsTaken(Standing::Joining, kind, request));
      }
    }
    for (const Encoding::PeerRequest& request : ofDevices)
    {
      Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Pairing, request));
      Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Pairing, request));
    }
  }

  TEST_METHOD(ReviewWhoeverAnswersInsteadOfTheApproverHidesNoRemoval)
  {
    // The edge was removed before the machine was added. When both numbers were typed somebody else answers at the
    // approving device's address, with that device's own events but the removal.
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    scene.Start();
    const Hash256 edge = scene.house.devices[EDGE].name;
    const Encoding::SignedRecord removal =
      scene.house.RootEvent(Encoding::RemoveDevice{.device = edge, .cut = {}, .heir = {}, .keeps = {}});
    scene.house.Show(removal);
    scene.Hear(removal);
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));

    Stranger& stranger = Held(scene.machine.around.stranger);
    std::vector<Encoding::SignedRecord> shown;
    std::size_t fetchCount = 0;
    stranger.answer = [&](const Session::RequestArrived& _arrived) -> std::optional<Bytes>
    {
      const auto request = Encoding::ReadPeerRequest(_arrived.request);
      if (!request || !std::holds_alternative<Encoding::PairingFetch>(*request))
      {
        return std::nullopt;
      }
      ++fetchCount;
      return *Encoding::WritePeerAnswer(Encoding::PairingLog{.isAdded = true, .events = shown, .isLast = true});
    };
    stranger.standsAt = scene.approver;
    static_cast<void>(scene.Add(Held(typed.admitted)));
    shown = scene.machine.At(scene.approver).store.events;
    Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(shown, removal));
    std::erase(shown, removal);

    static_cast<void>(
      scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }, 6 * Machine::MINUTE));
    Assert::IsTrue(!scene.machine.At(scene.joiner).exitStatus || std::ranges::count(scene.JoinerStore().events, removal) == 1,
                   L"the machine became a device by the log of somebody else, and takes a removed device for one of yours");
    Assert::AreEqual(std::size_t{0}, fetchCount, L"the machine asked somebody else for the log");
  }

  TEST_METHOD(ReviewANewDeviceIsNoPeerOfASuspendedOne)
  {
    // The edge is with a thief, and suspended. The new device was handed that suspension with the log.
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    Stranger& thief = Held(scene.machine.around.stranger);
    thief.device = EDGE;
    thief.machineKey.reset();
    thief.alsoPeers.clear();
    scene.Start();
    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, EDGE, scene.house.chains[EDGE].end);
    scene.house.Show(suspension);
    scene.Hear(suspension);
    // It is no device to the center: it gets a session only to be told so (ADR-144), and a round of sync is not served.
    Assert::IsTrue(
      scene.machine.AskAsStranger(scene.approver, *Encoding::WritePeerRequest(Encoding::PeerSync{10 * SECOND, {5, 6}})).outcome !=
      Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.machine.At(scene.approver).store.syncsServed.empty());

    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    const Hash256 device = scene.Add(Held(typed.admitted));
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }));
    scene.machine.At(scene.joiner).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.SaidCount("is ready") == scene.brokerCount + 1; }));

    const Session::PeerName joined{.kind = Session::PeerKind::Device, .name = device};
    thief.alsoPeers = {joined};
    Assert::IsFalse(scene.machine.ReachAsStranger(scene.joiner, joined), L"the new device takes a suspended device for a peer");
  }

  TEST_METHOD(ReviewASyncWithADeviceThatIsBehindEndsNoSuspension)
  {
    // The edge is with a thief, and suspended. The new device was handed that suspension with the log.
    Scene scene({CENTER, LAPTOP}, 0, 1, true);
    Stranger& thief = Held(scene.machine.around.stranger);
    thief.device = EDGE;
    thief.machineKey.reset();
    thief.alsoPeers.clear();
    scene.Start();
    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, EDGE, scene.house.chains[EDGE].end);
    scene.house.Show(suspension);
    scene.Hear(suspension);
    // It is no device to the center: it gets a session only to be told so (ADR-144), and a round of sync is not served.
    Assert::IsTrue(
      scene.machine.AskAsStranger(scene.approver, *Encoding::WritePeerRequest(Encoding::PeerSync{10 * SECOND, {5, 6}})).outcome !=
      Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.machine.At(scene.approver).store.syncsServed.empty());

    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    const Hash256 device = scene.Add(Held(typed.admitted));
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }));
    scene.machine.At(scene.joiner).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.SaidCount("is ready") == scene.brokerCount + 1; }));

    const Session::PeerName joined{.kind = Session::PeerKind::Device, .name = device};
    thief.alsoPeers = {joined};
    // The laptop is yours, was off for a week and has not heard of the suspension. The new device reads its log first.
    Assert::AreEqual(std::ptrdiff_t{0}, std::ranges::count(scene.JoinerStore().events, suspension));
    scene.machine.ReadLogOf(scene.joiner, scene.house.devices[LAPTOP].name);
    Assert::IsFalse(scene.machine.ReachAsStranger(scene.joiner, joined), L"the new device has forgotten who is suspended");
  }

  TEST_METHOD(ReviewAMachineJoinsAnIdentityWithMoreEventsThanOneCommitHolds)
  {
    // Thirty devices came and went over the years: no large log, and far below what both ends of a pairing take.
    Scene scene;
    for (std::uint8_t index = 0; index < 30; ++index)
    {
      const std::uint8_t key = static_cast<std::uint8_t>(100 + index);
      static_cast<void>(scene.house.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                     .nodePlace = {},
                                                                     .isInteractive = true,
                                                                     .signingKeys = TestKey(key).Group(),
                                                                     .unwrappingKeys = Household::Wrapping(key)}));
      scene.machine.At(scene.approver).store.events.push_back(scene.house.events.back());
    }
    scene.Start();
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    static_cast<void>(scene.Add(Held(typed.admitted)));
    static_cast<void>(scene.Confirm(Held(typed.admitted).confirmation));
    static_cast<void>(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }));
    Assert::IsFalse(scene.machine.HasSaid("more than one commit holds"), L"an identity with 30 more key events can't be joined");
    Assert::IsTrue(scene.JoinerStore().brokerValues.contains(Encoding::KEPT_DEVICE_KEYS), L"the machine is no device");
  }

  TEST_METHOD(ADeviceThatWasToldWhoIsSuspendedGoesByItsOwnLogAfterItsFirstSync)
  {
    Scene scene({CENTER, LAPTOP}, 0, 1);
    scene.Start();
    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, EDGE, scene.house.chains[EDGE].end);
    scene.house.Show(suspension);
    scene.Hear(suspension);
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    static_cast<void>(scene.Add(Held(typed.admitted)));
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }));

    // The names are kept by the commit that made it a device, and the suspension itself is not: the store has no place
    // for it without its signer's chain.
    StoreStandIn& store = scene.JoinerStore();
    const auto withheld = Encoding::ReadWithheldDevices(store.brokerValues.at(Encoding::KEPT_WITHHELD_DEVICES));
    Assert::IsTrue(withheld && withheld->devices == std::vector{scene.house.devices[EDGE].name});
    Assert::IsTrue(withheld->teller == scene.house.devices[CENTER].name);
    Assert::AreEqual(std::ptrdiff_t{0}, std::ranges::count(store.events, suspension));

    // After a round that read the approving device's log to its end it holds what that device holds, and forgets the list.
    scene.machine.At(scene.joiner).isRestartAsked = true;
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.SaidCount("is ready") == scene.brokerCount + 1; }));
    Assert::IsTrue(store.brokerValues.contains(Encoding::KEPT_WITHHELD_DEVICES));
    // Not after a round with another device, which may not have heard of the suspension.
    scene.machine.ReadLogOf(scene.joiner, scene.house.devices[LAPTOP].name);
    static_cast<void>(scene.machine.RunUntil([] { return false; }, SECOND));
    Assert::IsTrue(store.brokerValues.contains(Encoding::KEPT_WITHHELD_DEVICES));
    scene.machine.ReadLogOf(scene.joiner, scene.house.devices[CENTER].name);
    Assert::IsTrue(scene.machine.RunUntil([&store] { return !store.brokerValues.contains(Encoding::KEPT_WITHHELD_DEVICES); }),
                   L"the list outlived the first sync");
    Assert::IsFalse(store.isBroken);
    Assert::IsFalse(scene.machine.At(scene.joiner).exitStatus.has_value());
  }

  TEST_METHOD(ADeviceThatIsSuspendedMeanwhileApprovesNothingMore)
  {
    Scene scene;
    scene.Start();
    scene.Join(scene.approver, scene.Open());
    const std::uint32_t code = scene.Code();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.TypeOnce(0).verdict != Encoding::CodeVerdict::Waiting; }),
                   L"the opening never arrived");
    // Another device suspends the one that the person sits at. The right code now shows no second number.
    const auto heard = scene.machine.AskAsStore(scene.approver, Encoding::TakeKeyEvents{{scene.house.Suspension(LAPTOP, CENTER, {})}});
    Assert::IsTrue(ResultOf<Encoding::KeyEventsTaken>(heard).verdicts == std::vector{Encoding::RecordVerdict::Taken});
    const Encoding::CodeTyped typed = scene.TypeOnce(code);
    Assert::IsTrue(typed.verdict == Encoding::CodeVerdict::Ended && !typed.admitted, L"a suspended device approved a pairing");
  }

  TEST_METHOD(AnEventThatTheStoreDropsMeanwhileLeavesNoGapInWhatIsHandedOver)
  {
    // The store of the approving device holds a suspension early in its order, and drops it between two parts of the
    // reading. Asked on by a count alone, the next part would begin one event too far.
    Scene scene;
    scene.Start();
    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, EDGE, scene.house.chains[EDGE].end);
    scene.house.Show(suspension);
    scene.Hear(suspension);
    StoreStandIn& store = scene.machine.At(scene.approver).store;
    std::rotate(store.events.begin() + 1, store.events.end() - 1, store.events.end());
    Assert::IsTrue(store.events[1] == suspension);

    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    const Hash256 device = scene.Add(Held(typed.admitted));
    store.keyEventReadCount = 0;
    store.droppedAfterFirstRead = 1;
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    for (const Encoding::SignedRecord& event : store.events)
    {
      Assert::IsTrue(event == suspension || std::ranges::count(scene.JoinerStore().events, event) == 1,
                     L"an event of the log was not handed over");
    }
    Assert::IsTrue(std::ranges::any_of(scene.JoinerStore().events, [&device](const Encoding::SignedRecord& _event)
                                       { return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record) == device; }));
  }

  TEST_METHOD(ASecondTryGoesOnFromWhatAnEarlierOneLeftInTheStore)
  {
    // An earlier try kept the first part of the log and ended before the keys were kept. The machine is no device, and
    // joins again: what is there is not kept twice.
    Scene scene;
    for (std::uint8_t index = 0; index < 40; ++index)
    {
      const std::uint8_t key = static_cast<std::uint8_t>(100 + index);
      static_cast<void>(scene.house.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                                     .nodePlace = {},
                                                                     .isInteractive = true,
                                                                     .signingKeys = TestKey(key).Group(),
                                                                     .unwrappingKeys = Household::Wrapping(key)}));
      scene.machine.At(scene.approver).store.events.push_back(scene.house.events.back());
    }
    const std::vector<Encoding::SignedRecord>& whole = scene.machine.At(scene.approver).store.events;
    scene.JoinerStore().events.assign(whole.begin(), whole.begin() + 20);
    scene.Start();
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    static_cast<void>(scene.Add(Held(typed.admitted)));
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(scene.joiner).exitStatus.has_value(); }),
                   L"the machine did not become a device");
    Assert::IsTrue(scene.JoinerStore().brokerValues.contains(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsFalse(scene.JoinerStore().isBroken);
    for (const Encoding::SignedRecord& event : scene.machine.At(scene.approver).store.events)
    {
      Assert::AreEqual(std::ptrdiff_t{1}, std::ranges::count(scene.JoinerStore().events, event), L"an event is kept twice or not at all");
    }
  }

  TEST_METHOD(AMachineThatHoldsTheEventsOfAnotherIdentityDoesNotJoinOverThem)
  {
    Scene scene;
    Household other;
    static_cast<void>(other.AddRootEvent(Encoding::AddDevice{.role = Encoding::DeviceRole::Home,
                                                             .nodePlace = {},
                                                             .isInteractive = true,
                                                             .signingKeys = TestKey(120).Group(),
                                                             .unwrappingKeys = Household::Wrapping(120)}));
    scene.JoinerStore().events = {other.events.back()};
    scene.Start();
    scene.Join(scene.approver, scene.Open());
    const Encoding::CodeTyped typed = scene.Type(scene.Code());
    static_cast<void>(scene.Add(Held(typed.admitted)));
    Assert::IsTrue(scene.Confirm(Held(typed.admitted).confirmation));
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.HasSaid("key events of an earlier try"); }));
    Assert::IsFalse(scene.JoinerStore().brokerValues.contains(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsFalse(scene.machine.At(scene.joiner).exitStatus.has_value());
    Assert::AreEqual(std::size_t{1}, scene.JoinerStore().events.size());
  }

  TEST_METHOD(NoPairingIsOpenedForALogThatNoMachineCouldTake)
  {
    // Said when the person asks, and so before any root key signs for a machine that could not join.
    Scene scene;
    scene.Start();
    StoreStandIn& store = scene.machine.At(scene.approver).store;
    const std::vector<Encoding::SignedRecord> held = store.events;
    Encoding::SignedRecord large = held.back();
    large.signatures.assign(Encoding::KEY_EVENT_BYTES_MAX, 1);
    store.events.insert(store.events.end(), BrokerCore::PAIRING_LOG_BYTES_MAX / Encoding::KEY_EVENT_BYTES_MAX, large);
    const OwnerAnswer refused = scene.Ask(scene.approver, Encoding::AskOpenPairing{});
    Assert::AreEqual(static_cast<std::uint32_t>(Outcome::Rejected), static_cast<std::uint32_t>(refused.outcome));
    Assert::AreEqual(BrokerCore::DetailOf(ServiceDetail::LogTooLongToJoin), refused.detail);
    store.events = held;
    static_cast<void>(scene.Open());
  }
};

} // namespace Neuron::BrokerCoreTests
