// Encoding/BackupRecords.h
//
// What a backup is made of beside the items the object store names itself (ADR-083): the records a storage node keeps
// under the kinds Record and Head (Encoding/BackupMessages.h). A record is something a device signed, with its
// signatures, in the form a store takes it back in: a change, a credential, a stretch of a signing chain, signatures
// over a link. And the backup manifest, which says what a device's backup held when it was made.
//
// A node checks of these only that the bytes give the name. Everything in them is judged by the machine that restores,
// against the key-event log, as if another device had handed it over.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/Change.h"
#include "Encoding/Credentials.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t BACKUP_RECORD_VERSION = 1;
inline constexpr std::uint16_t BACKUP_HEAD_VERSION = 1;
/// As large as the largest item a node keeps.
inline constexpr std::size_t BACKUP_RECORD_BYTES_MAX = NODE_ITEM_BYTES_MAX;
inline constexpr std::size_t BACKUP_HEAD_BYTES_MAX = SIGNATURE_RECORD_BYTES_MAX + 4096;
/// A device's chain is cut into stretches that end at multiples of this, so that the same items give the same record
/// at every backup, and only the last, unfinished stretch is stored anew.
inline constexpr std::size_t BACKUP_CHAIN_ITEMS = 256;
/// How many objects, chains and names one manifest holds. The record's size bounds them together before these do.
inline constexpr std::size_t BACKUP_OBJECTS_MAX = 65536;
inline constexpr std::size_t BACKUP_OBJECT_HEADS_MAX = 1024;
inline constexpr std::size_t BACKUP_CHAINS_MAX = 4096;
inline constexpr std::size_t BACKUP_FRONTIER_MAX = 4096;

/// A change. It is signed as every item of a chain is: by the signature over a link at or above its own.
struct BackedChange
{
  std::vector<std::uint8_t> change;

  bool operator==(const BackedChange&) const = default;
};

/// A certificate, a token or a hosting decision, with the signatures over it.
struct BackedCredential
{
  Credential credential;

  bool operator==(const BackedCredential&) const = default;
};

/// Items of a device's signing chain that follow each other. A restore works the links out of them and holds them
/// against what the device signed, as it would a stretch another device hands it (Encoding/SigningChain.h).
struct BackedChain
{
  Crypto::Hash256 device{};
  ChainStretch stretch; // at least one item

  bool operator==(const BackedChain&) const = default;
};

/// The signatures of a working key over a link of a device's chain: the latest that key signed. Every item the chain
/// leads back to from there is that device's.
struct BackedSignatures
{
  Crypto::Hash256 device{};
  ItemLink link;
  std::vector<std::uint8_t> signatures;

  bool operator==(const BackedSignatures&) const = default;
};

struct BackedObject
{
  Crypto::Hash256 object{};
  std::vector<Crypto::Hash256> heads; // as the device knew them, at least one

  bool operator==(const BackedObject&) const = default;
};

struct BackedChainEnd
{
  Crypto::Hash256 device{};
  ItemLink end; // the last link of that device's chain that the backup holds without a gap

  bool operator==(const BackedChainEnd&) const = default;
};

/// What one device's backup held when it was made. It promises nothing that was not stored on the node and read back
/// before. It is an item of its device's signing chain: `place` is its place there, and the signatures over the link
/// it makes are in the head (BackupHead), so a device that was cut off can't publish one below its cut.
struct BackupManifest
{
  Crypto::Hash256 device{};
  std::uint64_t generation = 0;            // counts upwards by one in this device's chain of manifests, from 1
  std::optional<Crypto::Hash256> previous; // the record name of the manifest before; none for generation 1 alone
  ChainPlace place;
  std::uint64_t takenAtNanoseconds = 0;
  std::vector<Crypto::Hash256> logFrontier; // the key events the device held that none of its others rests on
  std::vector<BackedChainEnd> chains;       // in ascending order of their devices
  std::vector<BackedObject> objects;        // in ascending order

  bool operator==(const BackupManifest&) const = default;
};

using BackupRecord = std::variant<BackedChange, BackedCredential, BackedChain, BackedSignatures, BackupManifest>;

/// The head of a device's chain of backup manifests: where a restore begins, and all that a checkpoint node keeps.
/// `entry.item` is the manifest's record name; the signatures are over the link the entry makes on the device's chain.
struct BackupHead
{
  Crypto::Hash256 device{};
  std::uint64_t generation = 0;
  ChainEntry entry;
  std::vector<std::uint8_t> signatures;

  bool operator==(const BackupHead&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRecord(const BackupRecord& _record) noexcept;
[[nodiscard]] std::expected<BackupRecord, EncodingFault> ReadBackupRecord(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupHead(const BackupHead& _head) noexcept;
[[nodiscard]] std::expected<BackupHead, EncodingFault> ReadBackupHead(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
