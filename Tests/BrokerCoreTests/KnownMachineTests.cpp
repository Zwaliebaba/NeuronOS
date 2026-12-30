// Tests/BrokerCoreTests/KnownMachineTests.cpp
//
// A machine that is known by its key and is no device of yours (ADR-124), and a broker on a machine that is no device of
// anyone's yet (ADR-125): whom each believes, what each kind of session may ask, and what a broker without an identity
// does.
#include "pch.h"
#include "BrokerCore/Broker.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/SessionProofs.h"
#include "BrokerCore/TakenMessages.h"
#include "CppUnitTest.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/DeviceLock.h"
#include "Encoding/KnownMachines.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/HouseholdIdentity.h"
#include "Tests/BrokerCoreTests/Machine.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

using Session::PeerKind;
using Session::PeerName;

[[nodiscard]] PeerName MachineNamed(const TestKey& _key)
{
  return {.kind = PeerKind::Machine, .name = _key.Name()};
}

[[nodiscard]] Encoding::MachineKeys KeysOf(const TestKey& _key)
{
  const std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> seed{9};
  return {.sealing = Encoding::KeySealing::Open,
          .signingKeys = {_key.Secret()},
          .unwrappingKeys = {Encoding::SigningSecret(Crypto::WRAP_ALGORITHM_XWING, seed)}};
}

/// The center, which was told the key of a machine that is no device of the household.
struct Scene
{
  Scene()
    : books(house),
      proofs(*books.port, {.identity = books.identity.get(), .machine = nullptr, .clock = &books.identity->clock})
  {
    key.fill(7);
    proofs.SetMachines(std::vector{node.Group()});
  }

  [[nodiscard]] Encoding::SessionProof Proof() const
  {
    return MachineProofOf(node, MachineCertificateOf(node, key), node);
  }
  [[nodiscard]] std::optional<PeerName> OwnerIn(const Encoding::SessionProof& _proof)
  {
    return proofs.OwnerOf(Session::HandshakeRole::Answerer, key, *Encoding::WriteSessionProof(_proof));
  }
  [[nodiscard]] Encoding::SessionProof DeviceProof(std::size_t _device) const
  {
    const Household::Device& device = house.devices[_device];
    return SessionProofOf(device, SessionCertificateOf(device, key), device.workingKey);
  }

  Household house;
  Books books;
  BrokerCore::SessionProofs proofs;
  TestKey node{90};
  Crypto::SessionPublicKey key{};
};

/// A machine that has keys and no identity, by hand.
struct Lone
{
  explicit Lone(const TestKey& _key)
    : books(house),
      signer(BrokerCore::MachineSigner::Open(KeysOf(_key))),
      clock(*books.port, std::nullopt),
      proofs(*books.port, {.identity = nullptr, .machine = signer.get(), .clock = &clock})
  {
  }

  [[nodiscard]] Crypto::SessionPublicKey PublicKey()
  {
    Crypto::SessionPublicKey key{};
    Crypto::X25519PublicKey(proofs.OwnKey()->privateKey.View(), key);
    return key;
  }

  Household house; // for the port alone
  Books books;
  std::unique_ptr<BrokerCore::MachineSigner> signer;
  BrokerCore::TrustedClock clock;
  BrokerCore::SessionProofs proofs;
};

/// One broker whose store holds no identity, and the machine that the test plays beside it.
struct Empty
{
  explicit Empty(std::optional<TestKey> _stranger = TestKey(91))
    : machine(house, {CENTER}, true)
  {
    StoreStandIn& store = machine.At(0).store;
    store.brokerValues.clear();
    store.brokerValues[Encoding::KEPT_MACHINE_KEYS] = *Encoding::WriteMachineKeys(KeysOf(own));
    store.brokerValues[Encoding::KEPT_KNOWN_MACHINES] =
      *Encoding::WriteKnownMachines({.machines = {{.keys = known.Group(), .address = AddressAt(1)}}, .outside = {}});
    Held(machine.around.stranger).machineKey = _stranger;
    Held(machine.around.stranger).alsoPeers = {MachineNamed(own)};
  }

