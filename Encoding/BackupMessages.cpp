// Encoding/BackupMessages.cpp
#include "pch.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/BackupLayouts.h"
#include "Encoding/KeyEvent.h"

namespace Neuron::Encoding
{

// A node's message travels between machines as a PeerBackup.
static_assert(RECOVERY_ROOT_KEYS_MAX == ROOT_KEYS_MAX);
static_assert(BACKUP_MESSAGE_BYTES_MAX == PEER_BACKUP_BYTES_MAX && PEER_BACKUP_BYTES_MAX + 64 <= PEER_MESSAGE_BYTES_MAX);

Crypto::HashKind HashKindOf(NodeItemKind _kind) noexcept
{
  switch (_kind)
  {
  case NodeItemKind::Chunk:
    return Crypto::HashKind::Chunk;
  case NodeItemKind::Manifest:
    return Crypto::HashKind::Manifest;
  case NodeItemKind::Component:
    return Crypto::HashKind::Component;
  case NodeItemKind::EpochRecord:
    return Crypto::HashKind::EpochRecord;
  case NodeItemKind::KeyGrant:
    return Crypto::HashKind::KeyGrant;
  case NodeItemKind::Record:
    return Crypto::HashKind::BackupRecord;
  case NodeItemKind::Change:
    return Crypto::HashKind::Change;
  case NodeItemKind::RecoveryKeyLocks:
    return Crypto::HashKind::RecoveryKeyLocks;
  case NodeItemKind::Head:
    break;
  }
  return Crypto::HashKind::BackupHead;
}

Crypto::Hash256 NameOfNodeItem(NodeItemKind _kind, std::span<const std::uint8_t> _item) noexcept
{
  return Crypto::HashOf(HashKindOf(_kind), _item);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeRequest>& _request) noexcept
{
  DescribeChoice(_archive, _request);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<NodeAnswer>& _answer) noexcept
{
  DescribeChoice(_archive, _answer);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupPermit>& _permit) noexcept
{
  DescribeName(_archive, _permit.identity);
  DescribeName(_archive, _permit.node);
  DescribeName(_archive, _permit.reader);
  DescribeLifetime(_archive, _permit.issuedAtNanoseconds, _permit.expiresAtNanoseconds);
  _archive.Require(_permit.expiresAtNanoseconds - _permit.issuedAtNanoseconds <= BACKUP_PERMIT_NANOSECONDS_MAX,
                   EncodingFault::TimeOutOfRange);
  _archive.Optional(_permit.fallbackKey, [&_archive](auto& _key) { Describe(_archive, _key); });
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeRequest(const NodeRequest& _request) noexcept
{
  return WriteRecord(_request, BACKUP_MESSAGE_VERSION, BACKUP_MESSAGE_BYTES_MAX);
}

std::expected<NodeRequest, EncodingFault> ReadNodeRequest(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<NodeRequest>(_bytes, BACKUP_MESSAGE_VERSION, BACKUP_MESSAGE_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNodeAnswer(const NodeAnswer& _answer) noexcept
{
  return WriteRecord(_answer, BACKUP_MESSAGE_VERSION, BACKUP_MESSAGE_BYTES_MAX);
}

std::expected<NodeAnswer, EncodingFault> ReadNodeAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<NodeAnswer>(_bytes, BACKUP_MESSAGE_VERSION, BACKUP_MESSAGE_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupPermit(const BackupPermit& _permit) noexcept
{
  return WriteRecord(_permit, BACKUP_PERMIT_VERSION, BACKUP_PERMIT_BYTES_MAX);
}

std::expected<BackupPermit, EncodingFault> ReadBackupPermit(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupPermit>(_bytes, BACKUP_PERMIT_VERSION, BACKUP_PERMIT_BYTES_MAX);
}

Crypto::Hash256 NameOfBackupPermit(std::span<const std::uint8_t> _permit) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::BackupPermit, _permit);
}

} // namespace Neuron::Encoding
