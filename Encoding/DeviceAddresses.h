// Encoding/DeviceAddresses.h
//
// Where this device looks for your other devices (ADR-140). An address is a hint and never a right: whoever answers
// there has to prove in the session's handshake that it is the device, and a wrong address costs one try.
//
// For each device it keeps where a session last proved that device to be, or what the person typed for it, and beside
// that a few addresses that other devices passed on. What was passed on never takes the place of what this device saw
// itself.
//
// The object store keeps the record for the broker as a kept value, and shows it to no other service.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/PeerAddress.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The broker's kept value of this name (Encoding/DeviceKeys.h has the others).
inline constexpr Crypto::Hash256 KEPT_DEVICE_ADDRESSES{13};

inline constexpr std::uint16_t DEVICE_ADDRESSES_VERSION = 1;
/// Of how many devices addresses are kept (AGENTS.md R16). Devices beyond that are found when they dial.
inline constexpr std::size_t ADDRESSED_DEVICES_MAX = 256;
/// How many addresses that others passed on are kept for one device, each from another teller.
inline constexpr std::size_t HEARD_ADDRESSES_MAX = 2;
inline constexpr std::size_t DEVICE_ADDRESSES_BYTES_MAX = std::size_t{64} * 1024;

/// An address that another device passed on.
struct HeardAddress
{
  Crypto::Hash256 teller{}; // the device that said it, which may be the device itself
  PeerAddress address;

  bool operator==(const HeardAddress&) const = default;
};

struct AddressesOfDevice
{
  Crypto::Hash256 device{};
  std::vector<PeerAddress> seen;   // none or one: where a session proved it last, or what the person typed for it
  std::vector<HeardAddress> heard; // the newest first, each teller once, at most HEARD_ADDRESSES_MAX

  bool operator==(const AddressesOfDevice&) const = default;
};

struct DeviceAddresses
{
  std::vector<AddressesOfDevice> devices; // in ascending order of the devices, each once and none without an address

  bool operator==(const DeviceAddresses&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceAddresses(const DeviceAddresses& _addresses) noexcept;
[[nodiscard]] std::expected<DeviceAddresses, EncodingFault> ReadDeviceAddresses(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
