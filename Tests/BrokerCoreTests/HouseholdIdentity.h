// Tests/BrokerCoreTests/HouseholdIdentity.h
//
// The proof that a device of the household shows in a session, made here and not by the broker, so that a test can make a
// wrong one (ADR-074).
#pragma once

#include "Crypto/HashKind.h"
#include "Crypto/X25519.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Session/PeerName.h"
#include "Session/SessionIdentity.h"
#include "Tests/BrokerCoreTests/Household.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <utility>

namespace Neuron::BrokerCoreTests
{

/// What a session certificate says of `_device`, for a test to change.
[[nodiscard]] inline Encoding::SessionCertificate SessionCertificateOf(const Household::Device& _device,
                                                                       const Crypto::SessionPublicKey& _sessionKey)
{
  return {.signer = _device.Signer(),
          .sessionKey = _sessionKey,
          .issuedAtNanoseconds = WALL_START - HOUR,
          .expiresAtNanoseconds = WALL_START + DAY};
}

[[nodiscard]] inline Encoding::SessionProof SessionProofOf(const Household::Device& _device,
                                                           const Encoding::SessionCertificate& _certificate, const TestKey& _signedBy)
{
  Bytes item = *Encoding::WriteSessionCertificate(_certificate);
  Bytes signatures = _signedBy.Sign(Crypto::HashOf(Crypto::HashKind::SessionCertificate, item));
  return {.machineKeys = _device.deviceKey.Group(),
          .workingKeyCertificate = _device.certificate.item,
          .workingKeySignatures = _device.certificate.signatures,
          .sessionCertificate = std::move(item),
          .sessionSignatures = std::move(signatures)};
}

/// The proof of a device that is locked (ADR-144), for a test to change before it is signed: the working key signs for a
/// standing key, and that one for the session key.
struct LockedProofParts
{
  Encoding::StandingCertificate standing;
  Encoding::LockedSessionCertificate session;
};

/// The standing key that the tests give a device.
[[nodiscard]] inline TestKey StandingKeyOf(const Household::Device& _device)
{
  return _device.deviceKey.Beside(100); // device keys are numbered from 10, working keys from 20
}

[[nodiscard]] inline LockedProofParts LockedPartsOf(const Household::Device& _device, const Crypto::SessionPublicKey& _sessionKey)
{
  return {.standing = {.signer = _device.Signer(),
                       .standingKeys = StandingKeyOf(_device).Group(),
                       .issuedAtNanoseconds = WALL_START - HOUR,
                       .expiresAtNanoseconds = WALL_START + 29 * DAY},
          .session = {.device = _device.name,
                      .standingCertificate = {}, // filled in when the proof is made, unless the test has
                      .sessionKey = _sessionKey,
                      .issuedAtNanoseconds = WALL_START - HOUR,
                      .expiresAtNanoseconds = WALL_START + DAY}};
}

[[nodiscard]] inline Encoding::LockedSessionProof LockedProofOf(const Household::Device& _device, LockedProofParts _parts,
                                                                const TestKey& _standingSignedBy, const TestKey& _sessionSignedBy)
{
  Bytes standing = *Encoding::WriteStandingCertificate(_parts.standing);
  if (_parts.session.standingCertificate == Hash256{})
  {
    _parts.session.standingCertificate = Crypto::HashOf(Crypto::HashKind::StandingCertificate, standing);
  }
  Bytes session = *Encoding::WriteLockedSessionCertificate(_parts.session);
  Bytes standingSignatures = _standingSignedBy.Sign(Crypto::HashOf(Crypto::HashKind::StandingCertificate, standing));
  Bytes sessionSignatures = _sessionSignedBy.Sign(Crypto::HashOf(Crypto::HashKind::LockedSessionCertificate, session));
  return {.machineKeys = _device.deviceKey.Group(),
          .workingKeyCertificate = _device.certificate.item,
          .workingKeySignatures = _device.certificate.signatures,
          .standingCertificate = std::move(standing),
          .standingSignatures = std::move(standingSignatures),
          .sessionCertificate = std::move(session),
          .sessionSignatures = std::move(sessionSignatures)};
}

[[nodiscard]] inline Encoding::LockedSessionProof LockedProofOf(const Household::Device& _device,
                                                                const Crypto::SessionPublicKey& _sessionKey)
{
  return LockedProofOf(_device, LockedPartsOf(_device, _sessionKey), _device.workingKey, StandingKeyOf(_device));
}

/// What the certificate of a machine that is no device says, for a test to change.
[[nodiscard]] inline Encoding::MachineSessionCertificate MachineCertificateOf(const TestKey& _machine,
                                                                              const Crypto::SessionPublicKey& _sessionKey)
{
  return {.machine = _machine.Name(),
          .sessionKey = _sessionKey,
          .issuedAtNanoseconds = WALL_START - HOUR,
          .expiresAtNanoseconds = WALL_START + DAY};
}

[[nodiscard]] inline Encoding::SessionProof MachineProofOf(const TestKey& _machine, const Encoding::MachineSessionCertificate& _certificate,
                                                           const TestKey& _signedBy)
{
  Bytes item = *Encoding::WriteMachineSessionCertificate(_certificate);
  Bytes signatures = _signedBy.Sign(Crypto::HashOf(Crypto::HashKind::MachineSessionCertificate, item));
  return {.machineKeys = _machine.Group(),
          .workingKeyCertificate = {},
          .workingKeySignatures = {},
          .sessionCertificate = std::move(item),
          .sessionSignatures = std::move(signatures)};
}

/// The machine that a test plays: a device of the household, or a machine that has a key and is nobody's device. It
/// believes whatever it is told of the other end.
class HouseholdIdentity final : public Session::SessionIdentity
{
public:
  HouseholdIdentity(const Household& _household, std::size_t _device, bool _isLocked = false)
  {
    const Household::Device& device = _household.devices[_device];
    Crypto::SessionPublicKey publicKey{};
    auto key = Drawn(static_cast<std::uint8_t>((_isLocked ? 80 : 60) + _device), publicKey);
    key->proof = _isLocked
                   ? *Encoding::WriteLockedSessionProof(LockedProofOf(device, publicKey))
                   : *Encoding::WriteSessionProof(SessionProofOf(device, SessionCertificateOf(device, publicKey), device.workingKey));
    m_key = std::move(key);
  }
  explicit HouseholdIdentity(const TestKey& _machine)
  {
    Crypto::SessionPublicKey publicKey{};
    auto key = Drawn(59, publicKey);
    key->proof = *Encoding::WriteSessionProof(MachineProofOf(_machine, MachineCertificateOf(_machine, publicKey), _machine));
    m_key = std::move(key);
  }

