// Encoding/BackupRecords.cpp
#include "pch.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/BackupRecordLayouts.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupRecord>& _record) noexcept
{
  DescribeChoice(_archive, _record);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupHead>& _head) noexcept
{
  DescribeName(_archive, _head.device);
  _archive.U64(_head.generation);
  _archive.Require(_head.generation != 0, EncodingFault::SizeOutOfRange);
  Describe(_archive, _head.entry);
  // What a head names is the manifest of a backup, whatever its writer says: a head over another kind of link is none.
  _archive.Require(_head.entry.kind == LinkKind::BackupManifest, EncodingFault::BadLink);
  DescribeRecordBytes(_archive, _head.signatures, SIGNATURE_RECORD_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRecord(const BackupRecord& _record) noexcept
{
  return WriteRecord(_record, BACKUP_RECORD_VERSION, BACKUP_RECORD_BYTES_MAX);
}

std::expected<BackupRecord, EncodingFault> ReadBackupRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupRecord>(_bytes, BACKUP_RECORD_VERSION, BACKUP_RECORD_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupHead(const BackupHead& _head) noexcept
{
  return WriteRecord(_head, BACKUP_HEAD_VERSION, BACKUP_HEAD_BYTES_MAX);
}

std::expected<BackupHead, EncodingFault> ReadBackupHead(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupHead>(_bytes, BACKUP_HEAD_VERSION, BACKUP_HEAD_BYTES_MAX);
}

} // namespace Neuron::Encoding
