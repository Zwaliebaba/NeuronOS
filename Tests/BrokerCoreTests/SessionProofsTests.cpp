// Tests/BrokerCoreTests/SessionProofsTests.cpp
//
// Whom the broker believes at the other end of a session (ADR-074): each thing a proof has to show, taken away or changed.
#include "pch.h"
#include "BrokerCore/SessionProofs.h"
#include "CppUnitTest.h"
#include "Tests/BrokerCoreTests/Books.h"
#include "Tests/BrokerCoreTests/Household.h"
#include "Tests/BrokerCoreTests/HouseholdIdentity.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{
namespace
{

[[nodiscard]] BrokerCore::SessionSelf SelfOf(const Books& _books)
{
  return {.identity = _books.identity.get(), .machine = nullptr, .clock = &_books.identity->clock};
}

[[nodiscard]] Session::PeerName DeviceNamed(const Hash256& _device)
{
  return {.kind = Session::PeerKind::Device, .name = _device};
}

/// The center, which is shown the proof of another device.
struct Scene
{
  Scene()
    : books(house),
      proofs(*books.port, SelfOf(books))
  {
    key.fill(7);
  }

  [[nodiscard]] Encoding::SessionProof Proof(std::size_t _device) const
  {
    const Household::Device& device = house.devices[_device];
    return SessionProofOf(device, SessionCertificateOf(device, key), device.workingKey);
  }
  [[nodiscard]] std::optional<Session::PeerName> OwnerIn(const Encoding::SessionProof& _proof)
  {
    return proofs.OwnerOf(Session::HandshakeRole::Answerer, key, *Encoding::WriteSessionProof(_proof));
  }
  [[nodiscard]] std::optional<Session::PeerName> OwnerOf(std::size_t _device)
  {
    return OwnerIn(Proof(_device));
  }

  Household house;
  Books books;
  BrokerCore::SessionProofs proofs;
  Crypto::SessionPublicKey key{};
};

} // namespace

