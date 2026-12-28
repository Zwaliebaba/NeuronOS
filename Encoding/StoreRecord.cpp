// Encoding/StoreRecord.cpp
#include "pch.h"
#include "Encoding/StoreRecord.h"
#include "Encoding/AgentDelegation.h"
#include "Encoding/Change.h"
#include "Encoding/Chunk.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/HostingDecision.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/Manifest.h"
#include "Encoding/ServiceLayouts.h"
#include "Encoding/TaskRegions.h"
#include "Encoding/WorkingKeyCertificate.h"

#include <algorithm>
#include <optional>
#include <tuple>
#include <utility>

namespace Neuron::Encoding
{

template <> struct LastNumber<ItemKind>
{
  static constexpr ItemKind VALUE = ItemKind::KeyGrant;
};

template <> struct LastNumber<VersionNoteKind>
{
  static constexpr VersionNoteKind VALUE = VersionNoteKind::WrittenHere;
};

template <> struct LastNumber<KeepingService>
{
  static constexpr KeepingService VALUE = KeepingService::Runtime;
};

namespace
{

/// The largest that a credential of any kind can be. Its own reader holds it to its own ceiling.
constexpr std::size_t CREDENTIAL_BYTES_MAX = std::max(
  {WORKING_KEY_CERTIFICATE_BYTES_MAX, TOKEN_BYTES_MAX, HOSTING_DECISION_BYTES_MAX, TASK_REGIONS_BYTES_MAX, AGENT_DELEGATION_BYTES_MAX});

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ItemPiece>& _piece) noexcept
{
  _archive.Enumerated(_piece.kind);
  _archive.U32(_piece.itemBytes);
  _archive.Require(_piece.itemBytes != 0 && _piece.itemBytes <= ITEM_BYTES_MAX, EncodingFault::SizeOutOfRange);
  _archive.U32(_piece.offsetBytes);
  _archive.Require(_piece.offsetBytes < _piece.itemBytes && _piece.offsetBytes % ITEM_PIECE_BYTES_MAX == 0, EncodingFault::Contradiction);
  _archive.Bytes(_piece.bytes, 1, ITEM_PIECE_BYTES_MAX);
  // Held against the offset once more by the subtraction, which may only run where the rule above holds.
  const std::size_t dueBytes = _piece.offsetBytes < _piece.itemBytes ? _piece.itemBytes - _piece.offsetBytes : 0;
  _archive.Require(_piece.bytes.size() == std::min(dueBytes, ITEM_PIECE_BYTES_MAX), EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChangeEntry>& _entry) noexcept
{
  _archive.Bytes(_entry.change, 1, CHANGE_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeyEventEntry>& _entry) noexcept
{
  _archive.Bytes(_entry.event, 1, KEY_EVENT_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CredentialEntry>& _entry) noexcept
{
  DescribeCredentialKind(_archive, _entry.kind);
  _archive.Bytes(_entry.credential, 1, CREDENTIAL_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<SignatureEntry>& _entry) noexcept
{
  _archive.Bytes(_entry.signatures, 1, SIGNATURE_RECORD_BYTES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainLinkEntry>& _entry) noexcept
{
  DescribeName(_archive, _entry.device);
  Describe(_archive, _entry.link);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ServedIntentEntry>& _entry) noexcept
{
  Describe(_archive, _entry.served);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<KeptValueEntry>& _entry) noexcept
{
  _archive.Enumerated(_entry.service);
  DescribeName(_archive, _entry.name);
  _archive.Optional(_entry.value, [&_archive](auto& _value) { _archive.Bytes(_value, 0, KEPT_BYTES_MAX); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DropKeyEventsEntry>& _entry) noexcept
{
  DescribeNames(_archive, _entry.names, 1, DROPPED_KEY_EVENTS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DropChunksEntry>& _entry) noexcept
{
  DescribeNames(_archive, _entry.names, 1, DROPPED_CHUNKS_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CopyBegunEntry>& _entry) noexcept
{
  _archive.U64(_entry.generation);
  _archive.Require(_entry.generation != 0, EncodingFault::Contradiction);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<CopyWholeEntry>& _entry) noexcept
{
  _archive.U64(_entry.generation);
  _archive.Require(_entry.generation != 0, EncodingFault::Contradiction);
  _archive.U64(_entry.recordCount);
  _archive.Require(_entry.recordCount != 0, EncodingFault::Contradiction); // the record that began the store, at the least
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ChainSignaturesKeptEntry>& _entry) noexcept
{
  DescribeNames(_archive, _entry.subjects, 1, KEPT_SIGNATURES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<ForgetIntentsEntry>& _entry) noexcept
{
  _archive.U64(_entry.forgottenThroughSeconds);
  DescribeNames(_archive, _entry.intents, 0, FORGOTTEN_NAMES_MAX);
  DescribeNames(_archive, _entry.values, 0, FORGOTTEN_NAMES_MAX);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<DayCountEntry>& _entry) noexcept
{
  _archive.U64(_entry.dayCount);
  _archive.U64(_entry.partNanoseconds);
  _archive.Require(_entry.partNanoseconds < DAY_PART_NANOSECONDS_END, EncodingFault::Contradiction);
  _archive.U64(_entry.wallAtDayNanoseconds);
  _archive.U64(_entry.wallHighestNanoseconds);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<VersionNote>& _note) noexcept
{
  DescribeName(_archive, _note.version);
  _archive.Enumerated(_note.kind);
  _archive.U64(_note.day);
  const bool hasDay =
    _note.kind == VersionNoteKind::BecameHead || _note.kind == VersionNoteKind::CountBegan || _note.kind == VersionNoteKind::WrittenHere;
  _archive.Require(hasDay || _note.day == 0, EncodingFault::Contradiction);
  const bool hasDevice = _note.kind == VersionNoteKind::StoodLongByWord || _note.kind == VersionNoteKind::WordPutOut ||
                         _note.kind == VersionNoteKind::NotLongByWord;
  _archive.Implied(_note.device, hasDevice, [&_archive](auto& _device) { DescribeName(_archive, _device); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<VersionNotesEntry>& _entry) noexcept
{
  std::optional<VersionNote> previous;
  bool givesUp = false;
  _archive.List(_entry.notes, 0, VERSION_NOTES_MAX,
                [&_archive, &previous, &givesUp](auto& _note)
                {
                  Describe(_archive, _note);
                  _archive.Require(!previous || std::tie(previous->version, previous->kind, previous->device) <
                                                  std::tie(_note.version, _note.kind, _note.device),
                                   EncodingFault::NotInOrder);
                  previous = _note;
                  givesUp = givesUp || _note.kind == VersionNoteKind::GivenUp;
                });
  DescribeNames(_archive, _entry.chunks, 0, DROPPED_CHUNKS_MAX);
  _archive.Require(givesUp || _entry.chunks.empty(), EncodingFault::Contradiction);
  _archive.Optional(_entry.identityTurn, [&_archive](auto& _turn) { DescribeName(_archive, _turn); });
  _archive.Require(!_entry.notes.empty() || _entry.identityTurn.has_value(), EncodingFault::CountOutOfRange);
}

/// Notes are alone in their commit, unless they only say which of the changes behind them come without content.
template <class Archive, class Entries> void RequireNotesInPlace(Archive& _archive, const Entries& _entries) noexcept
{
  for (std::size_t index = 0; index < _entries.size(); ++index)
  {
    const auto* notes = std::get_if<VersionNotesEntry>(&_entries[index]);
    _archive.Require(notes == nullptr || _entries.size() == 1 || (index == 0 && ComesWithItsChanges(*notes)), EncodingFault::Contradiction);
  }
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StoreCommit>& _commit) noexcept
{
  _archive.List(_commit.entries, 1, STORE_ENTRIES_MAX, [&_archive](auto& _entry) { DescribeChoice(_archive, _entry); });
  RequireAlone<DropKeyEventsEntry>(_archive, _commit.entries);
  RequireAlone<CacheStoreEntry>(_archive, _commit.entries);
  RequireAlone<DropChunksEntry>(_archive, _commit.entries);
  RequireAlone<CopyBegunEntry>(_archive, _commit.entries);
  RequireAlone<CopyWholeEntry>(_archive, _commit.entries);
  RequireAlone<ChainSignaturesKeptEntry>(_archive, _commit.entries);
  RequireAlone<ForgetIntentsEntry>(_archive, _commit.entries);
  RequireAlone<DayCountEntry>(_archive, _commit.entries);
  RequireNotesInPlace(_archive, _commit.entries);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<StoreRecord>& _record) noexcept
{
  DescribeChoice(_archive, _record);
}

bool ComesWithItsChanges(const VersionNotesEntry& _entry) noexcept
{
  return !_entry.notes.empty() && _entry.chunks.empty() && !_entry.identityTurn &&
         std::ranges::all_of(_entry.notes, [](const VersionNote& _note) { return _note.kind == VersionNoteKind::WithoutContent; });
}

Crypto::HashKind HashKindOf(ItemKind _kind) noexcept
{
  switch (_kind)
  {
  case ItemKind::Chunk:
    return Crypto::HashKind::Chunk;
  case ItemKind::Manifest:
    return Crypto::HashKind::Manifest;
  case ItemKind::EpochRecord:
    return Crypto::HashKind::EpochRecord;
  case ItemKind::KeyGrant:
    return Crypto::HashKind::KeyGrant;
  case ItemKind::Component:
    break;
  }
  return Crypto::HashKind::Component;
}

bool IsItemWellFormed(ItemKind _kind, std::span<const std::uint8_t> _item) noexcept
{
  switch (_kind)
  {
  case ItemKind::Chunk:
    return ReadChunk(_item).has_value();
  case ItemKind::Manifest:
    return ReadManifest(_item).has_value();
  case ItemKind::EpochRecord:
    return ReadEpochRecord(_item).has_value();
  case ItemKind::KeyGrant:
    return ReadKeyGrant(_item).has_value();
  case ItemKind::Component:
    break;
  }
  return true;
}

Crypto::Hash256 NameOfItem(ItemKind _kind, std::span<const std::uint8_t> _item) noexcept
{
  return Crypto::HashOf(HashKindOf(_kind), _item);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStoreRecord(const StoreRecord& _record) noexcept
{
  return WriteRecord(_record, STORE_RECORD_VERSION, STORE_RECORD_SIZE_MAX);
}

std::expected<StoreRecord, EncodingFault> ReadStoreRecord(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<StoreRecord>(_bytes, STORE_RECORD_VERSION, STORE_RECORD_SIZE_MAX);
}

std::expected<std::vector<std::vector<std::uint8_t>>, EncodingFault> WriteItem(ItemKind _kind, std::span<const std::uint8_t> _item) noexcept
{
  if (_item.empty() || _item.size() > ITEM_BYTES_MAX)
  {
    return std::unexpected(EncodingFault::SizeOutOfRange);
  }
  std::vector<std::vector<std::uint8_t>> records;
  for (std::size_t offset = 0; offset < _item.size(); offset += ITEM_PIECE_BYTES_MAX)
  {
    const std::span<const std::uint8_t> bytes = _item.subspan(offset, std::min(ITEM_PIECE_BYTES_MAX, _item.size() - offset));
    auto record = WriteStoreRecord(ItemPiece{.kind = _kind,
                                             .itemBytes = static_cast<std::uint32_t>(_item.size()),
                                             .offsetBytes = static_cast<std::uint32_t>(offset),
                                             .bytes = {bytes.begin(), bytes.end()}});
    if (!record)
    {
      return std::unexpected(record.error());
    }
    records.push_back(std::move(*record));
  }
  return records;
}

} // namespace Neuron::Encoding
