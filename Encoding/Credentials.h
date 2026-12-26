// Encoding/Credentials.h
//
// What a call between machines names by hash and its receiver may not have yet: certificates, tokens, hosting
// decisions, approvals, withdrawals and agent delegations, each with the signatures over it. A sender leaves out what it knows the
// receiver holds, so that a chain of delegations does not travel with every call.
//
// The items are bytes here, and each is read by its own reader. This record is not signed and proves nothing: every
// item in it is.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t CREDENTIALS_VERSION = 1;
inline constexpr std::size_t CREDENTIALS_BYTES_MAX = std::size_t{4} * 1024 * 1024;
inline constexpr std::size_t CREDENTIALS_MAX = 64;

enum class CredentialKind : std::uint8_t
{
  WorkingKeyCertificate = 1,
  Token = 2,
  HostingDecision = 3,
  Approval = 4,        // signed by a root key and by the deciding device: two groups
  Withdrawal = 5,      // ends the approvals, the hosting decisions or the agent it is about
  AgentDelegation = 9, // what an agent may do for a task (ADR-090)
  TaskRegions = 10     // limits a task to regions (Encoding/TaskRegions.h)
};

/// The numbers between the two groups of kinds belong to other records, or to none yet, so the last number says too little.
[[nodiscard]] constexpr bool IsCredentialKind(CredentialKind _kind) noexcept
{
  return (_kind >= CredentialKind::WorkingKeyCertificate && _kind <= CredentialKind::Withdrawal) ||
         _kind == CredentialKind::AgentDelegation || _kind == CredentialKind::TaskRegions;
}

struct Credential
{
  CredentialKind kind = CredentialKind::WorkingKeyCertificate;
  std::vector<std::uint8_t> item;       // the record itself
  std::vector<std::uint8_t> signatures; // the SignatureRecord over it

  bool operator==(const Credential&) const = default;
};

struct Credentials
{
  std::vector<Credential> items; // in ascending order of their names, each once

  bool operator==(const Credentials&) const = default;
};

/// The hash an item is named and signed by.
[[nodiscard]] Crypto::Hash256 NameOf(const Credential& _credential) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteCredentials(const Credentials& _credentials) noexcept;
[[nodiscard]] std::expected<Credentials, EncodingFault> ReadCredentials(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
