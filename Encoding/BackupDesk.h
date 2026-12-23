// Encoding/BackupDesk.h
//
// What the person asks about storage nodes and the backup, and what the broker answers (ADR-082). It is the body of an
// owner's request for the backup desk (Encoding/OwnerRequest.h), and like every such request it gives no authority by
// itself: it says what this machine does, and nothing in it is signed.
//
// The first three are for a storage node, whose broker has no identity: whoever runs the node says which machines it
// serves.
#pragma once

#include "Crypto/Hash256.h"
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

/// A request's kind is its place in this list, counted from 1.
using BackupRequest = std::variant<AskServeMachine, AskStopServing, AskServed>;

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
using BackupResult = std::variant<ServingChanged, ServedListed>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupRequest(const BackupRequest& _request) noexcept;
[[nodiscard]] std::expected<BackupRequest, EncodingFault> ReadBackupRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteBackupResult(const BackupResult& _result) noexcept;
[[nodiscard]] std::expected<BackupResult, EncodingFault> ReadBackupResult(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
