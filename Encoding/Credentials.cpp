// Encoding/Credentials.cpp
#include "pch.h"
#include "Encoding/Credentials.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Approval.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/SharedLayouts.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/Token.h"
#include "Encoding/WorkingKeyCertificate.h"

namespace Neuron::Encoding
{

namespace
{

[[nodiscard]] Crypto::HashKind HashKindOf(CredentialKind _kind) noexcept
{
  switch (_kind)
  {
  case CredentialKind::Token:
    return Crypto::HashKind::Token;
  case CredentialKind::HostingDecision:
    return Crypto::HashKind::HostingDecision;
  case CredentialKind::Approval:
    return Crypto::HashKind::Approval;
  case CredentialKind::Withdrawal:
    return Crypto::HashKind::Withdrawal;
  case CredentialKind::TaskRegions:
    return Crypto::HashKind::TaskRegions;
  case CredentialKind::AgentDelegation:
    return Crypto::HashKind::AgentDelegation;
  case CredentialKind::WorkingKeyCertificate:
    break;
  }
  return Crypto::HashKind::WorkingKeyCertificate;
}

[[nodiscard]] std::size_t ItemBytesMax(CredentialKind _kind) noexcept
{
  switch (_kind)
  {
  case CredentialKind::Token:
    return TOKEN_BYTES_MAX;
  case CredentialKind::HostingDecision:
    return HOSTING_DECISION_BYTES_MAX;
  case CredentialKind::Approval:
    return APPROVAL_BYTES_MAX;
  case CredentialKind::Withdrawal:
    return WITHDRAWAL_BYTES_MAX;
  case CredentialKind::TaskRegions:
    return TASK_REGIONS_BYTES_MAX;
  case CredentialKind::AgentDelegation:
    return AGENT_DELEGATION_BYTES_MAX;
  case CredentialKind::WorkingKeyCertificate:
    break;
  }
  return WORKING_KEY_CERTIFICATE_BYTES_MAX;
}

} // namespace

Crypto::Hash256 NameOf(const Credential& _credential) noexcept
{
  return Crypto::HashOf(HashKindOf(_credential.kind), _credential.item);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Credentials>& _credentials) noexcept
{
  Crypto::Hash256 previous{};
  _archive.List(_credentials.items, 0, CREDENTIALS_MAX,
                [&_archive, &previous](auto& _credential)
                {
                  DescribeCredentialKind(_archive, _credential.kind);
                  _archive.Bytes(_credential.item, 1, ItemBytesMax(_credential.kind));
                  _archive.Bytes(_credential.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
                  const Crypto::Hash256 name = NameOf(_credential);
                  _archive.Require(previous < name, EncodingFault::NotInOrder);
                  previous = name;
                });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteCredentials(const Credentials& _credentials) noexcept
{
  return WriteRecord(_credentials, CREDENTIALS_VERSION, CREDENTIALS_BYTES_MAX);
}

std::expected<Credentials, EncodingFault> ReadCredentials(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<Credentials>(_bytes, CREDENTIALS_VERSION, CREDENTIALS_BYTES_MAX);
}

} // namespace Neuron::Encoding