TEST_CLASS(SessionProofsTests)
{
public:
  TEST_METHOD(ADeviceOfTheLogIsBelieved)
  {
    Scene scene;
    for (const std::size_t device : {CENTER, EDGE, LAPTOP})
    {
      Assert::IsTrue(scene.OwnerOf(device) == DeviceNamed(scene.house.devices[device].name));
    }
  }

  TEST_METHOD(TwoBrokersBelieveEachOther)
  {
    Household house;
    Books center(house, CENTER);
    Books edge(house, EDGE);
    BrokerCore::SessionProofs centers(*center.port, SelfOf(center));
    BrokerCore::SessionProofs edges(*edge.port, SelfOf(edge));
    const auto key = edges.OwnKey();
    Assert::IsTrue(key != nullptr);
    Crypto::SessionPublicKey publicKey{};
    Crypto::X25519PublicKey(key->privateKey.View(), publicKey);
    Assert::IsTrue(centers.OwnerOf(Session::HandshakeRole::Answerer, publicKey, key->proof) == DeviceNamed(house.devices[EDGE].name));

    // Not for another key, and not with a byte changed anywhere.
    Crypto::SessionPublicKey other = publicKey;
    other[0] ^= 1u;
    Assert::IsFalse(centers.OwnerOf(Session::HandshakeRole::Answerer, other, key->proof).has_value());
    for (std::size_t place = 0; place < key->proof.size(); ++place)
    {
      Bytes changed = key->proof;
      changed[place] ^= 0x10u;
      Assert::IsFalse(centers.OwnerOf(Session::HandshakeRole::Answerer, publicKey, changed).has_value(), L"a changed proof was believed");
    }
    Assert::IsFalse(centers.OwnerOf(Session::HandshakeRole::Answerer, publicKey, {}).has_value());
  }

  TEST_METHOD(ASessionKeyIsReplacedEachDay)
  {
    Household house;
    Books books(house);
    BrokerCore::SessionProofs proofs(*books.port, SelfOf(books));
    const auto first = proofs.OwnKey();
    Assert::IsTrue(first != nullptr);
    books.Run(DAY - HOUR);
    Assert::IsTrue(proofs.OwnKey() == first);
    books.Run(HOUR);
    const auto second = proofs.OwnKey();
    Assert::IsTrue(second != nullptr && second != first);
    Assert::IsFalse(std::ranges::equal(first->privateKey.View(), second->privateKey.View()));
  }

  TEST_METHOD(AClockThatIsPutRightMakesANewSessionKey)
  {
    Household house;
    Books books(house);
    BrokerCore::SessionProofs proofs(*books.port, SelfOf(books));
    books.SetWallClock(WALL_START - 100 * DAY);
    const auto first = proofs.OwnKey();
    books.SetWallClock(WALL_START);
    const auto second = proofs.OwnKey();
    Assert::IsTrue(first != nullptr && second != nullptr && second != first);
  }

  TEST_METHOD(OnlyTheWorkingKeySignsForASessionKey)
  {
    Scene scene;
    const Household::Device& edge = scene.house.devices[EDGE];
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Encoding::SessionCertificate certificate = SessionCertificateOf(edge, scene.key);
    // Another device of yours can't speak for this one, nor can the device's own other key.
    Assert::IsFalse(scene.OwnerIn(SessionProofOf(edge, certificate, laptop.workingKey)).has_value());
    Assert::IsFalse(scene.OwnerIn(SessionProofOf(edge, certificate, edge.deviceKey)).has_value());
    Assert::IsFalse(scene.OwnerIn(SessionProofOf(laptop, certificate, laptop.workingKey)).has_value());
    // The signature is over the certificate as what it is.
    Encoding::SessionProof proof = scene.Proof(EDGE);
    proof.sessionSignatures = edge.workingKey.Sign(Crypto::HashOf(Crypto::HashKind::Token, proof.sessionCertificate));
    Assert::IsFalse(scene.OwnerIn(proof).has_value());
  }

  TEST_METHOD(OnlyADeviceOfTheLogSignsForAWorkingKey)
  {
    Scene scene;
    Household::Device device = scene.house.devices[EDGE];
    const auto ownerWith = [&](const TestKey& _deviceKey)
    {
      device.deviceKey = _deviceKey;
      scene.house.Certify(device, WALL_START - DAY, WALL_START + DAY);
      return scene.OwnerIn(SessionProofOf(device, SessionCertificateOf(device, scene.key), device.workingKey));
    };
    Assert::IsFalse(ownerWith(scene.house.strangeKey).has_value());
    Assert::IsFalse(ownerWith(scene.house.devices[LAPTOP].deviceKey).has_value());
    Assert::IsTrue(ownerWith(scene.house.devices[EDGE].deviceKey).has_value());
  }

  TEST_METHOD(WhatIsNotInForceIsNotBelieved)
  {
    Scene scene;
    const Household::Device& edge = scene.house.devices[EDGE];
    const auto owner = [&](std::uint64_t _issued, std::uint64_t _expires)
    {
      Encoding::SessionCertificate certificate = SessionCertificateOf(edge, scene.key);
      certificate.issuedAtNanoseconds = _issued;
      certificate.expiresAtNanoseconds = _expires;
      return scene.OwnerIn(SessionProofOf(edge, certificate, edge.workingKey));
    };
    Assert::IsTrue(owner(WALL_START - DAY, WALL_START + HOUR).has_value());
    Assert::IsFalse(owner(WALL_START - DAY, WALL_START - 1).has_value());
    Assert::IsTrue(owner(WALL_START + DAY - HOUR, WALL_START + 2 * DAY).has_value(), L"clocks may differ by a day");
    Assert::IsFalse(owner(WALL_START + DAY + HOUR, WALL_START + 2 * DAY).has_value());

    Household::Device device = edge;
    scene.house.Certify(device, WALL_START - 2 * DAY, WALL_START - DAY);
    Assert::IsFalse(scene.OwnerIn(SessionProofOf(device, SessionCertificateOf(device, scene.key), device.workingKey)).has_value());
  }

  TEST_METHOD(ARenewedWorkingKeyThatWasNotSyncedYetIsBelieved)
  {
    // The edge has a new working key, certified at a position the center hasn't heard of. It is this session that will
    // tell it.
    Scene scene;
    Household::Device device = scene.house.devices[EDGE];
    device.workingKey = TestKey(77);
    scene.house.position = {Filled(0xAB)};
    scene.house.Certify(device, WALL_START - HOUR, WALL_START + DAY);
    Assert::IsTrue(scene.OwnerIn(SessionProofOf(device, SessionCertificateOf(device, scene.key), device.workingKey)) ==
                   DeviceNamed(device.name));
    Assert::IsTrue(scene.books.identity->log.FindCertificate(device.certificateName) == nullptr, L"what a proof shows is not kept");
  }

  TEST_METHOD(ASuspendedDeviceIsNotBelievedNorItsOldKeyAfterTheLift)
  {
    Scene scene;
    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, LAPTOP, {});
    const Encoding::SessionProof old = scene.Proof(LAPTOP);
    scene.books.TakeEvent(suspension);
    // It is no device. When it comes it is one that is told (ADR-144), and nobody dials it as anything.
    const Bytes oldBytes = *Encoding::WriteSessionProof(old);
    const Session::PeerName told{.kind = Session::PeerKind::Told, .name = scene.house.devices[LAPTOP].name};
    Assert::IsTrue(scene.OwnerIn(old) == told);
    Assert::IsFalse(scene.proofs.OwnerOf(Session::HandshakeRole::Starter, scene.key, oldBytes).has_value());
    Assert::IsTrue(scene.proofs.StillStands(told, oldBytes));
    Assert::IsFalse(scene.proofs.StillStands(DeviceNamed(told.name), oldBytes));
    Assert::IsFalse(scene.proofs.StillStands({.kind = Session::PeerKind::Told, .name = scene.house.devices[EDGE].name}, oldBytes));
    scene.house.Show(suspension);
    const Hash256 lift = scene.house.AddRootEvent(
      Encoding::LiftSuspension{.device = scene.house.devices[LAPTOP].name, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    scene.books.TakeEvent(scene.house.events.back());
    Assert::IsFalse(scene.OwnerIn(old).has_value(), L"whoever copied the old key got a session back with the lift");
    Assert::IsFalse(scene.proofs.StillStands(told, oldBytes), L"a device that is suspended no longer is still told");
    // The new certificate names the lift it was made after.
    scene.house.position = {lift};
    scene.house.Certify(scene.house.devices[LAPTOP], WALL_START - HOUR, WALL_START + DAY);
    Assert::IsTrue(scene.OwnerOf(LAPTOP).has_value());
  }

  TEST_METHOD(ASessionCertificateForYearsIsRefused)
  {
    Scene scene;
    const Household::Device& device = scene.house.devices[LAPTOP];
    Encoding::SessionCertificate certificate = SessionCertificateOf(device, scene.key);
    certificate.issuedAtNanoseconds = WALL_START;
    certificate.expiresAtNanoseconds = WALL_START + BrokerCore::SESSION_CERTIFICATE_NANOSECONDS;
    Assert::IsTrue(scene.OwnerIn(SessionProofOf(device, certificate, device.workingKey)).has_value());
    certificate.expiresAtNanoseconds += 1;
    Assert::IsFalse(scene.OwnerIn(SessionProofOf(device, certificate, device.workingKey)).has_value());
  }

  TEST_METHOD(WhatWasShownFallsWithASuspensionAlsoWhenItsLiftComesWithIt)
  {
    // Sync hands both events over in one call, so the device is never seen suspended.
    Scene scene;
    const Hash256 laptop = scene.house.devices[LAPTOP].name;
    const Bytes old = *Encoding::WriteSessionProof(scene.Proof(LAPTOP));
    const Bytes others = *Encoding::WriteSessionProof(scene.Proof(EDGE));
    Assert::IsTrue(scene.proofs.StillStands(DeviceNamed(laptop), old));
    Assert::IsFalse(scene.proofs.StillStands(DeviceNamed(laptop), others));
    Assert::IsFalse(scene.proofs.StillStands(DeviceNamed(laptop), {}));

    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, LAPTOP, {});
    scene.house.Show(suspension);
    scene.house.AddRootEvent(Encoding::LiftSuspension{.device = laptop, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    const std::vector<Encoding::SignedRecord> both{suspension, scene.house.events.back()};
    for (const Encoding::RecordVerdict verdict : scene.books.identity->log.TakeEvents(both))
    {
      Assert::IsTrue(verdict == Encoding::RecordVerdict::Taken);
    }
    Assert::IsTrue(scene.books.identity->log.IsAccepted(laptop));
    Assert::IsFalse(scene.proofs.StillStands(DeviceNamed(laptop), old), L"the session of whoever copied the old key goes on");
    Assert::IsTrue(scene.proofs.StillStands(DeviceNamed(scene.house.devices[EDGE].name), others));
  }

  // ---- A locked device (ADR-144) ----

  [[nodiscard]] static std::optional<Session::PeerName> LockedOwnerIn(Scene& _scene, const Encoding::LockedSessionProof& _proof,
                                                                      Session::HandshakeRole _role = Session::HandshakeRole::Answerer)
  {
    return _scene.proofs.OwnerOf(_role, _scene.key, *Encoding::WriteLockedSessionProof(_proof));
  }

  TEST_METHOD(ALockedDeviceOfTheLogIsALockedPeerAndNeverADevice)
  {
    Scene scene;
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Session::PeerName locked{.kind = Session::PeerKind::Locked, .name = laptop.name};
    for (const Session::HandshakeRole role : {Session::HandshakeRole::Answerer, Session::HandshakeRole::Starter})
    {
      Assert::IsTrue(LockedOwnerIn(scene, LockedProofOf(laptop, scene.key), role) == locked);
    }
    // Whoever is dialed as a device and answers locked is not the device that was asked for.
    const Bytes proof = *Encoding::WriteLockedSessionProof(LockedProofOf(laptop, scene.key));
    Assert::IsTrue(scene.proofs.AnswererOf(DeviceNamed(laptop.name), scene.key, proof) == locked);
    // It stands as what it was taken for, and as nothing else.
    Assert::IsTrue(scene.proofs.StillStands(locked, proof));
    Assert::IsFalse(scene.proofs.StillStands(DeviceNamed(laptop.name), proof));
    Assert::IsFalse(scene.proofs.StillStands(locked, *Encoding::WriteSessionProof(scene.Proof(LAPTOP))));
    Assert::IsFalse(scene.proofs.StillStands({.kind = Session::PeerKind::Locked, .name = scene.house.devices[EDGE].name}, proof));
    // The session key is the one the handshake proved.
    Crypto::SessionPublicKey other = scene.key;
    other[0] ^= 1u;
    Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(laptop, other)).has_value());
  }

  TEST_METHOD(EveryLinkOfALockedDevicesProofIsSignedByTheOneBefore)
  {
    Scene scene;
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Household::Device& edge = scene.house.devices[EDGE];
    const TestKey standingKey = StandingKeyOf(laptop);
    const LockedProofParts parts = LockedPartsOf(laptop, scene.key);
    Assert::IsTrue(LockedOwnerIn(scene, LockedProofOf(laptop, parts, laptop.workingKey, standingKey)).has_value());

    // The standing key signs for the session key: not the working key, the device key, or another device's standing key.
    for (const TestKey& signer : {laptop.workingKey, laptop.deviceKey, StandingKeyOf(edge), TestKey(199)})
    {
      Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(laptop, parts, laptop.workingKey, signer)).has_value());
    }
    // The working key signs for the standing key: not the standing key itself, the device key, or another device.
    for (const TestKey& signer : {standingKey, laptop.deviceKey, edge.workingKey})
    {
      Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(laptop, parts, signer, standingKey)).has_value());
    }
    // Each certificate names the one before it.
    LockedProofParts changed = parts;
    changed.standing.signer.certificate = edge.certificateName;
    Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(laptop, changed, laptop.workingKey, standingKey)).has_value());
    changed = parts;
    changed.standing.signer.device = edge.name;
    Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(laptop, changed, laptop.workingKey, standingKey)).has_value());
    changed = parts;
    changed.session.device = edge.name;
    Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(laptop, changed, laptop.workingKey, standingKey)).has_value());
    changed = parts;
    changed.session.standingCertificate.fill(0x77);
    Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(laptop, changed, laptop.workingKey, standingKey)).has_value());

    // A proof whose parts are another device's is that device's or nobody's.
    Encoding::LockedSessionProof mixed = LockedProofOf(laptop, scene.key);
    mixed.machineKeys = edge.deviceKey.Group();
    Assert::IsFalse(LockedOwnerIn(scene, mixed).has_value());
    mixed = LockedProofOf(laptop, scene.key);
    mixed.workingKeyCertificate = edge.certificate.item;
    mixed.workingKeySignatures = edge.certificate.signatures;
    Assert::IsFalse(LockedOwnerIn(scene, mixed).has_value());

    // A signature of a standing key over the same bytes under the kind of a device's session is none here, and the
    // other way round: a device's proof with a standing key's signature is no device.
    Encoding::LockedSessionProof otherKind = LockedProofOf(laptop, scene.key);
    otherKind.sessionSignatures = standingKey.Sign(Crypto::HashOf(Crypto::HashKind::SessionCertificate, otherKind.sessionCertificate));
    Assert::IsFalse(LockedOwnerIn(scene, otherKind).has_value());
    Assert::IsFalse(scene.OwnerIn(SessionProofOf(laptop, SessionCertificateOf(laptop, scene.key), standingKey)).has_value());
  }

  TEST_METHOD(AStandingKeyCountsForThirtyDaysAndNoLonger)
  {
    Scene scene;
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const TestKey standingKey = StandingKeyOf(laptop);
    const auto owner = [&](const LockedProofParts& _parts)
    { return LockedOwnerIn(scene, LockedProofOf(laptop, _parts, laptop.workingKey, standingKey)); };
    LockedProofParts parts = LockedPartsOf(laptop, scene.key);
    parts.standing.issuedAtNanoseconds = WALL_START - DAY;
    parts.standing.expiresAtNanoseconds = parts.standing.issuedAtNanoseconds + BrokerCore::STANDING_CERTIFICATE_NANOSECONDS;
    Assert::IsTrue(owner(parts).has_value());
    // A certificate that says more is refused, whatever it says.
    parts.standing.expiresAtNanoseconds += 1;
    Assert::IsFalse(owner(parts).has_value(), L"a standing key was taken for longer than 30 days");
    // One that has run out, and one from a time that is not yet.
    parts = LockedPartsOf(laptop, scene.key);
    parts.standing.issuedAtNanoseconds = WALL_START - 31 * DAY;
    parts.standing.expiresAtNanoseconds = WALL_START - DAY;
    Assert::IsFalse(owner(parts).has_value(), L"a device that was not unlocked for 30 days went on receiving");
    parts = LockedPartsOf(laptop, scene.key);
    parts.standing.issuedAtNanoseconds = WALL_START + 3 * DAY; // further ahead than two clocks may differ
    parts.standing.expiresAtNanoseconds = WALL_START + 4 * DAY;
    Assert::IsFalse(owner(parts).has_value());
    // The session's certificate lasts as a device's does.
    parts = LockedPartsOf(laptop, scene.key);
    parts.session.issuedAtNanoseconds = WALL_START;
    parts.session.expiresAtNanoseconds = WALL_START + BrokerCore::SESSION_CERTIFICATE_NANOSECONDS + 1;
    Assert::IsFalse(owner(parts).has_value());
    parts.session.expiresAtNanoseconds = WALL_START - 1;
    parts.session.issuedAtNanoseconds = WALL_START - HOUR;
    Assert::IsFalse(owner(parts).has_value());
  }

  TEST_METHOD(ALockedDeviceThatIsSuspendedRemovedOrLiftedIsNoPeer)
  {
    Scene scene;
    const Household::Device& laptop = scene.house.devices[LAPTOP];
    const Session::PeerName locked{.kind = Session::PeerKind::Locked, .name = laptop.name};
    const Encoding::LockedSessionProof old = LockedProofOf(laptop, scene.key);
    const Bytes oldBytes = *Encoding::WriteLockedSessionProof(old);
    Assert::IsTrue(LockedOwnerIn(scene, old) == locked);

    const Encoding::SignedRecord suspension = scene.house.Suspension(CENTER, LAPTOP, {});
    scene.books.TakeEvent(suspension);
    // It is one that is told when it comes, and no locked peer: nothing is taken from it.
    const Session::PeerName told{.kind = Session::PeerKind::Told, .name = laptop.name};
    Assert::IsTrue(LockedOwnerIn(scene, old) == told, L"a suspended device syncs on, locked");
    Assert::IsFalse(LockedOwnerIn(scene, old, Session::HandshakeRole::Starter).has_value());
    Assert::IsFalse(scene.proofs.StillStands(locked, oldBytes));
    Assert::IsTrue(scene.proofs.StillStands(told, oldBytes));
    // After the lift its standing key rests on a working key from before it, and the device waits (ADR-144). It is not
    // the peer that is dialed to be told of the lift either: that is asked of the working key.
    scene.house.Show(suspension);
    const Hash256 lift =
      scene.house.AddRootEvent(Encoding::LiftSuspension{.device = laptop.name, .accepted = Encoding::AcceptNothing{}, .reaches = {}});
    scene.books.TakeEvent(scene.house.events.back());
    for (const Session::HandshakeRole role : {Session::HandshakeRole::Answerer, Session::HandshakeRole::Starter})
    {
      Assert::IsFalse(LockedOwnerIn(scene, old, role).has_value(), L"whoever copied the standing key got a session back with the lift");
    }
    Assert::IsFalse(scene.proofs.StillStands(locked, oldBytes));
    // Certified anew after the lift, with a standing key under the new certificate, it is a peer again.
    scene.house.position = {lift};
    scene.house.Certify(scene.house.devices[LAPTOP], WALL_START - HOUR, WALL_START + DAY);
    Assert::IsFalse(LockedOwnerIn(scene, old).has_value());
    Assert::IsTrue(LockedOwnerIn(scene, LockedProofOf(scene.house.devices[LAPTOP], scene.key)) == locked);

    scene.house.AddRootEvent(Encoding::RemoveDevice{.device = laptop.name, .cut = {}, .heir = std::nullopt, .keeps = {}});
    scene.books.TakeEvent(scene.house.events.back());
    Assert::IsTrue(LockedOwnerIn(scene, LockedProofOf(scene.house.devices[LAPTOP], scene.key)) == told);
    Assert::IsFalse(
      LockedOwnerIn(scene, LockedProofOf(scene.house.devices[LAPTOP], scene.key), Session::HandshakeRole::Starter).has_value());
    // A standing key that nobody signed is told nothing either.
    Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(scene.house.devices[LAPTOP], LockedPartsOf(scene.house.devices[LAPTOP], scene.key),
                                                       scene.house.devices[LAPTOP].workingKey, TestKey(199)))
                      .has_value());
  }

  TEST_METHOD(ThisDevicesOwnStandingKeyIsNoPeer)
  {
    // Whoever copied the standing key of the device that is asked is not that device come to visit itself.
    Scene scene;
    Assert::IsFalse(LockedOwnerIn(scene, LockedProofOf(scene.house.devices[CENTER], scene.key)).has_value());
  }

  TEST_METHOD(ARemovedDeviceIsNotBelieved)
  {
    Scene scene;
    scene.house.AddRootEvent(
      Encoding::RemoveDevice{.device = scene.house.devices[LAPTOP].name, .cut = {}, .heir = std::nullopt, .keeps = {}});
    scene.books.TakeEvent(scene.house.events.back());
    // It is no device. When it comes it is told that it was removed (ADR-144), and nobody dials it.
    const Session::PeerName told{.kind = Session::PeerKind::Told, .name = scene.house.devices[LAPTOP].name};
    Assert::IsTrue(scene.OwnerOf(LAPTOP) == told);
    const Bytes proof = *Encoding::WriteSessionProof(scene.Proof(LAPTOP));
    Assert::IsFalse(scene.proofs.OwnerOf(Session::HandshakeRole::Starter, scene.key, proof).has_value());
    Assert::IsFalse(scene.proofs.StillStands(DeviceNamed(told.name), proof));
    Assert::IsTrue(scene.OwnerOf(EDGE) == DeviceNamed(scene.house.devices[EDGE].name));
  }

  TEST_METHOD(OnlyTheDialOfTheIntroductionTakesWhoeverAnswers)
  {
    // The center's proofs, shown the proof of a machine nobody told it of, and of its own edge.
    Household house;
    Books books(house);
    BrokerCore::SessionProofs proofs(*books.port, SelfOf(books));
    Crypto::SessionPublicKey key{};
    key.fill(7);
    const TestKey node(50);
    const TestKey other(51);
    const auto proofOf = [&key](const TestKey& _machine)
    { return *Encoding::WriteSessionProof(MachineProofOf(_machine, MachineCertificateOf(_machine, key), _machine)); };
    const Household::Device& edge = house.devices[EDGE];
    const Bytes edgeProof = *Encoding::WriteSessionProof(SessionProofOf(edge, SessionCertificateOf(edge, key), edge.workingKey));
    const Session::PeerName introduced{.kind = Session::PeerKind::Introduced, .name = {}};
    const Session::PeerName asDevice{.kind = Session::PeerKind::Device, .name = edge.name};
    const Session::PeerName asMachine{.kind = Session::PeerKind::Machine, .name = node.Name()};

    // Not asking, nobody is taken, whatever the dial.
    Assert::IsFalse(proofs.AnswererOf(introduced, key, proofOf(node)).has_value());
    proofs.SetIntroducing(true);
    // Asking, a dial for a device or for a machine takes no stranger, and the answerer is not pinned by it.
    Assert::IsFalse(proofs.AnswererOf(asDevice, key, proofOf(node)).has_value());
    Assert::IsFalse(proofs.AnswererOf(asMachine, key, proofOf(node)).has_value());
    Assert::IsFalse(proofs.OwnerOf(Session::HandshakeRole::Answerer, key, proofOf(node)).has_value());
    Assert::IsFalse(proofs.IntroducedKeys().has_value());
    // A device of yours that answers its own dial is that device, and is refused on the dial of the introduction.
    Assert::IsTrue(proofs.AnswererOf(asDevice, key, edgeProof) == asDevice);
    Assert::IsFalse(proofs.AnswererOf(introduced, key, edgeProof).has_value());
    Assert::IsTrue(proofs.IntroductionRefusal() == BrokerCore::SessionProofs::NodeRefusal::OfTheLog);
    Assert::IsFalse(proofs.IntroducedKeys().has_value());
    // A proof for another session key shows nothing.
    Crypto::SessionPublicKey elsewhere = key;
    elsewhere[0] ^= 1u;
    Assert::IsFalse(proofs.AnswererOf(introduced, elsewhere, proofOf(node)).has_value());
    Assert::IsFalse(proofs.IntroducedKeys().has_value());
    // The first that answers the one dial is taken and pinned, with no name of its own.
    Assert::IsTrue(proofs.AnswererOf(introduced, key, proofOf(node)) == introduced);
    Assert::IsTrue(proofs.IntroducedKeys() == node.Name());
    Assert::IsTrue(proofs.StillStands(introduced, proofOf(node)));
    Assert::IsTrue(proofs.AnswererOf(introduced, key, proofOf(node)) == introduced);
    // Anyone else there afterwards is nobody, and it is said.
    Assert::IsFalse(proofs.AnswererOf(introduced, key, proofOf(other)).has_value());
    Assert::IsTrue(proofs.IntroductionRefusal() == BrokerCore::SessionProofs::NodeRefusal::Another);
    Assert::IsFalse(proofs.StillStands(introduced, proofOf(other)));
    // A node that is in the book already is a machine on its own dial and the introduced peer on the other.
    proofs.SetIntroducing(true);
    proofs.SetMachines(std::vector{node.Group()});
    Assert::IsTrue(proofs.AnswererOf(asMachine, key, proofOf(node)) == asMachine);
    Assert::IsTrue(proofs.AnswererOf(introduced, key, proofOf(node)) == introduced);
    // When the asking ends, so does the session.
    proofs.SetIntroducing(false);
    Assert::IsFalse(proofs.StillStands(introduced, proofOf(node)));
    Assert::IsFalse(proofs.AnswererOf(introduced, key, proofOf(node)).has_value());
  }
};

} // namespace Neuron::BrokerCoreTests
