// Encoding/ServedMachines.h
//
// A storage node's list (ADR-082): the machines it serves, each with the holding it may use and what it may do there.
// Whoever runs the node keeps it. A machine that is not on it is served only with a permission that a root key of the
// holding's identity signed (Encoding/BackupMessages.h, BackupPermit).
//
// The object store keeps the record for the broker as a kept value, and shows it to no other service.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The broker's kept value of this name (Encoding/DeviceKeys.h has the others).
inline constexpr Crypto::Hash256 KEPT_SERVED_MACHINES{7};

inline constexpr std::uint16_t SERVED_MACHINES_VERSION = 1;
/// As the known machines (Encoding/KnownMachines.h): as many as the session has connections for.
inline constexpr std::size_t SERVED_MACHINES_MAX = 16;
inline constexpr std::size_t SERVED_MACHINES_BYTES_MAX = std::size_t{128} * 1024;

/// What a machine on the list may do in its holding.
enum class MachineRight : std::uint8_t
{
  Store = 1,  // send anything and read back what it sent itself
  Checkpoint, // send heads and key events, and read back the heads it sent
  Read        // read everything until a time, and send nothing
};

struct ServedMachine
{
  KeyGroup keys;             // which the machine signs with, and whose name is the machine's
  Crypto::Hash256 holding{}; // the name of the identity it belongs to: its inception event's
  MachineRight right = MachineRight::Store;
  std::uint64_t roomBytes = 0;        // Store, Checkpoint: how much this machine may fill, and zero otherwise
  std::uint64_t untilNanoseconds = 0; // Read: the time it ends at, by the node's clock, and zero otherwise

  bool operator==(const ServedMachine&) const = default;
};

struct ServedMachines
{
  std::vector<ServedMachine> machines; // in ascending order of the names of their keys, each once

  bool operator==(const ServedMachines&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteServedMachines(const ServedMachines& _list) noexcept;
[[nodiscard]] std::expected<ServedMachines, EncodingFault> ReadServedMachines(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
