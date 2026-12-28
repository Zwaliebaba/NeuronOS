// Encoding/RecoveryNote.h
//
// What a device that came back from a backup keeps of that (ADR-083): where the backup and the checkpoint are, the
// permissions a root key signed for reading them, what the comparison of the two came to, and whether the device may
// do more than read. It is the broker's kept value 10, written with the commit that makes the machine a device.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/RecoveryKeyLocks.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The broker's kept value of this name (Encoding/DeviceKeys.h has the others).
inline constexpr Crypto::Hash256 KEPT_RECOVERY_NOTE{10};

inline constexpr std::uint16_t RECOVERY_NOTE_VERSION = 1;
inline constexpr std::size_t RECOVERY_NOTE_BYTES_MAX = std::size_t{256} * 1024;

/// What a backup is worth, by Design/Identity.md, "Recovery from total loss".
enum class BackupVerdict : std::uint8_t
{
  NotYet = 1,     // it is still being read
  Verified = 2,   // whole, and as new as the checkpoint says a backup was made
  Stale = 3,      // whole, and the checkpoint knows of a later one
  Incomplete = 4, // something a manifest names is not there, or not what its name says
  Unknown = 5     // whole, and how new it is can't be said: the checkpoint was not reached, or says nothing that holds
};

/// A node as a recovery reads it: who it is, and the permission to read there.
struct RecoveryNode
{
  NamedNode node;
  NodeShowPermit permit;

  bool operator==(const RecoveryNode&) const = default;
};

/// The most records of locks a device that came back keeps of the lost devices' backups (AGENTS.md R16).
inline constexpr std::size_t RESTORED_LOCK_RECORDS_MAX = 32;

/// The most old versions that are counted as not in the backup (AGENTS.md R16). A count of so many means as many or more.
inline constexpr std::uint32_t RESTORED_WITHOUT_CONTENT_MAX = 65536;

/// A record of the recovery key's locks (Encoding/RecoveryKeyLocks.h) that the backup of `device` named.
struct RestoredLocks
{
  Crypto::Hash256 device{};
  /// The number, in the device's chain, of the link of the manifest that names the record. All of a device's records
  /// here are of one manifest: a later backup of the device that is proven takes the place of an earlier one, as on the
  /// device itself a new lock replaced the old. Not the generation the manifest says of itself: a device in other
  /// hands signs two manifests with one generation, but a number of its chain has one link (finding 39).
  std::uint64_t number = 0;
  std::vector<std::uint8_t> record; // a RecoveryKeyLocks record, of this identity

  bool operator==(const RestoredLocks&) const = default;
};

struct RecoveryNote
{
  RecoveryNode backup;
  std::optional<RecoveryNode> checkpoint;
  BackupVerdict verdict = BackupVerdict::NotYet;
  /// The device reads and does nothing else: no sync with other devices, no decision of its own, nothing leaves it. So
  /// from the start, and until the backup is verified or the person says to go on from it.
  bool isReadOnly = true;
  /// The recovery key's locks as the lost devices backed them up (ADR-137), written with the verdict: in ascending
  /// order of the devices, a device's records in the order its manifest names them, at most BACKUP_LOCK_RECORDS_MAX of
  /// one device and all of one manifest. Only what a manifest names that
  /// is a signed link of its device's chain, at or below any cut, is here, and each device's apart, so that nothing
  /// one device put on the node stands in the place of what another backed up.
  std::vector<RestoredLocks> locks;
  /// More records came with proven backups than are kept here (RecoveryState.areLocksCut).
  bool areLocksCut = false;
  /// Of how many old versions the content was not in the backup (RecoveryState.withoutContentCount). Written with the
  /// verdict.
  std::uint32_t withoutContentCount = 0;

  bool operator==(const RecoveryNote&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRecoveryNote(const RecoveryNote& _note) noexcept;
[[nodiscard]] std::expected<RecoveryNote, EncodingFault> ReadRecoveryNote(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
