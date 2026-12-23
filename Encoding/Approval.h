// Encoding/Approval.h
//
// What you approved with a root key and a device of yours recorded (ADR-041, ADR-086), and what takes it back. Each is
// named by the hash of its bytes, with HashKind::Approval and HashKind::Withdrawal.
//
// An approval bears two signatures, both over its name: by the root key it names, and by the working key of the device
// that decides the task. The kind of the hash is its own, so a signature that was given for an approval never passes for
// one on a key event.
//
// A withdrawal names what it ends, by name and for good. So it says the same whenever it arrives, before what it ends or
// after, once or twice, and there is no order between the two to be kept.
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
inline constexpr std::size_t WITHDRAWN_NAMES_MAX = 256;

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

/// A new kind of approval goes at the end, with a new version.
using ApprovalBody = std::variant<AllowHosting, MarkNotSensitive, AllowSpending>;

struct Approval
{
  Crypto::Hash256 task{};
  Crypto::Hash256 approvedBy{}; // NameOf the root key
  SigningDevice signer;         // the device that decides the task
  LogPosition position;
  std::uint64_t issuedAtNanoseconds = 0;
  ApprovalBody body;

  bool operator==(const Approval&) const = default;
};

/// Ends approvals and hosting decisions.
struct ApprovalWithdrawal
{
  SigningDevice signer;
  std::vector<Crypto::Hash256> names; // in ascending order

  bool operator==(const ApprovalWithdrawal&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteApproval(const Approval& _approval) noexcept;
[[nodiscard]] std::expected<Approval, EncodingFault> ReadApproval(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteApprovalWithdrawal(const ApprovalWithdrawal& _withdrawal) noexcept;
[[nodiscard]] std::expected<ApprovalWithdrawal, EncodingFault> ReadApprovalWithdrawal(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
