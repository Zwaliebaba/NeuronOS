// Encoding/SessionCertificate.cpp
#include "pch.h"
#include "Encoding/SessionCertificate.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SessionCertificate>& _certificate) noexcept
{
  Describe(_archive, _certificate.signer);
  DescribeName(_archive, _certificate.sessionKey);
  DescribeLifetime(_archive, _certificate.issuedAtNanoseconds, _certificate.expiresAtNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SessionProof>& _proof) noexcept
{
  _archive.Bytes(_proof.workingKeyCertificate, 1, SESSION_PROOF_BYTES_MAX);
  _archive.Bytes(_proof.workingKeySignatures, 1, SESSION_PROOF_BYTES_MAX);
  _archive.Bytes(_proof.sessionCertificate, 1, SESSION_CERTIFICATE_BYTES_MAX);
  _archive.Bytes(_proof.sessionSignatures, 1, SESSION_PROOF_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SessionIntroduction>& _introduction) noexcept
{
  _archive.U64(_introduction.starterId);
  _archive.U64(_introduction.answererId);
  _archive.Require(_introduction.starterId != 0 && _introduction.answererId != 0, EncodingFault::NameMissing);
  _archive.Bytes(_introduction.proof, 1, SESSION_PROOF_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionCertificate(const SessionCertificate& _certificate) noexcept
{
  return WriteRecord(_certificate, SESSION_CERTIFICATE_VERSION, SESSION_CERTIFICATE_BYTES_MAX);
}

std::expected<SessionCertificate, EncodingFault> ReadSessionCertificate(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<SessionCertificate>(_bytes, SESSION_CERTIFICATE_VERSION, SESSION_CERTIFICATE_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionProof(const SessionProof& _proof) noexcept
{
  return WriteRecord(_proof, SESSION_PROOF_VERSION, SESSION_PROOF_BYTES_MAX);
}

std::expected<SessionProof, EncodingFault> ReadSessionProof(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<SessionProof>(_bytes, SESSION_PROOF_VERSION, SESSION_PROOF_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSessionIntroduction(const SessionIntroduction& _introduction) noexcept
{
  return WriteRecord(_introduction, SESSION_INTRODUCTION_VERSION, SESSION_INTRODUCTION_BYTES_MAX);
}

std::expected<SessionIntroduction, EncodingFault> ReadSessionIntroduction(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<SessionIntroduction>(_bytes, SESSION_INTRODUCTION_VERSION, SESSION_INTRODUCTION_BYTES_MAX);
}

} // namespace Neuron::Encoding
