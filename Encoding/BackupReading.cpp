// Encoding/BackupReading.cpp
#include "pch.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupLayouts.h"
#include "Encoding/BackupRecordLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<BackupSection>
{
  static constexpr BackupSection VALUE = BackupSection::End;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupCursor>& _cursor) noexcept
{
  _archive.Enumerated(_cursor.section);
  _archive.Hash(_cursor.name);
  _archive.U64(_cursor.index);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskBackupPart>& _asked) noexcept
{
  Describe(_archive, _asked.from);
  _archive.Require(_asked.from.section != BackupSection::End, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskBackupItem>& _asked) noexcept
{
  _archive.Enumerated(_asked.kind);
  DescribeName(_archive, _asked.name);
  _archive.U32(_asked.offsetBytes);
  _archive.Require(_asked.offsetBytes < ITEM_BYTES_MAX && _asked.offsetBytes % BACKUP_ITEM_PIECE_BYTES_MAX == 0,
                   EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<AskBackupHeld>& _asked) noexcept
{
  _archive.List(_asked.changes, 0, BACKUP_HELD_NAMES_MAX, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  _archive.List(_asked.records, 0, BACKUP_HELD_NAMES_MAX, [&_archive](auto& _name) { DescribeName(_archive, _name); });
  _archive.Require(!_asked.changes.empty() || !_asked.records.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupQuestion>& _question) noexcept
{
  DescribeChoice(_archive, _question);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupPart>& _part) noexcept
{
  _archive.List(_part.records, 0, BACKUP_PART_RECORDS_MAX,
                [&_archive](auto& _record) { DescribeRecordBytes(_archive, _record, BACKUP_RECORD_BYTES_MAX); });
  _archive.List(_part.items, 0, BACKUP_PART_ITEMS_MAX,
                [&_archive](auto& _item)
                {
                  _archive.Enumerated(_item.kind);
                  DescribeName(_archive, _item.name);
                });
  DescribeObjects(_archive, _part.objects);
  DescribeChainEnds(_archive, _part.chains);
  DescribeNames(_archive, _part.logFrontier, 0, BACKUP_FRONTIER_MAX);
  Describe(_archive, _part.next);
  _archive.Flag(_part.isLast);
  _archive.Require(_part.isLast == (_part.next.section == BackupSection::End), EncodingFault::Contradiction);
  _archive.Require(_part.isLast || _part.logFrontier.empty(), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupItemPiece>& _piece) noexcept
{
  _archive.U32(_piece.itemBytes);
  _archive.Require(_piece.itemBytes <= ITEM_BYTES_MAX, EncodingFault::SizeOutOfRange);
  _archive.Bytes(_piece.bytes, 0, BACKUP_ITEM_PIECE_BYTES_MAX);
  _archive.Require((_piece.itemBytes == 0) == _piece.bytes.empty() && _piece.bytes.size() <= _piece.itemBytes,
                   EncodingFault::SizeOutOfRange);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupHeld>& _held) noexcept
{
  _archive.U32(_held.missingCount);
  _archive.Require(_held.missingCount <= 2 * BACKUP_HELD_NAMES_MAX, EncodingFault::SizeOutOfRange);
  DescribeNames(_archive, _held.withoutContent, 0, BACKUP_HELD_NAMES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<BackupAnswer>& _answer) noexcept
{
  DescribeChoice(_archive, _answer);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupQuestion(const BackupQuestion& _question) noexcept
{
  return WriteRecord(_question, BACKUP_READING_VERSION, BACKUP_QUESTION_BYTES_MAX);
}

std::expected<BackupQuestion, EncodingFault> ReadBackupQuestion(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupQuestion>(_bytes, BACKUP_READING_VERSION, BACKUP_QUESTION_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupAnswer(const BackupAnswer& _answer) noexcept
{
  return WriteRecord(_answer, BACKUP_READING_VERSION, BACKUP_ANSWER_BYTES_MAX);
}

std::expected<BackupAnswer, EncodingFault> ReadBackupAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<BackupAnswer>(_bytes, BACKUP_READING_VERSION, BACKUP_ANSWER_BYTES_MAX);
}

} // namespace Neuron::Encoding
