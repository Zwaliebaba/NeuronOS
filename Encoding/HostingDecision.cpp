// Encoding/HostingDecision.cpp
#include "pch.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HostingDecision>& _decision) noexcept
{
  DescribeName(_archive, _decision.object);
  DescribeName(_archive, _decision.host);
  DescribeName(_archive, _decision.task);
  Describe(_archive, _decision.signer);
  DescribeLogPosition(_archive, _decision.position, _decision.signer.device);
  DescribeLifetime(_archive, _decision.issuedAtNanoseconds, _decision.expiresAtNanoseconds);
  DescribeNames(_archive, _decision.after, 0, GIVEN_AFTER_MAX);
  _archive.Optional(_decision.approval, [&_archive](auto& _approval) { DescribeName(_archive, _approval); });
  _archive.Optional(_decision.renewalOf, [&_archive](auto& _first) { DescribeName(_archive, _first); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteHostingDecision(const HostingDecision& _decision) noexcept
{
  return WriteRecord(_decision, HOSTING_DECISION_VERSION, HOSTING_DECISION_BYTES_MAX);
}

std::expected<HostingDecision, EncodingFault> ReadHostingDecision(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<HostingDecision>(_bytes, HOSTING_DECISION_VERSION, HOSTING_DECISION_BYTES_MAX);
}

} // namespace Neuron::Encoding
