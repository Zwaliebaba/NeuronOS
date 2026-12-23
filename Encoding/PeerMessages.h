// Encoding/PeerMessages.h
//
// What the identity brokers of two machines say to each other inside a session (ADR-110): a call with what it takes to
// check it, or a message of one object store to the other, and the answer to each. The session carries one of these as
// a request's bytes or an answer's, and reads none of it.
//
// None of this is signed as a whole. What a call claims is signed in the call, and what comes with it is checked item
// by item. So these records say what is to be looked at, and prove nothing.
#pragma once

#include "Encoding/AnswerRecord.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Credentials.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Keys.h"
#include "Encoding/ServiceParts.h"
#include "Encoding/SigningChain.h"
#include "PCode/Outcome.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t PEER_MESSAGE_VERSION = 1;
/// The largest call that is sent to another machine, and its answer: the values, and room for what is named beside them.
inline constexpr std::size_t PEER_CALL_BYTES_MAX = REMOTE_VALUES_BYTES_MAX + std::size_t{256} * 1024;
/// The largest of them all, which is a message of the object stores.
inline constexpr std::size_t PEER_MESSAGE_BYTES_MAX = SYNC_BYTES_MAX + 1024;

/// A call, as CallRecord.h has it with a MachineRoute. The signature is over the call's name, or for the first send of an
/// intent over its link, so the place stands here too: whoever checks the signature can do that before it reads the call.
struct PeerCall
{
  std::optional<ChainPlace> place;       // the call's own
  std::vector<std::uint8_t> call;        // a CallRecord
  std::vector<std::uint8_t> signatures;  // the SignatureRecord over it
  std::vector<std::uint8_t> credentials; // a Credentials record: what the call names

  bool operator==(const PeerCall&) const = default;
};

/// From one object store to the other, and opaque here.
struct PeerSync
{
  std::uint64_t timeLeftNanoseconds = 0; // of the asker's deadline; never zero
  std::vector<std::uint8_t> message;

  bool operator==(const PeerSync&) const = default;
};

/// Asks a home device for the key of an epoch, wrapped for the asker (ADR-072; Design/Objects.md, "What the algorithms
/// must give"). It says nothing of who asks: the session does, and the wrap opens for that device's key alone.
struct PeerKeyAsk
{
  Crypto::Hash256 object{};
  Crypto::Hash256 epoch{};

  bool operator==(const PeerKeyAsk&) const = default;
};

using PeerRequest = std::variant<PeerCall, PeerSync, PeerKeyAsk>;

struct PeerCallAnswer
{
  std::vector<std::uint8_t> answer;      // an AnswerRecord with MachineResults
  std::vector<std::uint8_t> credentials; // a Credentials record: what the handles that come back name

  bool operator==(const PeerCallAnswer&) const = default;
};

struct PeerSyncAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;          // a ServiceDetail or a PCode::Detail
  std::vector<std::uint8_t> message; // empty unless the outcome is Done

  bool operator==(const PeerSyncAnswer&) const = default;
};

struct PeerKeyAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;        // a ServiceDetail or a PCode::Detail
  std::vector<std::uint8_t> grant; // a KeyGrant; empty unless the outcome is Done

  bool operator==(const PeerKeyAnswer&) const = default;
};

/// In the order of the requests: an answer of another kind is no answer.
using PeerAnswer = std::variant<PeerCallAnswer, PeerSyncAnswer, PeerKeyAnswer>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WritePeerRequest(const PeerRequest& _request) noexcept;
[[nodiscard]] std::expected<PeerRequest, EncodingFault> ReadPeerRequest(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WritePeerAnswer(const PeerAnswer& _answer) noexcept;
[[nodiscard]] std::expected<PeerAnswer, EncodingFault> ReadPeerAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
