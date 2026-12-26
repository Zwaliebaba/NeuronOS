// Encoding/StandingCertificate.cpp
#include "pch.h"
#include "Encoding/StandingCertificate.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StandingCertificate>& _certificate) noexcept
{
  Describe(_archive, _certificate.signer);
  Describe(_archive, _certificate.standingKeys);
  DescribeLifetime(_archive, _certificate.issuedAtNanoseconds, _certificate.expiresAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LockedSessionCertificate>& _certificate) noexcept
{
  DescribeName(_archive, _certificate.device);
  DescribeName(_archive, _certificate.standingCertificate);
  DescribeName(_archive, _certificate.sessionKey);
  DescribeLifetime(_archive, _certificate.issuedAtNanoseconds, _certificate.expiresAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LockedSessionProof>& _proof) noexcept
{
  // Every link is there: a proof that lacks one shows nothing.
  Describe(_archive, _proof.machineKeys);
  _archive.Bytes(_proof.workingKeyCertificate, 1, SESSION_PROOF_BYTES_MAX);
  _archive.Bytes(_proof.workingKeySignatures, 1, SESSION_PROOF_BYTES_MAX);
  _archive.Bytes(_proof.standingCertificate, 1, STANDING_CERTIFICATE_BYTES_MAX);
  _archive.Bytes(_proof.standingSignatures, 1, SESSION_PROOF_BYTES_MAX);
  _archive.Bytes(_proof.sessionCertificate, 1, SESSION_CERTIFICATE_BYTES_MAX);
  _archive.Bytes(_proof.sessionSignatures, 1, SESSION_PROOF_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStandingCertificate(const StandingCertificate& _certificate) noexcept
{
  return WriteRecord(_certificate, STANDING_CERTIFICATE_VERSION, STANDING_CERTIFICATE_BYTES_MAX);
}

std::expected<StandingCertificate, EncodingFault> ReadStandingCertificate(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<StandingCertificate>(_bytes, STANDING_CERTIFICATE_VERSION, STANDING_CERTIFICATE_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLockedSessionCertificate(const LockedSessionCertificate& _certificate) noexcept
{
  return WriteRecord(_certificate, LOCKED_SESSION_CERTIFICATE_VERSION, SESSION_CERTIFICATE_BYTES_MAX);
}

std::expected<LockedSessionCertificate, EncodingFault> ReadLockedSessionCertificate(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<LockedSessionCertificate>(_bytes, LOCKED_SESSION_CERTIFICATE_VERSION, SESSION_CERTIFICATE_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLockedSessionProof(const LockedSessionProof& _proof) noexcept
{
  return WriteRecord(_proof, LOCKED_SESSION_PROOF_VERSION, SESSION_PROOF_BYTES_MAX);
}

std::expected<LockedSessionProof, EncodingFault> ReadLockedSessionProof(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<LockedSessionProof>(_bytes, LOCKED_SESSION_PROOF_VERSION, SESSION_PROOF_BYTES_MAX);
}

bool IsLockedSessionProof(std::span<const std::uint8_t> _bytes) noexcept
{
  return _bytes.size() >= 2 && _bytes[0] == static_cast<std::uint8_t>(LOCKED_SESSION_PROOF_VERSION & 0xFFu) &&
         _bytes[1] == static_cast<std::uint8_t>(std::uint32_t{LOCKED_SESSION_PROOF_VERSION} >> 8u);
}

} // namespace Neuron::Encoding
