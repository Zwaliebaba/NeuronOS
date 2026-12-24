// Encoding/AgentDelegation.h
//
// What an agent may do for the task it works for (Design/Workspace.md, "Agents"; ADR-090). An agent is an object of
// AGENT_OBJECT_TYPE whose owning task is its task. It holds no key: a device the delegation names signs for it, and cites
// the delegation where it would cite a token. The device that decides the task signs one, and renews it with the same
// scope. It is named by HashOf(HashKind::AgentDelegation, its bytes).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t AGENT_DELEGATION_VERSION = 1;
inline constexpr std::size_t AGENT_DELEGATION_BYTES_MAX = std::size_t{32} * 1024; // no more than a store takes for any credential

/// The type of an object that is an agent. It has no content, and nothing is ever written to it.
inline constexpr std::uint32_t AGENT_OBJECT_TYPE = 15;

inline constexpr std::size_t AGENT_DEVICES_MAX = 16;
inline constexpr std::size_t AGENT_GRANTS_MAX = 256;

/// One object of the task, and what the agent may do with it.
struct AgentGrant
{
  Crypto::Hash256 object{};
  std::uint32_t rights = 0; // RIGHT_READ, RIGHT_WRITE and RIGHT_INVOKE (Encoding/Token.h)

  bool operator==(const AgentGrant&) const = default;
};

/// What an agent may spend, which is counted and shown and not enforced. Zero is nothing, and not "no limit".
struct AgentBudget
{
  std::uint64_t costMicrocentsMax = 0;
  std::uint64_t callsMax = 0;

  bool operator==(const AgentBudget&) const = default;
};

/// What you chose for an agent. It is the same in every delegation to it.
struct AgentScope
{
  std::vector<Crypto::Hash256> runsOn; // the devices that may act for it, in ascending order
  std::vector<AgentGrant> grants;      // in ascending order of the objects, each once
  AgentBudget budget;
  std::uint64_t untilNanoseconds = 0; // when it ends, however often it is renewed

  bool operator==(const AgentScope&) const = default;
};

struct AgentDelegation
{
  Crypto::Hash256 agent{};
  Crypto::Hash256 task{};
  AgentScope scope;
  SigningDevice signer; // the device that decides the task
  LogPosition position;
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0; // no later than the scope's end
  GivenAfter after;

  bool operator==(const AgentDelegation&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAgentDelegation(const AgentDelegation& _delegation) noexcept;
[[nodiscard]] std::expected<AgentDelegation, EncodingFault> ReadAgentDelegation(std::span<const std::uint8_t> _bytes) noexcept;

/// What the scope lets its agent do with an object: rights, or none.
[[nodiscard]] std::uint32_t RightsOver(const AgentScope& _scope, const Crypto::Hash256& _object) noexcept;

} // namespace Neuron::Encoding
