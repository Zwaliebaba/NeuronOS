// Encoding/AnswerRecord.h
//
// What comes back from a call (Design/Components.md, "What a call carries"). It does not say which call it answers:
// the channel's framing does, or the session. It carries no evidence yet, because nothing runs on untrusted compute:
// evidence comes with a new version of this record.
#pragma once

#include "Encoding/CallRecord.h"
#include "Encoding/EncodingFault.h"
#include "PCode/Outcome.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t ANSWER_RECORD_VERSION = 1;
inline constexpr std::size_t ANSWER_RECORD_BYTES_MAX = CALL_RECORD_BYTES_MAX;

/// Handles that come back on a channel.
struct ChannelResults
{
  std::vector<std::uint64_t> handles;

  bool operator==(const ChannelResults&) const = default;
};

/// Capabilities that come back from another machine.
struct MachineResults
{
  std::vector<RemoteCapability> handles;

  bool operator==(const MachineResults&) const = default;
};

/// The effect stands in the record beside the outcome, and is the one PCode::EffectOf gives for it. Handles and
/// values come back only where the effect is done.
struct AnswerRecord
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  bool isWorkOwed = false; // the active object has kept an intent; only ever with Outcome::Done
  std::variant<ChannelResults, MachineResults> results;
  std::vector<std::uint8_t> values;

  bool operator==(const AnswerRecord&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAnswerRecord(const AnswerRecord& _answer) noexcept;
[[nodiscard]] std::expected<AnswerRecord, EncodingFault> ReadAnswerRecord(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
