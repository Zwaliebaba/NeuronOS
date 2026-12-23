// Encoding/BackupDesk.h
//
// What the person asks about storage nodes and the backup, and what the broker answers (ADR-082). It is the body of an
// owner's request for the backup desk (Encoding/OwnerRequest.h), and like every such request it gives no authority by
// itself: it says what this machine does, and nothing in it is signed.
//
// The first three are for a storage node, whose broker has no identity: whoever runs the node says which machines it
// serves. The others are for a home device: which nodes its backup goes to, and how that backup stands. Each kind of
// machine refuses what is the other's.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/BackupBook.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/ServedMachines.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t BACKUP_REQUEST_VERSION = 1;
inline constexpr std::uint16_t BACKUP_RESULT_VERSION = 1;
inline constexpr std::size_t BACKUP_REQUEST_BYTES_MAX = std::size_t{64} * 1024;
inline constexpr std::size_t BACKUP_RESULT_BYTES_MAX = std::size_t{256} * 1024;

/// At a storage node: serve this machine, as the entry says. An entry with the same keys is replaced.
struct AskServeMachine
{
  ServedMachine machine;

  bool operator==(const AskServeMachine&) const = default;
};

/// At a storage node: serve the machine with these keys no more. What it stored stays.
struct AskStopServing
{
  Crypto::Hash256 machine{}; // the name of its keys

  bool operator==(const AskStopServing&) const = default;
};

/// At a storage node: which machines it serves, and its own keys, which a device is told to name it.
struct AskServed
{
  bool operator==(const AskServed&) const = default;
};

// ── At a home device: the nodes its backup goes to ──

/// Names a node, or says something else of one that is named. A node of the same role is replaced.
struct AskNameNode
{
  NamedNode node;

  bool operator==(const AskNameNode&) const = default;
};

struct AskForgetNode
{
  Crypto::Hash256 node{}; // the name of its keys

  bool operator==(const AskForgetNode&) const = default;
};

/// How the backup stands, for the screen to show.
struct AskBackupState
{
  bool operator==(const AskBackupState&) const = default;
};

/// Backs up now and does not wait for the hour.
struct AskBackUpNow
{
  bool operator==(const AskBackUpNow&) const = default;
};

/// The first three are for a storage node's own desk, the rest for a home device's. Each refuses the other's.
/// A request's kind is its place in this list, counted from 1.
using BackupRequest = std::variant<AskServeMachine, AskStopServing, AskServed, AskNameNode, AskForgetNode, AskBackupState, AskBackUpNow>;

struct ServingChanged
{
  bool operator==(const ServingChanged&) const = default;
};

struct ServedListed
{
  KeyGroup nodeKeys;
  ServedMachines served;

  bool operator==(const ServedListed&) const = default;
};

/// A result's kind is its place in this list, counted from 1.
struct NodesChanged
{
  bool operator==(const NodesChanged&) const = default;
};

enum class BackupStanding : std::uint8_t
{
  NoNode = 1, // no node is named for the backup: nothing leaves this device
  Never,      // a node is named, and no backup was whole on it yet
  Done,       // the last backup is whole on the nodes
  Running,    // one is on its way
  Failed      // the last try ended early; it is tried again
};

/// Why the last try ended early.
enum class BackupTrouble : std::uint8_t
{
  None = 1,
  Unreachable, // a node did not answer
  Refused,     // a node does not serve this device: whoever runs it has to put the device on its list
  Full,        // the node has no room: backup is full
  Damaged,     // what the node gave back is not what it was sent
  TooLarge,    // there are more objects than one manifest holds
  StoreFailed  // this device's own store did not answer
};

/// What a screen shows of the backup. The age is from `doneAtNanoseconds` to now. A backup holds every object, name and
/// approval; it does not hold intents this device has served, what is running, or drafts.
struct BackupState
{
  std::vector<NamedNode> nodes;
  BackupStanding standing = BackupStanding::NoNode;
  BackupTrouble trouble = BackupTrouble::None;
  std::uint64_t doneGeneration = 0;
  std::uint64_t doneAtNanoseconds = 0; // 0 for never

  bool operator==(const BackupState&) const = default;
};

struct BackupBegun
{
  bool operator==(const BackupBegun&) const = default;
};

using BackupResult = std::variant<ServingChanged, ServedListed, NodesChanged, BackupState, BackupBegun>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRequest(const BackupRequest& _request) noexcept;
[[nodiscard]] std::expected<BackupRequest, EncodingFault> ReadBackupRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupResult(const BackupResult& _result) noexcept;
[[nodiscard]] std::expected<BackupResult, EncodingFault> ReadBackupResult(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
