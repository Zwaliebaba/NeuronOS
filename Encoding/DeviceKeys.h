// Encoding/DeviceKeys.h
//
// What the identity broker has to know before it can check anything, and what it signs with (ADR-050): which identity
// this device belongs to, which device it is, and its keys. The object store keeps the record for the broker as a kept
// value, and shows it to no other service. The fixture tool writes it, and the broker reads it when it starts.
//
// The identity's name here is where all trust begins: a key-event log counts only if it starts with that event.
//
// The first stage has no key hardware, so nothing can seal the secrets, and the record says so: its sealing is Open.
// That is for fixture keys and for nothing else. A real secret waits for a sealing that is not (Design/Identity.md,
// "Keys, signatures and algorithms").
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

// The names of the broker's kept values: a number, and zeros. No other name is the broker's (ADR-050).
inline constexpr Crypto::Hash256 KEPT_DEVICE_KEYS{1};
inline constexpr Crypto::Hash256 KEPT_TIME_FLOOR{2};
// 3 and 4 are the owner's boxes (Encoding/OwnerRequest.h), and 6 is the machines that are known by their keys
// (Encoding/KnownMachines.h).
inline constexpr Crypto::Hash256 KEPT_MACHINE_KEYS{5};
// 15 is the standing key of a device that has a lock (ADR-144). It is the one secret that is kept outside the lock
// record, because a locked device has to sign with it.
inline constexpr Crypto::Hash256 KEPT_STANDING_KEYS{15};
// 16 is the news this device has locked for (ADR-144): the suspensions and removals of itself that it was told or
// found, so that it locks once for each and can be unlocked after.
inline constexpr Crypto::Hash256 KEPT_NEWS_LOCKED_FOR{16};

inline constexpr std::uint16_t DEVICE_KEYS_VERSION = 2;
inline constexpr std::size_t DEVICE_KEYS_BYTES_MAX = 4096;
inline constexpr std::uint16_t MACHINE_KEYS_VERSION = 1;
inline constexpr std::uint16_t STANDING_KEYS_VERSION = 1;
inline constexpr std::size_t STANDING_KEYS_BYTES_MAX = std::size_t{64} * 1024;
/// As large as a StandingCertificate and a SignatureRecord may be (Encoding/StandingCertificate.h, Encoding/SigningChain.h).
inline constexpr std::size_t STANDING_KEYS_PART_BYTES_MAX = std::size_t{16} * 1024;
inline constexpr std::uint16_t NEWS_LOCKED_FOR_VERSION = 1;
inline constexpr std::size_t NEWS_LOCKED_FOR_MAX = 64;
inline constexpr std::size_t NEWS_LOCKED_FOR_BYTES_MAX = 4096;
inline constexpr std::uint16_t TIME_FLOOR_VERSION = 1;
inline constexpr std::size_t TIME_FLOOR_BYTES_MAX = 32;

/// The largest secret a signing key is made from: SLH-DSA's has 128 bytes, and Ed25519's 32.
inline constexpr std::size_t SIGNING_SECRET_BYTES_MAX = 128;

/// How the secrets are kept from whoever can read the store.
enum class KeySealing : std::uint8_t
{
  Open = 1 // not at all: for fixture keys
};

/// What a signing key is made from. It wipes itself, so it is moved nowhere that does not (AGENTS.md R15).
struct SigningSecret
{
  std::uint32_t algorithm = 0;
  std::uint32_t byteCount = 0;
  std::array<std::uint8_t, SIGNING_SECRET_BYTES_MAX> bytes{};

  SigningSecret() = default;
  /// Takes at most SIGNING_SECRET_BYTES_MAX bytes. More make a secret that no record holds.
  SigningSecret(std::uint32_t _algorithm, std::span<const std::uint8_t> _bytes) noexcept;
  SigningSecret(const SigningSecret&) = default;
  SigningSecret& operator=(const SigningSecret&) = default;
  ~SigningSecret();

  /// Not in constant time: for tests, and for nothing that decides over a secret.
  bool operator==(const SigningSecret&) const = default;

