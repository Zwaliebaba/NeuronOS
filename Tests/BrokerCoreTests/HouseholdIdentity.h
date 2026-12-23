// Tests/BrokerCoreTests/HouseholdIdentity.h
//
// The proof that a device of the household shows in a session, made here and not by the broker, so that a test can make a
// wrong one (ADR-074).
#pragma once

#include "Crypto/HashKind.h"
#include "Crypto/X25519.h"
#include "Encoding/SessionCertificate.h"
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
  HouseholdIdentity(const Household& _household, std::size_t _device)
  {
    const Household::Device& device = _household.devices[_device];
    Crypto::SessionPublicKey publicKey{};
    auto key = Drawn(static_cast<std::uint8_t>(60 + _device), publicKey);
    key->proof = *Encoding::WriteSessionProof(SessionProofOf(device, SessionCertificateOf(device, publicKey), device.workingKey));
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
