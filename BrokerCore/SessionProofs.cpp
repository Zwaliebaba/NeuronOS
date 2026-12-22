// BrokerCore/SessionProofs.cpp
#include "pch.h"
#include "BrokerCore/SessionProofs.h"
#include "BrokerCore/SignatureCheck.h"
#include "Crypto/HashKind.h"
#include "Crypto/X25519.h"
#include "Encoding/Credentials.h"
#include "Encoding/Keys.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <utility>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

/// The signature over `_name` in a record that holds that one and no other.
[[nodiscard]] std::optional<Encoding::GroupSignature> OnlySignature(std::span<const std::uint8_t> _record,
                                                                    const Crypto::Hash256& _name) noexcept
{
  auto record = Encoding::ReadSignatureRecord(_record);
  if (!record || record->subject != _name || record->groups.size() != 1)
  {
    return std::nullopt;
  }
  return std::move(record->groups[0]);
}

} // namespace

SessionProofs::SessionProofs(Platform::Port& _port, const LocalIdentity& _identity) noexcept
  : m_port(_port),
    m_identity(_identity)
{
}

std::shared_ptr<const Session::OwnSessionKey> SessionProofs::OwnKey() noexcept
{
  // A day by either clock. The wall clock may stand still at the time floor. It may also have been wrong when the key was
  // drawn and be right now, and nobody takes a certificate with the wrong time.
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  const std::uint64_t wallNow = m_identity.clock.NowNanoseconds();
  if (m_key == nullptr || now - m_madeNanoseconds >= SESSION_KEY_NANOSECONDS || wallNow < m_issuedAtNanoseconds ||
      wallNow - m_issuedAtNanoseconds >= SESSION_KEY_NANOSECONDS)
  {
    m_key = MakeKey(wallNow);
    m_madeNanoseconds = now;
    m_issuedAtNanoseconds = wallNow;
  }
  return m_key;
}

std::shared_ptr<const Session::OwnSessionKey> SessionProofs::MakeKey(std::uint64_t _issuedAtNanoseconds) const noexcept
{
  const Signer& signer = *m_identity.signer;
  // The certificate with its signatures, as it came from the store.
  const auto held = m_identity.credentials.Collect(signer.Name().certificate, {});
  auto key = std::make_shared<Session::OwnSessionKey>();
  if (!held || held->items.size() != 1 || !m_port.FillRandom(key->privateKey.Fill()))
  {
    return nullptr;
  }
  Encoding::SessionCertificate certificate{.signer = signer.Name(),
                                           .sessionKey = {},
                                           .issuedAtNanoseconds = _issuedAtNanoseconds,
                                           .expiresAtNanoseconds = _issuedAtNanoseconds + SESSION_CERTIFICATE_NANOSECONDS};
  Crypto::X25519PublicKey(key->privateKey.View(), certificate.sessionKey);
  auto item = Encoding::WriteSessionCertificate(certificate);
  if (!item)
  {
    return nullptr;
  }
  std::vector<std::uint8_t> signatures = signer.Sign(Crypto::HashOf(Crypto::HashKind::SessionCertificate, *item));
  auto proof = Encoding::WriteSessionProof({.workingKeyCertificate = held->items[0].item,
                                            .workingKeySignatures = held->items[0].signatures,
                                            .sessionCertificate = *std::move(item),
                                            .sessionSignatures = std::move(signatures)});
  if (!proof)
  {
    return nullptr;
  }
  key->proof = *std::move(proof);
  return key;
}

bool SessionProofs::IsInForce(std::uint64_t _issuedAtNanoseconds, std::uint64_t _expiresAtNanoseconds) const noexcept
{
  return !m_identity.clock.IsTooFarAhead(_issuedAtNanoseconds) && !m_identity.clock.HasPassed(_expiresAtNanoseconds);
}

std::optional<Crypto::Hash256> SessionProofs::OwnerOf(const Crypto::SessionPublicKey& _sessionKey,
                                                      std::span<const std::uint8_t> _proof) noexcept
{
  const KeyLog& log = m_identity.log;
  const auto proof = Encoding::ReadSessionProof(_proof);
  if (!proof)
  {
    return std::nullopt;
  }

  // Each of the two is read once it is known who signed it, and not before. First the working key's certificate, which one
  // of the devices in the log has to have signed.
  const Crypto::Hash256 certificateName = Crypto::HashOf(Crypto::HashKind::WorkingKeyCertificate, proof->workingKeyCertificate);
  const auto deviceSignature = OnlySignature(proof->workingKeySignatures, certificateName);
  if (!deviceSignature)
  {
    return std::nullopt;
  }
  const Encoding::KeyGroup* deviceKeys = log.FindDeviceKeys(deviceSignature->keyGroup);
  if (deviceKeys == nullptr || CheckGroup(*deviceKeys, certificateName, *deviceSignature) != SignatureVerdict::Holds)
  {
    return std::nullopt;
  }
  const auto certificate = Encoding::ReadWorkingKeyCertificate(proof->workingKeyCertificate);
  const Encoding::AddDevice* device = certificate ? log.FindDevice(certificate->device) : nullptr;
  if (device == nullptr || device->signingKeys != *deviceKeys || !IsKeyAccepted(*certificate) ||
      !IsInForce(certificate->issuedAtNanoseconds, certificate->expiresAtNanoseconds))
  {
    return std::nullopt;
  }

  // Then the session's, which that working key has to have signed.
  const Crypto::Hash256 sessionName = Crypto::HashOf(Crypto::HashKind::SessionCertificate, proof->sessionCertificate);
  const auto workingSignature = OnlySignature(proof->sessionSignatures, sessionName);
  if (!workingSignature || workingSignature->keyGroup != Encoding::NameOf(certificate->workingKeys) ||
      CheckGroup(certificate->workingKeys, sessionName, *workingSignature) != SignatureVerdict::Holds)
  {
    return std::nullopt;
  }
  const auto session = Encoding::ReadSessionCertificate(proof->sessionCertificate);
  if (!session || session->sessionKey != _sessionKey ||
      session->signer != Encoding::SigningDevice{.device = certificate->device, .certificate = certificateName} ||
      session->expiresAtNanoseconds - session->issuedAtNanoseconds > SESSION_CERTIFICATE_NANOSECONDS ||
      !IsInForce(session->issuedAtNanoseconds, session->expiresAtNanoseconds))
  {
    return std::nullopt;
  }
  return certificate->device;
}

bool SessionProofs::StillStands(const Crypto::Hash256& _device, std::span<const std::uint8_t> _proof) noexcept
{
  const auto proof = Encoding::ReadSessionProof(_proof);
  if (!proof)
  {
    return false;
  }
  const auto certificate = Encoding::ReadWorkingKeyCertificate(proof->workingKeyCertificate);
  return certificate && certificate->device == _device && IsKeyAccepted(*certificate);
}

bool SessionProofs::IsKeyAccepted(const Encoding::WorkingKeyCertificate& _certificate) const noexcept
{
  const KeyLog& log = m_identity.log;
  return log.AreAlgorithmsAccepted(_certificate.workingKeys) && log.IsAccepted(_certificate.device) &&
         log.IsCertifiedAfterLifts(_certificate.device, _certificate.position);
}

} // namespace Neuron::BrokerCore
