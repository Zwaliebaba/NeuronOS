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
/// A stretch of a device's chain holds at most this many items, as many as a store hands another in one stretch
/// (Sync/SyncMessage.h), so that a restore can hand a stretch on as it is.
inline constexpr std::size_t BACKUP_CHAIN_ITEMS = SERVICE_LIST_MAX;
/// How many objects, chains and names one manifest holds. The record's size bounds them together before these do.
inline constexpr std::size_t BACKUP_OBJECTS_MAX = 65536;
inline constexpr std::size_t BACKUP_OBJECT_HEADS_MAX = 1024;
inline constexpr std::size_t BACKUP_CHAINS_MAX = 4096;
inline constexpr std::size_t BACKUP_STRETCHES_MAX = 65536; // of one chain
inline constexpr std::size_t BACKUP_FRONTIER_MAX = 4096;
inline constexpr std::size_t BACKUP_LISTED_CREDENTIALS_MAX = 1024; // in one list
inline constexpr std::size_t BACKUP_CREDENTIAL_LISTS_MAX = 1024;
/// One record of locks for each recovery key the device holds locks of: the one the log names, and after a rotation
/// those before it, as long as something is still wrapped for them alone (ADR-137).
inline constexpr std::size_t BACKUP_LOCK_RECORDS_MAX = 4;
/// How many key events one record of them holds, how many of those records a manifest names, and how many bytes they
/// have together. The names are from when the records held suspensions alone. A log has room for 1,568 events, so every
/// one finds a place. With their signatures they have about 10 KB each today, and up to 64 KB where a root key's event
/// names all it may: the suspensions always go, then what they rest on and then the rest, of each the smallest up to the
/// bound, and what finds no room is left out (ADR-083). An algorithm with larger signatures needs a larger bound here.
inline constexpr std::size_t BACKUP_LISTED_SUSPENSIONS_MAX = 64;
inline constexpr std::size_t BACKUP_SUSPENSION_LISTS_MAX = 32;
inline constexpr std::size_t BACKUP_SUSPENSION_BYTES_MAX = std::size_t{8} * 1024 * 1024;
/// A record of key events is closed before the next one takes it over this size.
inline constexpr std::size_t BACKUP_SUSPENSION_LIST_BYTES = std::size_t{1} * 1024 * 1024;

// Everything else a backup holds is on the node under the name it has everywhere: a change, a chunk, a manifest of
// chunks, a component, an epoch record, a key grant (Encoding/BackupMessages.h, NodeItemKind). The records here are
// what has no such name, or is found only through one.

/// A certificate, a token or a hosting decision, with the signatures over it.
struct BackedCredential
{
  Credential credential;

  bool operator==(const BackedCredential&) const = default;
};

/// Where a credential is: its own name, and the name of the record that holds it.
struct BackedCredentialPlace
{
  Crypto::Hash256 credential{};
  Crypto::Hash256 record{};

  bool operator==(const BackedCredentialPlace&) const = default;
};

/// Credentials in the order the device's store lists them, in which each stands after what it had seen.
struct BackedCredentialList
{
  std::vector<BackedCredentialPlace> credentials; // at least one

  bool operator==(const BackedCredentialList&) const = default;
};

/// How a device held an item of a chain when its backup was made. The numbers are in the records: before the third there
/// was a flag in its place, whose two values read as they did.
enum class BackedAs : std::uint8_t
{
  NotHeld = 0,
  Held = 1,
  /// A change whose content the device had let go, or had taken without content, by its store's own notes and with every
  /// head of the object whole (ADR-130). Nothing else is called this: where a chunk is merely not there, the change is
  /// held, and the restore says that something is missing.
  HeldWithoutContent = 2
};

/// An item of a chain as the device held it: its name, the kind that is in its link (Encoding/SigningChain.h, ADR-129),
/// and whether it is held: a change the device's store held, or a key event it held, when the backup was made. That is
/// what a restore asks the node's answers to be whole for, and nothing else. A call or the manifest of a backup is held
/// by no store, a change that the device had only the link of is not held, and neither is an epoch's record or a grant,
/// which the store keeps elsewhere and a restore does not ask for by this.
struct BackedLink
{
  Crypto::Hash256 name{};
  LinkKind kind = LinkKind::None; // a kind that was not set is none, and is not written
  BackedAs held = BackedAs::NotHeld;

  bool operator==(const BackedLink&) const = default;
};

/// Items of a device's signing chain that follow each other, ending at a link a working key of the device signed. A
/// restore works the links out of them and holds the last against the signature, as it would a stretch another device
/// hands it (Encoding/SigningChain.h).
struct BackedChain
{
  Crypto::Hash256 device{};
  ItemLink start;                       // the link the first of them follows
  std::vector<BackedLink> items;        // at least one
  std::vector<std::uint8_t> signatures; // the SignatureRecord over the last one's link

  bool operator==(const BackedChain&) const = default;
};

struct BackedObject
{
  Crypto::Hash256 object{};
  std::vector<Crypto::Hash256> heads; // as the device knew them, at least one

  bool operator==(const BackedObject&) const = default;
};

/// Key events, each with the signatures its device held it with: for a suspension its signer's signature over the link
/// it takes in that signer's chain. A node leaves suspensions out of the log it keeps, because they are signed with
/// working keys, whose certificates it does not hold (ADR-082), and a chain holds only their names. And its log drops
/// what a later event makes void. So the backup carries every key event of its device itself, and a restore hands them
/// on as key events and asks its own log which of them are void (ADR-083). The name is from when it held suspensions
/// alone.
struct BackedSuspensions
{
  std::vector<SignedRecord> events; // at least one

  bool operator==(const BackedSuspensions&) const = default;
};

/// One device's chain as the backup holds it: from its first item to `end` without a gap.
struct BackedChainEnd
{
  Crypto::Hash256 device{};
  ItemLink end;                           // the last link, which is signed
  std::vector<Crypto::Hash256> stretches; // the names of the BackedChain records, in order; at least one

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
  std::vector<Crypto::Hash256> logFrontier;     // the key events the device held that none of its others rests on
  std::vector<Crypto::Hash256> credentialLists; // the names of the BackedCredentialList records, in order
  std::vector<BackedChainEnd> chains;           // in ascending order of their devices
  std::vector<BackedObject> objects;            // in ascending order
  /// The names, as items of a node, of the records of the recovery key's locks this device held (ADR-137), in ascending
  /// order. Nobody signs a lock; this names them under the device's signature, so that a machine that comes back takes
  /// the locks this device backed up and no others in their place. None where the device held no lock.
  std::vector<Crypto::Hash256> lockRecords;
  /// The names of the BackedSuspensions records, in ascending order: the key events the device held, suspensions and
  /// all others.
  std::vector<Crypto::Hash256> suspensionLists;

  bool operator==(const BackupManifest&) const = default;
};

/// A record's kind is its place in this list, counted from 1.
using BackupRecord = std::variant<BackedCredential, BackedCredentialList, BackedChain, BackupManifest, BackedSuspensions>;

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
