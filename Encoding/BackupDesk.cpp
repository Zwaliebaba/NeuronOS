// Encoding/BackupDesk.cpp
#include "pch.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskServeMachine>& _asked) noexcept
{
  Describe(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskStopServing>& _asked) noexcept
{
  DescribeName(_archive, _asked.machine);
}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<AskServed>& /*_asked*/) noexcept {}

template <class Archive> void Describe(Archive& /*_archive*/, typename Archive::template Field<ServingChanged>& /*_changed*/) noexcept {}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedListed>& _listed) noexcept
{
  Describe(_archive, _listed.nodeKeys);
  Describe(_archive, _listed.served);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupResult>& _result) noexcept
{
  DescribeChoice(_archive, _result);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRequest(const BackupRequest& _request) noexcept
{
  return WriteRecord(_request, BACKUP_REQUEST_VERSION, BACKUP_REQUEST_BYTES_MAX);
}

std::expected<BackupRequest, EncodingFault> ReadBackupRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupRequest>(_bytes, BACKUP_REQUEST_VERSION, BACKUP_REQUEST_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupResult(const BackupResult& _result) noexcept
{
  return WriteRecord(_result, BACKUP_RESULT_VERSION, BACKUP_RESULT_BYTES_MAX);
}

std::expected<BackupResult, EncodingFault> ReadBackupResult(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupResult>(_bytes, BACKUP_RESULT_VERSION, BACKUP_RESULT_BYTES_MAX);
}

} // namespace Neuron::Encoding
