// Encoding/KeyEventShelf.h
//
// What the identity broker keeps of the key events that counted on this device and that an event of a root key then took
// away (ADR-148): one record for each root key that signed such events, with the events as they were signed.
//
// The object store keeps each record for the broker as a kept value, and shows it to no other service. A record gives
// nothing any standing: an event in it is checked as every key event is when the broker offers it to its log again.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// The broker's kept values of this number, one for each root key (Encoding/DeviceKeys.h has the others).
inline constexpr Crypto::Hash256 KEPT_KEY_EVENT_SHELF{18};

/// The name of the kept value for one root key: the key's name, with the shelf's number worked into its first byte. So
/// two keys never share one, and a key's name would have to be all but zero to meet another kept value's.
[[nodiscard]] constexpr Crypto::Hash256 KeptShelfName(const Crypto::Hash256& _rootKey) noexcept
{
  Crypto::Hash256 name = _rootKey;
  name[0] ^= KEPT_KEY_EVENT_SHELF[0];
  return name;
}

inline constexpr std::uint16_t KEY_EVENT_SHELF_VERSION = 1;
/// More events than a kept value has room for, whatever their size: the bytes are what bounds a shelf.
inline constexpr std::size_t KEY_EVENT_SHELF_EVENTS_MAX = 4096;
inline constexpr std::size_t KEY_EVENT_SHELF_BYTES_MAX = KEPT_BYTES_MAX;

struct KeyEventShelf
{
  std::vector<SignedRecord> events; // in the order in which they were kept, and at least one

  bool operator==(const KeyEventShelf&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyEventShelf(const KeyEventShelf& _shelf) noexcept;
[[nodiscard]] std::expected<KeyEventShelf, EncodingFault> ReadKeyEventShelf(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
