// Encoding/BackupBook.h
//
// What a home device's broker keeps about its backup (ADR-082, "Naming a node"; ADR-083): the storage nodes its person
// named, and where its chain of backup manifests stands. It is the broker's kept value 8.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The broker's kept value of this name (Encoding/DeviceKeys.h has the others).
inline constexpr Crypto::Hash256 KEPT_BACKUP_BOOK{8};

inline constexpr std::uint16_t BACKUP_BOOK_VERSION = 1;
inline constexpr std::size_t BACKUP_BOOK_BYTES_MAX = std::size_t{64} * 1024;
/// One node for the backup and one for the checkpoint. More of either is a later design: a manifest promises that
/// everything is on the node, and with two it would have to say on which.
inline constexpr std::size_t NAMED_NODES_MAX = 2;

enum class NodeRole : std::uint8_t
{
  Backup = 1,    // it is sent everything
  Checkpoint = 2 // it is sent the heads, and of the key events only what says which root keys stand
};

struct NamedNode
{
  KeyGroup keys; // which the node signs with, and whose name is the node's
  PeerAddress address;
  NodeRole role = NodeRole::Backup;

  bool operator==(const NamedNode&) const = default;
};

struct BackupBook
{
  std::vector<NamedNode> nodes;                // in ascending order of their keys' names, at most one of each role
  std::uint64_t generation = 0;                // of the last manifest this device signed, published or not
  std::optional<Crypto::Hash256> lastManifest; // its record name; none exactly while the generation is 0
  std::uint64_t doneGeneration = 0;            // of the last backup that was whole on the nodes; 0 for none yet
  std::uint64_t doneAtNanoseconds = 0;         // when that was, by this device's time; 0 for never

  bool operator==(const BackupBook&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupBook(const BackupBook& _book) noexcept;
[[nodiscard]] std::expected<BackupBook, EncodingFault> ReadBackupBook(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
