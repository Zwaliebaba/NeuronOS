// Encoding/CallRecord.h
//
// A call, on a channel between two processes and in a datagram between two machines (Design/Components.md, "What a
// call carries"). The two differ in how they name a capability, and a call that leaves the machine also says who
// signs it, for which machine, when, and how long is left. On a channel the time left is in the channel's own framing.
//
// A call to another machine is signed, one by one: the first send of an intent over its link (Encoding/SigningChain.h),
// and any other over HashOf(HashKind::Call, its bytes). Tokens are named by hash
// and travel beside the call in a Credentials record, when the receiver does not have them yet.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/SigningChain.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t CALL_RECORD_VERSION = 1;
inline constexpr std::uint16_t REQUEST_VERSION = 1;
inline constexpr std::size_t CALL_RECORD_BYTES_MAX = std::size_t{16} * 1024 * 1024;
inline constexpr std::size_t CALL_HANDLES_MAX = 1024;

/// An operation its interface declares free of side effects.
struct ReadPurpose
{
  bool operator==(const ReadPurpose&) const = default;
};

/// The first time an intent is sent.
struct FirstSend
{
  Crypto::Hash256 intent{};
  std::uint64_t endsAtNanoseconds = 0; // when it must no longer be started, on the receiver's clock

  bool operator==(const FirstSend&) const = default;
};

/// Every later time, with the same intent and the same end.
struct Retry
{
  Crypto::Hash256 intent{};
  std::uint64_t endsAtNanoseconds = 0;

  bool operator==(const Retry&) const = default;
};

using CallPurpose = std::variant<ReadPurpose, FirstSend, Retry>;

/// What the caller asks of a result (Design/Failure.md, "Evidence for results").
enum class EvidencePolicy : std::uint8_t
{
  Yours = 1,
  Attested = 2,
  Signed = 3
};

/// On a channel a capability is a number in the runtime's table for the instance, and never zero.
struct ChannelRoute
{
  std::uint64_t handle = 0;
  std::vector<std::uint64_t> passedHandles; // beside the values, in the order the interface lists them

  bool operator==(const ChannelRoute&) const = default;
};

/// Between machines a capability is the object it is for and what was delegated. A device that exercises authority of
/// its own names no delegation.
struct RemoteCapability
{
  Crypto::Hash256 object{};
  std::optional<Delegation> delegation;

  bool operator==(const RemoteCapability&) const = default;
};

struct MachineRoute
{
  SigningDevice signer;
  std::optional<ChainPlace> place; // of the first send of an intent, which is a link of the signer's chain, and of nothing else
  LogPosition position;
  Crypto::Hash256 receiver{}; // the machine this call is for, and no other
  std::uint64_t signedAtNanoseconds = 0;
  std::uint64_t timeLeftNanoseconds = 0; // of the caller's deadline; never zero
  std::uint32_t answerBytesMax = 0;
  RemoteCapability capability;
  std::vector<RemoteCapability> passedHandles;

  bool operator==(const MachineRoute&) const = default;
};

struct CallRecord
{
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0; // its place in the interface, from zero
  CallPurpose purpose;
  EvidencePolicy evidence = EvidencePolicy::Yours;
  std::variant<ChannelRoute, MachineRoute> route;
  std::vector<std::uint8_t> values; // in the interface's own encoding, which the runtime reads

  bool operator==(const CallRecord&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteCallRecord(const CallRecord& _call) noexcept;
[[nodiscard]] std::expected<CallRecord, EncodingFault> ReadCallRecord(std::span<const std::uint8_t> _bytes) noexcept;

/// What a receiver keeps beside an intent to tell a retry from another request under the same intent: a hash over what
/// is asked, namely the interface, the operation, the evidence, the objects named and the values. It leaves out what
/// a retry may change: the time left, when and under which certificate it was signed, and which tokens it cites,
/// since a token is renewed. Only a call to another machine has one; any other is refused as a Contradiction.
[[nodiscard]] std::expected<Crypto::Hash256, EncodingFault> FingerprintOf(const CallRecord& _call) noexcept;

/// The intent of a call made while another is served: the parent's intent and which of its calls this is, counted from
/// zero. The same work run again asks under the same intents (AGENTS.md R22).
[[nodiscard]] Crypto::Hash256 DeriveIntent(const Crypto::Hash256& _parentIntent, std::uint64_t _callIndex) noexcept;

} // namespace Neuron::Encoding
