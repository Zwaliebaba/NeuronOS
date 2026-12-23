// BrokerCore/BackupPermits.h
//
// Whether a storage node lets a machine read a holding that is on no list of it (ADR-082): the machine shows a permission
// that a root key of the holding's identity signed, and the node judges it against the key-event log it holds.
//
// This is the one place that says which keys the log lets in. A root key that stands is enough while the identity is not
// contested. While it is contested, a root key counts only together with the fallback key the log has committed to, and a
// fallback key that a switch has shown counts never again. That rule is the reviewer's, and the owner has not confirmed
// it yet (ADR-082, "Who may read once every device is lost").
#pragma once

#include "BrokerCore/KeyLog.h"
#include "Crypto/Hash256.h"
#include "Encoding/BackupMessages.h"

#include <cstdint>
#include <span>

namespace Neuron::BrokerCore
{

/// How long before its first moment a permission is taken, for a clock that runs behind the one it was made by.
inline constexpr std::uint64_t BACKUP_PERMIT_EARLY_NANOSECONDS = std::uint64_t{10} * 60 * 1'000'000'000;

enum class PermitVerdict : std::uint8_t
{
  Taken,
  /// Nothing shows that a root key of this identity signed it. The machine is told nothing, and its connection ends.
  Unknown,
  // A root key of the identity signed it, one that stands or once stood, so the machine may be told why not:
  TimeWrong, // its time is not now by the node's clock
  Contested, // the identity is contested, and the permission does not have what that asks for
  LogAtFault // the log as it is held can't be judged whole, so nobody is let in by it
};

struct PermitAsked
{
  std::span<const std::uint8_t> permit;
  std::span<const std::uint8_t> signatures; // a SignatureRecord over the permission's name
  Crypto::Hash256 node{};                   // the name of this node's keys
  Crypto::Hash256 reader{};                 // the name of the keys the asking machine showed for its session
  std::uint64_t nowNanoseconds = 0;         // the node's clock
};

/// The identity a permission names, if it is one for this node and this machine with a time of the allowed length. The
/// signatures are not looked at.
[[nodiscard]] const Encoding::BackupPermit* PermitFor(const Encoding::BackupPermit& _permit, const PermitAsked& _asked) noexcept;

/// Judges a permission that PermitFor let through against the log of the identity it names. It costs at most two
/// signature checks, and none when the signature names no key the log ever had as a root key.
[[nodiscard]] PermitVerdict JudgePermit(const KeyLog& _log, const Encoding::BackupPermit& _permit, const PermitAsked& _asked) noexcept;

/// Whether the log names the machine with these keys as a device that was removed.
[[nodiscard]] bool IsRemovedDevice(const KeyLog& _log, const Crypto::Hash256& _machine) noexcept;

} // namespace Neuron::BrokerCore
