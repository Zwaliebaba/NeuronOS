// Encoding/WorkingKeyCertificate.cpp
#include "pch.h"
#include "Encoding/WorkingKeyCertificate.h"
#include "Encoding/SharedLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WorkingKeyCertificate>& _certificate) noexcept
{
  DescribeName(_archive, _certificate.device);
  DescribeLogPosition(_archive, _certificate.position, _certificate.device);
  Describe(_archive, _certificate.workingKeys);
  DescribeLifetime(_archive, _certificate.issuedAtNanoseconds, _certificate.expiresAtNanoseconds);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteWorkingKeyCertificate(const WorkingKeyCertificate& _certificate) noexcept
{
  return WriteRecord(_certificate, WORKING_KEY_CERTIFICATE_VERSION, WORKING_KEY_CERTIFICATE_BYTES_MAX);
}

std::expected<WorkingKeyCertificate, EncodingFault> ReadWorkingKeyCertificate(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<WorkingKeyCertificate>(_bytes, WORKING_KEY_CERTIFICATE_VERSION, WORKING_KEY_CERTIFICATE_BYTES_MAX);
}

} // namespace Neuron::Encoding