  void Start()
  {
    machine.Start();
    Assert::IsTrue(machine.RunUntil([this] { return machine.HasSaid("no device of anyone's yet"); }), L"the broker did not start");
  }

  Household house;
  Machine machine;
  TestKey own{50};
  TestKey known{91};
};

[[nodiscard]] Bytes ARoundOfSync()
{
  return *Encoding::WritePeerRequest(Encoding::PeerSync{10 * SECOND, {5, 6}});
}

} // namespace

TEST_CLASS(KnownMachineTests)
{
public:
  // ── Whom the proofs believe ──

  TEST_METHOD(AMachineKnownByItsKeyIsBelievedAndNamedByIt)
  {
    Scene scene;
    Assert::IsTrue(scene.OwnerIn(scene.Proof()) == MachineNamed(scene.node));
    Assert::IsTrue(scene.proofs.Machines() == std::vector{scene.node.Name()});

    // Nobody else's key does, and this one no longer once it was taken off the list.
    const TestKey other(92);
    Assert::IsFalse(scene.OwnerIn(MachineProofOf(other, MachineCertificateOf(other, scene.key), other)).has_value());
    const Bytes shown = *Encoding::WriteSessionProof(scene.Proof());
    Assert::IsTrue(scene.proofs.StillStands(MachineNamed(scene.node), shown));
    Assert::IsFalse(scene.proofs.StillStands({.kind = PeerKind::Device, .name = scene.node.Name()}, shown),
                    L"a machine counted as a device");
    scene.proofs.SetMachines({});
    Assert::IsFalse(scene.OwnerIn(scene.Proof()).has_value());
    Assert::IsFalse(scene.proofs.StillStands(MachineNamed(scene.node), shown));
  }

  TEST_METHOD(EachThingAMachinesProofHasToShow)
  {
    Scene scene;
    const TestKey other(92);
    const auto owner = [&scene](const auto& _change)
    {
      Encoding::MachineSessionCertificate certificate = MachineCertificateOf(scene.node, scene.key);
      _change(certificate);
      return scene.OwnerIn(MachineProofOf(scene.node, certificate, scene.node));
    };
    Assert::IsTrue(owner([](Encoding::MachineSessionCertificate&) {}).has_value());
    Assert::IsFalse(owner([](Encoding::MachineSessionCertificate& _it) { _it.sessionKey[0] ^= 1u; }).has_value());
    Assert::IsFalse(owner([&other](Encoding::MachineSessionCertificate& _it) { _it.machine = other.Name(); }).has_value());
    Assert::IsFalse(owner([](Encoding::MachineSessionCertificate& _it) { _it.expiresAtNanoseconds = WALL_START - 1; }).has_value());
    Assert::IsFalse(owner(
                      [](Encoding::MachineSessionCertificate& _it)
                      {
                        _it.issuedAtNanoseconds = WALL_START + DAY + HOUR;
                        _it.expiresAtNanoseconds = WALL_START + 2 * DAY;
                      })
                      .has_value());
    Assert::IsFalse(owner([](Encoding::MachineSessionCertificate& _it)
                          { _it.expiresAtNanoseconds = _it.issuedAtNanoseconds + BrokerCore::SESSION_CERTIFICATE_NANOSECONDS + 1; })
                      .has_value());

    // Another key's signature, the right key's over the certificate as something else, and the right signature beside
    // other keys.
    const Encoding::MachineSessionCertificate certificate = MachineCertificateOf(scene.node, scene.key);
    Assert::IsFalse(scene.OwnerIn(MachineProofOf(scene.node, certificate, other)).has_value());
    Encoding::SessionProof proof = scene.Proof();
    proof.sessionSignatures = scene.node.Sign(Crypto::HashOf(Crypto::HashKind::SessionCertificate, proof.sessionCertificate));
    Assert::IsFalse(scene.OwnerIn(proof).has_value());
    proof = scene.Proof();
    proof.machineKeys = other.Group();
    Assert::IsFalse(scene.OwnerIn(proof).has_value());
  }

  TEST_METHOD(ADeviceIsNeverAMachineBesideIt)
  {
    // Somebody put a device's own keys on the list. The log goes before the list, for as long as it names them.
    Scene scene;
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    scene.proofs.SetMachines(std::vector{scene.node.Group(), laptop.deviceKey.Group()});
    Assert::IsTrue(scene.proofs.Machines() == std::vector{scene.node.Name()});
    Assert::IsTrue(scene.OwnerIn(scene.DeviceProof(LAPTOP)) == PeerName{.kind = PeerKind::Device, .name = laptop.name});
    const Encoding::SessionProof asMachine =
      MachineProofOf(laptop.deviceKey, MachineCertificateOf(laptop.deviceKey, scene.key), laptop.deviceKey);
    Assert::IsFalse(scene.OwnerIn(asMachine).has_value(), L"a device's key signed for a session by itself");

    // Removed, it does not come back as the machine somebody was told the key of.
    scene.house.AddRootEvent(Encoding::RemoveDevice{.device = laptop.name, .cut = {}, .heir = std::nullopt, .keeps = {}});
    scene.books.TakeEvent(scene.house.events.back());
    // As a device it is one that is told of its removal when it comes, and nothing else (ADR-144).
    Assert::IsTrue(scene.OwnerIn(scene.DeviceProof(LAPTOP)) == PeerName{.kind = PeerKind::Told, .name = laptop.name});
    Assert::IsFalse(scene.OwnerIn(asMachine).has_value(), L"a removed device came back as a machine");
    Assert::IsFalse(
      scene.proofs.StillStands({.kind = PeerKind::Machine, .name = laptop.deviceKey.Name()}, *Encoding::WriteSessionProof(asMachine)));
    Assert::IsTrue(scene.proofs.Machines() == std::vector{scene.node.Name()});
  }

  TEST_METHOD(ADeviceOfAnotherIdentityIsAMachineHereAndNoDevice)
  {
    // It shows a working key as a device does. Its keys are in no log here, so all that counts is that they are known.
    Scene scene;
    Household::Device device = scene.house.devices[EDGE];
    device.deviceKey = scene.node;
    scene.house.Certify(device, WALL_START - DAY, WALL_START + DAY);
    const Encoding::SessionProof proof = SessionProofOf(device, SessionCertificateOf(device, scene.key), device.workingKey);
    Assert::IsTrue(scene.OwnerIn(proof) == MachineNamed(scene.node), L"it was named by the device it says it is");
    scene.proofs.SetMachines({});
    Assert::IsFalse(scene.OwnerIn(proof).has_value());
  }

  TEST_METHOD(TwoMachinesWithoutAnIdentityBelieveEachOtherByTheirKeys)
  {
    const TestKey first(50);
    const TestKey second(51);
    Lone one(first);
    Lone other(second);
    one.proofs.SetMachines(std::vector{second.Group()});
    const auto key = other.proofs.OwnKey();
    Assert::IsTrue(key != nullptr);
    const Crypto::SessionPublicKey publicKey = other.PublicKey();
    Assert::IsTrue(one.proofs.OwnerOf(Session::HandshakeRole::Answerer, publicKey, key->proof) == MachineNamed(second));
    Assert::IsTrue(other.proofs.OwnerOf(Session::HandshakeRole::Answerer, one.PublicKey(), one.proofs.OwnKey()->proof) == std::nullopt,
                   L"it was told no key");

    // Not for another key, and not with a byte changed anywhere.
    Crypto::SessionPublicKey changedKey = publicKey;
    changedKey[0] ^= 1u;
    Assert::IsFalse(one.proofs.OwnerOf(Session::HandshakeRole::Answerer, changedKey, key->proof).has_value());
    for (std::size_t place = 0; place < key->proof.size(); ++place)
    {
      Bytes changed = key->proof;
      changed[place] ^= 0x10u;
      Assert::IsFalse(one.proofs.OwnerOf(Session::HandshakeRole::Answerer, publicKey, changed).has_value(),
                      L"a changed proof was believed");
    }
  }

  TEST_METHOD(AMachineWithoutAnIdentityBelievesNoDeviceItWasNotToldTheKeyOf)
  {
    // It has no log, so a device of a household is a stranger to it until somebody tells it the device's key.
    Scene scene;
    Lone lone(TestKey(50));
    const Bytes proof = *Encoding::WriteSessionProof(scene.DeviceProof(EDGE));
    Assert::IsFalse(lone.proofs.OwnerOf(Session::HandshakeRole::Answerer, scene.key, proof).has_value());
    const TestKey& edge = scene.house.devices[EDGE].deviceKey;
    lone.proofs.SetMachines(std::vector{edge.Group()});
    Assert::IsTrue(lone.proofs.OwnerOf(Session::HandshakeRole::Answerer, scene.key, proof) == MachineNamed(edge));
  }

  // ── What each kind of session may ask ──

  TEST_METHOD(EachKindOfSessionHasItsOwnListAndTheListsAreClosed)
  {
    using BrokerCore::IsTaken;
    using BrokerCore::Standing;
    // Where the others were seen (ADR-140), a home device's locks (ADR-137) and a suspension of the device that is told
    // (ADR-144) are the last: between accepted devices, and nobody else.
    const std::vector<Encoding::PeerRequest> ofDevices{Encoding::PeerCall{},      Encoding::PeerSync{},  Encoding::PeerKeyAsk{},
                                                       Encoding::PeerAddresses{}, Encoding::PeerLocks{}, Encoding::PeerSuspension{}};
    // What a machine that asks to join sends is taken in a pairing alone (Tests/BrokerCoreTests/JoinTests.cpp).
    const std::vector<Encoding::PeerRequest> ofAPairing{Encoding::PairingCommit{}, Encoding::PairingOpen{}, Encoding::PairingFetch{}};
    // Key events that a device hands another are the seventh (Tests/BrokerCoreTests/LiftTests.cpp).
    // What is asked of a storage node is the eighth (Tests/BrokerCoreTests/NodeHostTests.cpp).
    // What a device sends a machine it asks to store for it are two more (Tests/BrokerCoreTests/IntroductionTests.cpp).
    // What a machine that is not yours is sent are the last two, and nobody takes them (Tests/BrokerCoreTests/OutsideTests.cpp).
    Assert::AreEqual(std::variant_size_v<Encoding::PeerRequest>, ofDevices.size() + ofAPairing.size() + 6,
                     L"a new message is on no list until it is put on one");
    for (const bool isOfDevices : {true, false})
    {
      for (const Encoding::PeerRequest& request : isOfDevices ? ofDevices : ofAPairing)
      {
        Assert::AreEqual(isOfDevices, IsTaken(Standing::Device, PeerKind::Device, request));
        Assert::IsFalse(IsTaken(Standing::Device, PeerKind::Machine, request));
        Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Device, request));
        Assert::IsFalse(IsTaken(Standing::Joining, PeerKind::Machine, request));
      }
    }
  }

  TEST_METHOD(ADeviceTakesNoDevicesMessageFromAMachineItKnowsByItsKey)
  {
    Household house;
    Machine machine(house, {CENTER}, true);
    const TestKey node(91);
    machine.At(0).store.brokerValues[Encoding::KEPT_KNOWN_MACHINES] =
      *Encoding::WriteKnownMachines({.machines = {{.keys = node.Group(), .address = AddressAt(1)}}, .outside = {}});
    Held(machine.around.stranger).machineKey = node;
    machine.Start();
    Assert::IsTrue(machine.ReachAsStranger(0), L"a machine known by its key made no session");
    // A round of sync is what a device asks. From this machine it ends the connection, and nothing reaches the store.
    Assert::IsTrue(machine.AskAsStranger(0, ARoundOfSync()).outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(machine.AskAsStranger(0, {1, 2, 3}).outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(machine.At(0).store.syncsServed.empty());
    Assert::IsFalse(machine.around.isBroken);
    Assert::IsFalse(machine.At(0).exitStatus.has_value());
  }

  TEST_METHOD(AMachineThatIsNotKnownMakesNoSession)
  {
    Household house;
    Machine machine(house, {CENTER}, true);
    Held(machine.around.stranger).machineKey = TestKey(91);
    machine.Start();
    Assert::IsFalse(machine.ReachAsStranger(0));
  }

  TEST_METHOD(WhatNoReaderTakesEndsTheSessionOfADeviceToo)
  {
    Household house;
    Machine machine(house, {CENTER}, true);
    machine.Start();
    Assert::IsTrue(machine.ReachAsStranger(0));
    Assert::IsTrue(machine.AskAsStranger(0, {1, 2, 3}).outcome != Session::RequestOutcome::Answered);
    // It is a device of yours still, and makes a new session.
    Assert::IsTrue(machine.ReachAsStranger(0));
    Assert::IsFalse(machine.At(0).exitStatus.has_value());
  }

  // ── A broker without an identity ──

  TEST_METHOD(ABrokerWithAnEmptyStoreMakesKeysAndKeepsThem)
  {
    Empty scene;
    StoreStandIn& store = scene.machine.At(0).store;
    store.brokerValues.clear();
    scene.Start();
    Assert::IsTrue(store.brokerValues.contains(Encoding::KEPT_MACHINE_KEYS), L"its keys were shown before they were kept");
    const Bytes kept = store.brokerValues.at(Encoding::KEPT_MACHINE_KEYS);
    // Under a lock from the first write on (ADR-144): the store was never handed them in the clear.
    Assert::IsTrue(Encoding::IsDeviceLockRecord(kept), L"the keys it drew lie open in the store");
    Assert::IsFalse(Encoding::ReadMachineKeys(kept).has_value());
    const auto keys = Encoding::ReadKeptMachineKeys(kept);
    Assert::IsTrue(keys.has_value() && keys->signingKeys.size() == 1 && keys->unwrappingKeys.size() == 1);
    for (const auto* secrets : {&Held(keys).signingKeys, &Held(keys).unwrappingKeys})
    {
      const auto secret = secrets->front().Bytes();
      Assert::IsTrue(std::ranges::search(kept, secret.first(16)).empty(), L"a secret key stands in what the store was handed");
    }
    Assert::IsFalse(store.brokerValues.contains(Encoding::KEPT_DEVICE_KEYS));
    Assert::IsFalse(store.isBroken);

    // It is the same machine after the power was cut.
    scene.machine.CutPower();
    scene.Start();
    Assert::IsTrue(store.brokerValues.at(Encoding::KEPT_MACHINE_KEYS) == kept);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
  }

  TEST_METHOD(ABrokerWithoutAnIdentityAnswersTheRuntimeAndTheStoreWithNothing)
  {
    Empty scene;
    scene.Start();
    const auto refused = [](const auto& _answer)
    {
      Assert::AreEqual(static_cast<std::uint32_t>(PCode::Outcome::Rejected), static_cast<std::uint32_t>(_answer.outcome));
      Assert::AreEqual(static_cast<std::uint32_t>(Encoding::ServiceDetail::NoIdentity), _answer.detail);
      Assert::IsFalse(_answer.results.has_value());
    };
    refused(scene.machine.Ask(0, Encoding::FindHosts{scene.house.counter}));
    refused(scene.machine.Ask(0, Encoding::FindKeepingKey{}));
    // What the person asks is read, since it may ask the machine to join. Anything else is answered as little.
    const auto asked = scene.machine.Ask(0, Encoding::OwnerAsks{{1, 2, 3}});
    Assert::IsTrue(asked.outcome == PCode::Outcome::Done);
    const auto answer = Encoding::ReadOwnerAnswer(ResultOf<Encoding::OwnerAnswered>(asked).answer);
    Assert::IsTrue(answer && PCode::EffectOf(answer->outcome) == PCode::Effect::None && answer->body.empty());
    refused(scene.machine.AskAsStore(0, Encoding::TakeKeyEvents{{scene.house.events.back()}}));
    refused(scene.machine.AskAsStore(0, Encoding::ReadSyncScope{.device = scene.house.devices[EDGE].name, .hasReadLog = true}));
    Assert::IsFalse(scene.machine.At(0).store.isBroken);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
  }

  TEST_METHOD(ABrokerWithoutAnIdentityMakesASessionWithAMachineItKnowsAndTakesNothingFromIt)
  {
    Empty scene;
    scene.Start();
    const PeerName broker = MachineNamed(scene.own);
    Assert::IsTrue(scene.machine.ReachAsStranger(0, broker), L"the machine it knows made no session with it");
    Assert::IsTrue(scene.machine.AskAsStranger(0, ARoundOfSync(), broker).outcome != Session::RequestOutcome::Answered);
    Assert::IsTrue(scene.machine.AskAsStranger(0, {1, 2, 3}, broker).outcome != Session::RequestOutcome::Answered);
    Assert::IsFalse(scene.machine.around.isBroken);
    Assert::IsFalse(scene.machine.At(0).exitStatus.has_value());
  }

  TEST_METHOD(ABrokerWithoutAnIdentityMakesNoSessionWithAnyoneElse)
  {
    // Not with a machine it was not told the key of, and not with a device of a household: it has no log to know one by.
    Empty unknown(TestKey(92));
    unknown.Start();
    Assert::IsFalse(unknown.machine.ReachAsStranger(0, MachineNamed(unknown.own)));

    Empty device(std::nullopt);
    device.Start();
    Assert::IsFalse(device.machine.ReachAsStranger(0, MachineNamed(device.own)));
  }

  TEST_METHOD(KeysOfAMachineThatDoNotReadAreNotReplaced)
  {
    Empty scene;
    StoreStandIn& store = scene.machine.At(0).store;
    store.brokerValues[Encoding::KEPT_MACHINE_KEYS].pop_back();
    const Bytes kept = store.brokerValues.at(Encoding::KEPT_MACHINE_KEYS);
    scene.machine.Start();
    Assert::IsTrue(scene.machine.RunUntil([&scene] { return scene.machine.At(0).exitStatus.has_value(); }), L"it did not end");
    Assert::AreEqual(BrokerCore::EXIT_NOT_STARTED, Held(scene.machine.At(0).exitStatus));
    Assert::IsTrue(scene.machine.HasSaid("machine's keys can't be read"));
    Assert::IsTrue(store.brokerValues.at(Encoding::KEPT_MACHINE_KEYS) == kept);
  }

  TEST_METHOD(AListOfKnownMachinesThatDoesNotReadStopsTheStart)
  {
    Household house;
    Machine machine(house, {CENTER});
    machine.At(0).store.brokerValues[Encoding::KEPT_KNOWN_MACHINES] = {1, 2, 3};
    machine.Start();
    Assert::IsTrue(machine.RunUntil([&machine] { return machine.At(0).exitStatus.has_value(); }), L"it did not end");
    Assert::AreEqual(BrokerCore::EXIT_NOT_STARTED, Held(machine.At(0).exitStatus));
    Assert::IsTrue(machine.HasSaid("machines known by their keys can't be read"));
  }
};

} // namespace Neuron::BrokerCoreTests
