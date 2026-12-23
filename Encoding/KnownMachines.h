// Encoding/KnownMachines.h
//
// The machines this one knows by their keys and that are in no key-event log it reads (ADR-124): a storage node, and the
// machines that stand in for outside systems. You keep each one's key with its address, and the identity broker makes a
// session with a machine at that address only if it shows that key.
//
// The object store keeps the record for the broker as a kept value, and shows it to no other service. It says who is at
// an address, and gives nobody any authority: what such a machine may be sent is decided where it is sent.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The broker's kept value of this name (Encoding/DeviceKeys.h has the others).
inline constexpr Crypto::Hash256 KEPT_KNOWN_MACHINES{6};

inline constexpr std::uint16_t KNOWN_MACHINES_VERSION = 1;
/// As many as the session has connections for (Session/PeerName.h), so that none of them is kept out by the others.
inline constexpr std::size_t KNOWN_MACHINES_MAX = 16;
inline constexpr std::size_t KNOWN_MACHINES_BYTES_MAX = std::size_t{128} * 1024;

struct KnownMachine
{
  KeyGroup keys; // which it signs with, and whose name is the machine's
  PeerAddress address;

  bool operator==(const KnownMachine&) const = default;
};

struct KnownMachines
{
  std::vector<KnownMachine> machines; // in ascending order of the names of their keys, each once

  bool operator==(const KnownMachines&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKnownMachines(const KnownMachines& _machines) noexcept;
[[nodiscard]] std::expected<KnownMachines, EncodingFault> ReadKnownMachines(std::span<const std::uint8_t> _bytes) noexcept;

/// The devices that a machine was told are suspended when it joined by a code, before it could check that itself
/// (ADR-125). Kept by the commit that made it a device, and forgotten after its first sync with the device that told it.
inline constexpr Crypto::Hash256 KEPT_WITHHELD_DEVICES{9}; // 7 and 8 are backup's

inline constexpr std::uint16_t WITHHELD_DEVICES_VERSION = 1;
inline constexpr std::size_t WITHHELD_DEVICES_MAX = 256;
inline constexpr std::size_t WITHHELD_DEVICES_BYTES_MAX = std::size_t{16} * 1024;

struct WithheldDevices
{
  Crypto::Hash256 teller{};             // the device that handed the log over: a round with it ends the list
  std::vector<Crypto::Hash256> devices; // in ascending order, each once, and at least one

  bool operator==(const WithheldDevices&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteWithheldDevices(const WithheldDevices& _devices) noexcept;
[[nodiscard]] std::expected<WithheldDevices, EncodingFault> ReadWithheldDevices(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
