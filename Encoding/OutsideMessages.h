// Encoding/OutsideMessages.h
//
// What a device of yours and a machine that is not yours say to each other (ADR-092, ADR-093): the device's question, and
// the machine's signed statement that answers it. In the first design every such machine is a mock.
//
// A question names no task, no caller, no decision and no device. The machine has no use for them, and what it is told
// it keeps. A statement is the word of the machine that signed it, and proves nothing beyond who said it: what is checked
// of it, and where, is in BrokerCore/OutsideMachines.h and BrokerCore/CallSending.h.
//
// Work for untrusted compute has no message of its own. It is an order's fields, at an interface that is defined here,
// so that the export decision names what leaves and the egress check sees all of it (AGENTS.md R23).
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Effect.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/RegionName.h"
#include "PCode/ComponentShape.h"
#include "PCode/Outcome.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t OUTSIDE_QUESTION_VERSION = 1;
inline constexpr std::uint16_t OUTSIDE_STATEMENT_VERSION = 1;
inline constexpr std::uint16_t RUN_TERMS_VERSION = 1;

/// The answers a component was given while it ran on such a machine, with what it asked.
inline constexpr std::size_t RECORDED_ANSWERS_MAX = 64;
inline constexpr std::size_t RECORDED_BYTES_MAX = std::size_t{16} * 1024; // of one call's values, and of one answer's

inline constexpr std::size_t OUTSIDE_QUESTION_BYTES_MAX = EFFECT_ORDER_BYTES_MAX + 1024;
inline constexpr std::size_t OUTSIDE_STATEMENT_BYTES_MAX =
  RECEIPT_BYTES_MAX + (RECORDED_ANSWERS_MAX * ((2 * RECORDED_BYTES_MAX) + 64)) + 1024;

using OutsideRandom = std::array<std::uint8_t, 32>;

// ── What a device asks ──

/// Of an effect: the key the machine is to know it again by, and until when it may be sent.
struct OutsideIntent
{
  Crypto::Hash256 name{};
  std::uint64_t endsAtNanoseconds = 0;

  bool operator==(const OutsideIntent&) const = default;
};

/// Do this. Without an intent it changes nothing there, whatever it is asked for.
struct OutsideOrder
{
  std::optional<OutsideIntent> intent;
  std::uint32_t operation = 0;
  std::uint64_t costMicrocentsMax = 0; // the most it may spend; zero without an intent
  std::vector<OrderField> fields;      // in ascending order of their numbers, each once

  bool operator==(const OutsideOrder&) const = default;
};

/// What became of an intent. It starts nothing.
struct OutsideLookUp
{
  OutsideIntent intent;

  bool operator==(const OutsideLookUp&) const = default;
};

struct OutsideQuestion
{
  Crypto::Hash256 destination{}; // the machine that is asked, by its keys
  OutsideRandom random{};        // new with every question, so that no answer fits two
  Crypto::Hash256 interfaceHash{};
  std::variant<OutsideOrder, OutsideLookUp> asked;

  bool operator==(const OutsideQuestion&) const = default;
};

// ── What the machine answers ──

/// A call that a component made while it ran, and the answer it was given.
struct RecordedAnswer
{
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  std::vector<std::uint8_t> values;
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::vector<std::uint8_t> results; // only where the outcome's effect is done

  bool operator==(const RecordedAnswer&) const = default;
};

/// To an order, the outcome is what became of it. To a lookup it is what became of the intent: *done*; *not committed* with
/// the detail NeverHappened, by which the machine also promises to refuse the intent from then on; and anything else
/// is that it can't say.
struct OutsideStatement
{
  Crypto::Hash256 machine{};           // who says it
  Crypto::Hash256 question{};          // OutsideQuestionName of what it answers
  RegionName region;                   // where it says it is
  std::uint64_t saidAtNanoseconds = 0; // by its own clock, which nobody checks
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::uint64_t spentMicrocents = 0;
  std::optional<Crypto::Hash256> component; // that it says it ran
  std::vector<std::uint8_t> result;         // or, of an effect, the receipt
  std::vector<RecordedAnswer> answers;      // in the order of the calls; none where no component ran

  bool operator==(const OutsideStatement&) const = default;
};

// ── Running a component ──

/// The interface that untrusted compute runs components by. No component exports it.
[[nodiscard]] Crypto::Hash256 RunInterface() noexcept;

/// Its one operation, and that operation's fields: a component's bytes, the RunTerms, and the values of the call.
inline constexpr std::uint32_t RUN_OPERATION = 0;
inline constexpr std::uint32_t RUN_COMPONENT_FIELD = 0;
inline constexpr std::uint32_t RUN_TERMS_FIELD = 1;
inline constexpr std::uint32_t RUN_VALUES_FIELD = 2;
inline constexpr std::size_t RUN_FIELD_COUNT = 3;

inline constexpr std::size_t ANSWERED_INTERFACES_MAX = 16;

struct RunTerms
{
  Crypto::Hash256 interfaceHash{}; // that the component exports
  std::uint32_t operation = 0;
  /// The interfaces whose calls the machine may answer by itself. What it answers is its word: a result that rests on
  /// it is told apart from one that rests on the values alone (PCode::Detail::RestsOnItsWord).
  std::vector<Crypto::Hash256> answeredThere; // in ascending order, each once
  /// What the manifest of the component's app says of it. Where the result is checked here, an instance holds the component
  /// against it, so that the runtime takes none apart (ADR-142). It tells the machine nothing that the component doesn't.
  PCode::ComponentShape shape;

  bool operator==(const RunTerms&) const = default;
};

/// Room for the largest shape there is.
inline constexpr std::size_t RUN_TERMS_BYTES_MAX = std::size_t{80} * 1024;

[[nodiscard]] Crypto::Hash256 OutsideQuestionName(std::span<const std::uint8_t> _question) noexcept;
/// What the machine's keys sign.
[[nodiscard]] Crypto::Hash256 OutsideStatementName(std::span<const std::uint8_t> _statement) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideQuestion(const OutsideQuestion& _question) noexcept;
[[nodiscard]] std::expected<OutsideQuestion, EncodingFault> ReadOutsideQuestion(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteOutsideStatement(const OutsideStatement& _statement) noexcept;
[[nodiscard]] std::expected<OutsideStatement, EncodingFault> ReadOutsideStatement(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRunTerms(const RunTerms& _terms) noexcept;
[[nodiscard]] std::expected<RunTerms, EncodingFault> ReadRunTerms(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