  [[nodiscard]] std::span<const std::uint8_t> Bytes() const noexcept;
};

/// R8: a public aggregate, so plain fields.
struct DeviceKeys
{
  KeySealing sealing = KeySealing::Open;
  Crypto::Hash256 identity{};    // the inception event
  Crypto::Hash256 device{};      // the event that added this device
  Crypto::Hash256 certificate{}; // of the working key
  /// One for each key of the group the device was added with, in ascending order of algorithm.
  std::vector<SigningSecret> deviceKeys;
  /// One for each key of the group the certificate names, in the same order.
  std::vector<SigningSecret> workingKeys;
  /// One for each key of the group the device unwraps with, in the same order: what the private key is made from
  /// (ADR-072). The type's name is older than this use of it.
  std::vector<SigningSecret> unwrappingKeys;

  bool operator==(const DeviceKeys&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteDeviceKeys(const DeviceKeys& _keys) noexcept;
[[nodiscard]] std::expected<DeviceKeys, EncodingFault> ReadDeviceKeys(std::span<const std::uint8_t> _bytes) noexcept;

/// The keys of a machine that is no device of anyone's yet (ADR-125): the ones it asks to be added with. It has no
/// identity, no place in a log and no working key, so the record names none. Once the machine is a device its keys
/// are in a DeviceKeys record, and this one is forgotten in the same commit.
struct MachineKeys
{
  KeySealing sealing = KeySealing::Open;
  /// One for each key of the group the machine signs with, in ascending order of algorithm.
  std::vector<SigningSecret> signingKeys;
  /// One for each key of the group it unwraps with, in the same order.
  std::vector<SigningSecret> unwrappingKeys;

  bool operator==(const MachineKeys&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteMachineKeys(const MachineKeys& _keys) noexcept;
[[nodiscard]] std::expected<MachineKeys, EncodingFault> ReadMachineKeys(std::span<const std::uint8_t> _bytes) noexcept;

/// The standing key of a device, as it is kept in the clear beside the lock record (ADR-144): what a locked device
/// proves its sessions with. Whoever reads the store has it, and it is worth a locked device's sessions and nothing
/// else. The certificate of the working key that signed for it is with the store's credentials, by its name.
struct StandingKeys
{
  std::vector<std::uint8_t> certificate; // a StandingCertificate
  std::vector<std::uint8_t> signatures;  // the SignatureRecord of the working key over it
  /// One for each key of the group the certificate names, in the same order.
  std::vector<SigningSecret> secrets;

  bool operator==(const StandingKeys&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteStandingKeys(const StandingKeys& _keys) noexcept;
[[nodiscard]] std::expected<StandingKeys, EncodingFault> ReadStandingKeys(std::span<const std::uint8_t> _bytes) noexcept;

/// The key events a device has locked for, by name: suspensions and removals of itself (ADR-144). A device that a
/// person unlocked locks when it learns of one, once, and is not locked by the same news again. The oldest makes way
/// for a new one when the list is full, and then that old one locks the device once more if it is told again.
struct NewsLockedFor
{
  std::vector<Crypto::Hash256> events; // oldest first, 1 to NEWS_LOCKED_FOR_MAX

  bool operator==(const NewsLockedFor&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteNewsLockedFor(const NewsLockedFor& _news) noexcept;
[[nodiscard]] std::expected<NewsLockedFor, EncodingFault> ReadNewsLockedFor(std::span<const std::uint8_t> _bytes) noexcept;

/// The time floor as it was last made durable (Design/Identity.md, "When a suspension bites").
struct TimeFloor
{
  std::uint64_t timeNanoseconds = 0; // since 1970-01-01 00:00 UTC, never zero
  /// The latest time that a lowering which was carried out states, or zero. A lowering is done once, and only one
  /// that states a later time is done after it: done again at every start, it would undo whatever raised the floor since.
  std::uint64_t loweredToNanoseconds = 0;

  bool operator==(const TimeFloor&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteTimeFloor(const TimeFloor& _floor) noexcept;
[[nodiscard]] std::expected<TimeFloor, EncodingFault> ReadTimeFloor(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
