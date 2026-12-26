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
// given after: what the device that made it had heard of, and what it had not. No date decides, and a withdrawal bears
// none. Only whoever held the withdrawal can have named it, so what names it was given in knowledge of it, and everything
// else was given before it or without knowing, and then nothing is allowed. So a withdrawal says the same whenever it
// arrives, before what it ends or after, once or twice, and whatever any clock said.
//
// A device's new withdrawal about a matter names those of its own that it replaces. One that is replaced need not be
// named by what is given later. Two that did not know of each other both stand, whether a copied key, a store that was
// put back or anything else parted them, and both have to be named.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"
#include "Encoding/Token.h"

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

/// A principal may cause effects of one kind at one destination for the task, and spend up to an amount by all of them
/// together (Design/Workspace.md, "Approval"; ADR-089). The touch is for the approval, and not for each payment under it.
struct AllowSpending
{
  Principal who;
  std::uint8_t kind = 0; // an Encoding::EffectKind (Encoding/Effect.h), and never the one that only sends data
  Crypto::Hash256 destination{};
  std::uint64_t costMicrocentsMax = 0; // never zero: what spends nothing takes no root key
  std::uint64_t expiresAtNanoseconds = 0;

  bool operator==(const AllowSpending&) const = default;
};

/// A new kind of approval goes at the end, with a new version. AllowSpending joined version 1 before any release had
/// it (ADR-089).
using ApprovalBody = std::variant<AllowHosting, MarkNotSensitive, AllowSpending>;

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

/// The agent does nothing more: ends every delegation to it and every approval that names it, for good. It is the one matter
/// of which nothing that is given later counts, whatever it names (ADR-090).
struct AgentIsStopped
{
  Crypto::Hash256 agent{};

  bool operator==(const AgentIsStopped&) const = default;
};

/// What a withdrawal is about. A new kind goes at the end, with a new version. AgentIsStopped joined version 1 before any
/// release had it.
using WithdrawnMatter = std::variant<TaskIsSensitive, ObjectIsStopped, AgentIsStopped>;

/// How many of its device's earlier withdrawals about the matter one withdrawal may replace. A device that holds more of
/// its own than this, which takes a copied key, leaves the rest standing.
inline constexpr std::size_t WITHDRAWAL_REPLACES_MAX = 32;

/// Ends approvals and hosting decisions. It bears no date and no number: nothing in it can be compared with a clock.
struct ApprovalWithdrawal
{
  SigningDevice signer;
  /// Random. Without it a withdrawal's name could be worked out before it is made, and a deciding device that was taken
  /// over could have an approval name the withdrawals to come.
  Crypto::Hash256 salt{};
  WithdrawnMatter matter;
  /// The withdrawals about this matter that its device held of its own when it made this one. In ascending order.
  std::vector<Crypto::Hash256> replaces;

  bool operator==(const ApprovalWithdrawal&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteApproval(const Approval& _approval) noexcept;
[[nodiscard]] std::expected<Approval, EncodingFault> ReadApproval(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteApprovalWithdrawal(const ApprovalWithdrawal& _withdrawal) noexcept;
[[nodiscard]] std::expected<ApprovalWithdrawal, EncodingFault> ReadApprovalWithdrawal(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
