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

/// How many root keys a mark names. Whoever makes more than these has the mark say only that there are more.
inline constexpr std::size_t SHELF_MARK_KEYS_MAX = 4;
inline constexpr std::size_t KEY_EVENT_SHELF_MARKS_MAX = 4096;

/// That a device was removed or suspended when the log lost the event that said so, in place of that event: of a
/// fixed size, whatever was signed and however often (ADR-148).
struct ShelfMark
{
  Crypto::Hash256 device{};
  bool wasRemoved = false;
  bool wasSuspended = false; // one of the two at least
  /// The root keys behind it, in ascending order: of a removal its signer, of a suspension the key that added the
  /// device that suspended.
  std::vector<Crypto::Hash256> keys{};
  bool hasMoreKeys = false; // and others, which found no place

  bool operator==(const ShelfMark&) const = default;
};

struct KeyEventShelf
{
  std::vector<SignedRecord> events; // in the order in which they were kept
  /// Of devices that this root key added, in ascending order of the devices. With `events`, at least one entry.
  std::vector<ShelfMark> marks{};

  bool operator==(const KeyEventShelf&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteKeyEventShelf(const KeyEventShelf& _shelf) noexcept;
[[nodiscard]] std::expected<KeyEventShelf, EncodingFault> ReadKeyEventShelf(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
