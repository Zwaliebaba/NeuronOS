// Encoding/BackupReading.h
//
// What a device's broker asks its object store when it backs up (ADR-083), and what the store answers. The broker's
// call carries these as bytes (Encoding/BrokerStoreCalls.h, ReadForBackup), as it carries a node's calls.
//
// The store lists everything it holds, in parts: the credentials, each device's signing chain, each object's changes
// and heads, and the names of all items. It keeps no state for that: a part says where the next begins. What is stored
// while the parts are read may be in none of them, and is in the next backup.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/StoreRecord.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t BACKUP_READING_VERSION = 1;
inline constexpr std::size_t BACKUP_QUESTION_BYTES_MAX = std::size_t{128} * 1024;
inline constexpr std::size_t BACKUP_ANSWER_BYTES_MAX = std::size_t{8} * 1024 * 1024;
inline constexpr std::size_t BACKUP_PART_RECORDS_MAX = 1024;
inline constexpr std::size_t BACKUP_PART_ITEMS_MAX = 4096;
/// What one answer carries of an item. A node takes pieces of this size (NODE_PIECE_BYTES_MAX).
inline constexpr std::size_t BACKUP_ITEM_PIECE_BYTES_MAX = NODE_PIECE_BYTES_MAX;

enum class BackupSection : std::uint8_t
{
  Credentials = 1,
  Chains = 2,
  Objects = 3,
  Items = 4,
  End = 5
};

/// Where a part begins. In the credentials `index` counts them; in the chains `name` is a device and `index` the number
/// of the item before the first; in the objects `name` is an object and `index` counts its writes; in the items
/// `index` is the kind and `name` the item before the first. Zeros begin a section.
struct BackupCursor
{
  BackupSection section = BackupSection::Credentials;
  Crypto::Hash256 name{};
  std::uint64_t index = 0;

  bool operator==(const BackupCursor&) const = default;
};

struct AskBackupPart
{
  BackupCursor from;

  bool operator==(const AskBackupPart&) const = default;
};

/// A piece of an item, from a multiple of BACKUP_ITEM_PIECE_BYTES_MAX on.
struct AskBackupItem
{
  NodeItemKind kind = NodeItemKind::Chunk;
  Crypto::Hash256 name{};
  std::uint32_t offsetBytes = 0;

  bool operator==(const AskBackupItem&) const = default;
};

/// Whether the store holds these whole: each change with everything it leads to (its manifest, the chunks and epoch
/// records that manifest names, the component a creation names), and each record, which is a key event or a credential.
/// It is what a device that comes back asks of what a backup names (ADR-083): a chain's links say nothing of whether the
/// items behind them are here.
inline constexpr std::size_t BACKUP_HELD_NAMES_MAX = 1024;
struct AskBackupHeld
{
  std::vector<Crypto::Hash256> changes; // in any order
  std::vector<Crypto::Hash256> records;

  bool operator==(const AskBackupHeld&) const = default;
};

using BackupQuestion = std::variant<AskBackupPart, AskBackupItem, AskBackupHeld>;

struct BackupItemName
{
  NodeItemKind kind = NodeItemKind::Chunk;
  Crypto::Hash256 name{};

  auto operator<=>(const BackupItemName&) const = default;
};

struct BackupPart
{
  std::vector<std::vector<std::uint8_t>> records; // BackupRecords, in an order a store can take them back in
  std::vector<BackupItemName> items;              // items and changes that are here, by the kind a node keeps them as
  std::vector<BackedObject> objects;              // the objects whose changes ended in this part
  std::vector<BackedChainEnd> chains;             // the chains that ended in this part
  std::vector<Crypto::Hash256> logFrontier;       // in the last part: the key events none of the others rests on
  BackupCursor next;
  bool isLast = false;

  bool operator==(const BackupPart&) const = default;
};

/// A piece of an item. `itemBytes` is zero, and there are no bytes, if the item is not here.
struct BackupItemPiece
{
  std::uint32_t itemBytes = 0;
  std::vector<std::uint8_t> bytes;

  bool operator==(const BackupItemPiece&) const = default;
};

/// How many of the changes and records that were asked for are not here whole.
struct BackupHeld
{
  std::uint32_t missingCount = 0;
  /// Of the changes that are not missing, the versions that are here without their content, for good (ADR-130): a later
  /// version of the object is here whole. In ascending order, each once.
  std::vector<Crypto::Hash256> withoutContent;

  bool operator==(const BackupHeld&) const = default;
};

using BackupAnswer = std::variant<BackupPart, BackupItemPiece, BackupHeld>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupQuestion(const BackupQuestion& _question) noexcept;
[[nodiscard]] std::expected<BackupQuestion, EncodingFault> ReadBackupQuestion(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupAnswer(const BackupAnswer& _answer) noexcept;
[[nodiscard]] std::expected<BackupAnswer, EncodingFault> ReadBackupAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
