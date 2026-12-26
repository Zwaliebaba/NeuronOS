// Encoding/LockDesk.h
//
// What a person asks at the desk where a device is unlocked (ADR-144), by the owner's door (Encoding/OwnerRequest.h,
// desk 8), and what the broker answers. It is the one desk a locked broker serves.
#pragma once

#include "Encoding/DeviceLock.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t LOCK_REQUEST_VERSION = 1;
inline constexpr std::uint16_t LOCK_RESULT_VERSION = 1;
inline constexpr std::size_t LOCK_REQUEST_BYTES_MAX = 256;
inline constexpr std::size_t LOCK_RESULT_BYTES_MAX = 256;

/// How the lock stands, and which ways in it has.
struct AskLockState
{
  bool operator==(const AskLockState&) const = default;
};

/// What a person may type for a way in: a PIN of six digits or more, which may be any text (ADR-144).
inline constexpr std::size_t LOCK_TYPED_BYTES_MIN = 6;
inline constexpr std::size_t LOCK_TYPED_BYTES_MAX = 64;

/// Opens the lock by one way in. The request carries what the person typed for it, or nothing: never what a chip or a
/// security key answered, which the broker asks for itself and which neither the runtime nor the screen sees (ADR-146).
/// What comes of it is tried only against locks of the kind that is named. Where the device is not locked, nothing is
/// tried and the answer says how the lock stands.
struct AskUnlock
{
  DeviceLockKind kind = DeviceLockKind::StandIn;
  std::vector<std::uint8_t> typed; // nothing, or LOCK_TYPED_BYTES_MIN to LOCK_TYPED_BYTES_MAX. Whoever reads it wipes it

  bool operator==(const AskUnlock&) const = default;
};

using LockRequest = std::variant<AskLockState, AskUnlock>;

enum class LockStanding : std::uint8_t
{
  NoLock = 1,   // the machine's keys lie open in its store: there is nothing to unlock
  Unlocked = 2, // its keys are under a lock, which is open
  Locked = 3    // and which is shut: the broker has no key, signs nothing and serves nothing but this desk
};

struct LockStateShown
{
  LockStanding standing = LockStanding::NoLock;
  /// The kinds of the ways in, each once, in ascending order. None where there is no lock.
  std::vector<DeviceLockKind> waysIn;

  bool operator==(const LockStateShown&) const = default;
};

/// The lock opened. The broker goes on to read what it could not read locked, and serves when it has.
struct DeviceUnlocked
{
  bool operator==(const DeviceUnlocked&) const = default;
};

using LockResult = std::variant<LockStateShown, DeviceUnlocked>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLockRequest(const LockRequest& _request) noexcept;
[[nodiscard]] std::expected<LockRequest, EncodingFault> ReadLockRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteLockResult(const LockResult& _result) noexcept;
[[nodiscard]] std::expected<LockResult, EncodingFault> ReadLockResult(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
