// Encoding/Approval.h
//
// What you approved with a root key and a device of yours recorded (ADR-041, ADR-086), and what takes it back. Each is
// named by the hash of its bytes, with HashKind::Approval and HashKind::Withdrawal.
//
// An approval bears two signatures, both over its name: by the root key it names, and by the working key of the device
// that decides the task. The kind of the hash is its own, so a signature that was given for an approval never passes for
// one on a key event.
//
// A withdrawal says what it is about, and ends everything about that matter that does not name it among those it was
// given after: what the device that made it had heard of, and what it had not. No date decides. Only whoever held the
// withdrawal can have named it, so what names it was given in knowledge of it, and everything else was given before it or
// without knowing, and then nothing is allowed. So a withdrawal says the same whenever it arrives, before what it ends or
// after, once or twice, and whatever any clock said.
//
// A device numbers its withdrawals about one matter. The one with the greatest number stands for all of them, so only
// that one is held and has to be named. Numbers of two devices are never compared.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t APPROVAL_VERSION = 1;
inline constexpr std::size_t APPROVAL_BYTES_MAX = std::size_t{16} * 1024;

inline constexpr std::uint16_t WITHDRAWAL_VERSION = 1;
inline constexpr std::size_t WITHDRAWAL_BYTES_MAX = std::size_t{16} * 1024;

/// What one approval may let a node host: an active object with its app, say, for which you touch the key once.
inline constexpr std::size_t APPROVED_OBJECTS_MAX = 64;

/// A node on your premises may host these objects of a sensitive task, until the approval ends.
struct AllowHosting
{
  Crypto::Hash256 host{};
  std::vector<Crypto::Hash256> objects; // in ascending order
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const AllowHosting&) const = default;
};

/// The task is not sensitive, with everything it ever held. It has no end of its own: the task is sensitive again once
/// this is withdrawn.
struct MarkNotSensitive
{
  bool operator==(const MarkNotSensitive&) const = default;
};

/// A new kind of approval goes at the end, with a new version.
using ApprovalBody = std::variant<AllowHosting, MarkNotSensitive>;

struct Approval
{
  Crypto::Hash256 task{};
  Crypto::Hash256 approvedBy{}; // NameOf the root key
  SigningDevice signer;         // the device that decides the task
  LogPosition position;
  std::uint64_t issuedAtNanoseconds = 0;
  GivenAfter after;
  ApprovalBody body;

  bool operator==(const Approval&) const = default;
};

/// The task is sensitive: ends every approval that marked it not sensitive.
struct TaskIsSensitive
{
  Crypto::Hash256 task{};

  bool operator==(const TaskIsSensitive&) const = default;
};

/// The device hosts the object no more: ends every decision that it does, with their renewals, and every approval that
/// lets it, each as a whole.
struct ObjectIsStopped
{
  Crypto::Hash256 object{};
  Crypto::Hash256 host{};

  bool operator==(const ObjectIsStopped&) const = default;
};

/// What a withdrawal is about. A new kind goes at the end, with a new version.
using WithdrawnMatter = std::variant<TaskIsSensitive, ObjectIsStopped>;

/// Ends approvals and hosting decisions.
struct ApprovalWithdrawal
{
  SigningDevice signer;
  /// Greater than that of every withdrawal about this matter that its device made before. From 1.
  std::uint64_t number = 0;
  /// Random. Without it a withdrawal's name could be worked out before it is made, and a deciding device that was taken
  /// over could have an approval name the withdrawals to come.
  Crypto::Hash256 salt{};
  /// When its device says it was made. It is there to be shown, and decides nothing about what is ended.
  std::uint64_t issuedAtNanoseconds = 0;
  WithdrawnMatter matter;

  bool operator==(const ApprovalWithdrawal&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteApproval(const Approval& _approval) noexcept;
[[nodiscard]] std::expected<Approval, EncodingFault> ReadApproval(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteApprovalWithdrawal(const ApprovalWithdrawal& _withdrawal) noexcept;
[[nodiscard]] std::expected<ApprovalWithdrawal, EncodingFault> ReadApprovalWithdrawal(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
