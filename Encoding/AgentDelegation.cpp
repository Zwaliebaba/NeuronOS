// Encoding/AgentDelegation.cpp
#include "pch.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/AgentLayouts.h"
#include "Encoding/SharedLayouts.h"

#include <algorithm>

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AgentDelegation>& _delegation) noexcept
{
  DescribeName(_archive, _delegation.agent);
  DescribeName(_archive, _delegation.task);
  Describe(_archive, _delegation.scope);
  Describe(_archive, _delegation.signer);
  DescribeLogPosition(_archive, _delegation.position, _delegation.signer.device);
  DescribeLifetime(_archive, _delegation.issuedAtNanoseconds, _delegation.expiresAtNanoseconds);
  _archive.Require(_delegation.expiresAtNanoseconds <= _delegation.scope.untilNanoseconds, EncodingFault::TimeOutOfRange);
  DescribeNames(_archive, _delegation.after, 0, GIVEN_AFTER_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAgentDelegation(const AgentDelegation& _delegation) noexcept
{
  return WriteRecord(_delegation, AGENT_DELEGATION_VERSION, AGENT_DELEGATION_BYTES_MAX);
}

std::expected<AgentDelegation, EncodingFault> ReadAgentDelegation(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<AgentDelegation>(_bytes, AGENT_DELEGATION_VERSION, AGENT_DELEGATION_BYTES_MAX);
}

std::uint32_t RightsOver(const AgentScope& _scope, const Crypto::Hash256& _object) noexcept
{
  const auto found = std::ranges::lower_bound(_scope.grants, _object, {}, &AgentGrant::object);
  return found != _scope.grants.end() && found->object == _object ? found->rights : 0;
}

} // namespace Neuron::Encoding