  [[nodiscard]] std::shared_ptr<const Session::OwnSessionKey> OwnKey() noexcept override
  {
    return m_key;
  }

  [[nodiscard]] std::optional<Session::PeerName> OwnerOf(Session::HandshakeRole /*_role*/, const Crypto::SessionPublicKey& /*_sessionKey*/,
                                                         std::span<const std::uint8_t> _proof) noexcept override
  {
    if (const auto locked = Encoding::ReadLockedSessionProof(_proof))
    {
      const auto shown = Encoding::ReadLockedSessionCertificate(locked->sessionCertificate);
      return shown ? std::optional(Session::PeerName{.kind = Session::PeerKind::Locked, .name = shown->device}) : std::nullopt;
    }
    const auto proof = Encoding::ReadSessionProof(_proof);
    if (proof && proof->workingKeyCertificate.empty())
    {
      const auto machine = Encoding::ReadMachineSessionCertificate(proof->sessionCertificate);
      return machine ? std::optional(Session::PeerName{.kind = Session::PeerKind::Machine, .name = machine->machine}) : std::nullopt;
    }
    const auto certificate = proof ? Encoding::ReadSessionCertificate(proof->sessionCertificate) : std::unexpected(proof.error());
    return certificate ? std::optional(Session::PeerName{.kind = Session::PeerKind::Device, .name = certificate->signer.device})
                       : std::nullopt;
  }

  [[nodiscard]] bool StillStands(const Session::PeerName& /*_peer*/, std::span<const std::uint8_t> /*_proof*/) noexcept override
  {
    return true;
  }

private:
  [[nodiscard]] static std::shared_ptr<Session::OwnSessionKey> Drawn(std::uint8_t _fill, Crypto::SessionPublicKey& _outPublicKey)
  {
    auto key = std::make_shared<Session::OwnSessionKey>();
    std::ranges::fill(key->privateKey.Fill(), _fill);
    Crypto::X25519PublicKey(key->privateKey.View(), _outPublicKey);
    return key;
  }

  std::shared_ptr<const Session::OwnSessionKey> m_key;
};

} // namespace Neuron::BrokerCoreTests
