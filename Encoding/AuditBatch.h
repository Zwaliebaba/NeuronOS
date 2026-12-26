// Encoding/AuditBatch.h
//
// What a device's broker writes into its audit log (Design/Workspace.md, "Audit trail"; ADR-091). The log is an object of
// AUDIT_LOG_OBJECT_TYPE that this device alone writes. Each version of it holds one batch, and all of them together are
// the log, so none is dropped for being old.
//
// A batch says which agent used what and how often, and what became of effects. It holds no argument and no answer.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/Effect.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Token.h"
#include "PCode/Outcome.h"

#include <compare>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t AUDIT_BATCH_VERSION = 1;
inline constexpr std::uint16_t AUDIT_MARK_VERSION = 1;
inline constexpr std::size_t AUDIT_BATCH_BYTES_MAX = std::size_t{512} * 1024;
inline constexpr std::size_t AUDIT_MARK_BYTES_MAX = 256;
/// The version of what a log's versions hold.
inline constexpr std::uint32_t AUDIT_CONTENT_VERSION = 1;

/// How long a batch stays open. What a device did later than this before it was last heard may not be written yet. A
/// guess: longer gives fewer versions, and more that a power cut can take.
inline constexpr std::uint64_t AUDIT_BATCH_NANOSECONDS = 600'000'000'000ULL;

inline constexpr std::size_t AUDIT_USES_MAX = 512;
inline constexpr std::size_t AUDIT_USES_PER_AGENT_MAX = 64;
inline constexpr std::size_t AUDIT_EFFECTS_MAX = 512;
inline constexpr std::size_t AUDIT_OTHERS_MAX = 64;

/// The broker's kept value that says where the log stands.
inline constexpr Crypto::Hash256 KEPT_AUDIT_MARK{14};

enum class AuditUseKind : std::uint8_t
{
  Read = 1,        // of an object's content, on this device
  Write = 2,       // a version of an object
  CallSent = 3,    // a call that left this device, or that this device served itself
  CallServed = 4,  // a call that this device was asked to serve
  EffectAsked = 5, // an effect, or whether data may leave, asked of this device as the one that decides the task
  DataSent = 6,    // data that an export decision let leave, sent from this device. The object is the destination
};

/// What was used, and what came of it.
struct AuditUseKey
{
  Crypto::Hash256 agent{};
  Crypto::Hash256 task{}; // of the agent
  AuditUseKind kind = AuditUseKind::Read;
  /// Zeros where the agent was not granted the object: it chose the name, and a log holds nothing of its choosing.
  Crypto::Hash256 object{};
  std::uint32_t operation = 0; // where the call was to the object's own interface, and otherwise zero
  std::uint32_t detail = 0;    // zero where it was let through, and else why it was not

  auto operator<=>(const AuditUseKey&) const = default;
};

struct AuditUse
{
  AuditUseKey key;
  std::uint64_t count = 0;
  std::uint64_t firstNanoseconds = 0; // on this device's clock
  std::uint64_t lastNanoseconds = 0;

  bool operator==(const AuditUse&) const = default;
};

/// An effect as it stood at one time. It has one row when it was about to be sent and one when it ended.
struct AuditEffect
{
  Crypto::Hash256 task{};
  Crypto::Hash256 intent{};
  Principal caller;
  Crypto::Hash256 fromDevice{}; // that asked for it
  EffectKind kind = EffectKind::Booking;
  Crypto::Hash256 destination{};
  Crypto::Hash256 approval{}; // zeros where there was none
  std::uint64_t reservedMicrocents = 0;
  std::uint64_t atNanoseconds = 0;
  JournalStep step = JournalStep::Dispatching;
  // Of one that ended:
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::uint64_t spentMicrocents = 0;

  bool operator==(const AuditEffect&) const = default;
};

/// A time of which nothing is known: this device stopped with a batch open. An agent may have worked in it.
struct AuditGap
{
  std::uint64_t sinceNanoseconds = 0;
  std::uint64_t untilNanoseconds = 0;

  bool operator==(const AuditGap&) const = default;
};

/// An agent with more different uses than a batch has room for: how many were counted beyond that.
struct AuditOverflow
{
  Crypto::Hash256 agent{};
  std::uint64_t count = 0;

  bool operator==(const AuditOverflow&) const = default;
};

struct AuditBatch
{
  std::uint64_t number = 0; // from one, and each is one more than the last, so that a missing one shows
  std::uint64_t openedAtNanoseconds = 0;
  std::uint64_t closedAtNanoseconds = 0; // no earlier, whatever the clock did
  std::optional<AuditGap> gap;           // before this batch
  std::vector<AuditUse> uses;            // in ascending order of their keys, each once
  std::vector<AuditEffect> effects;      // in the order they happened
  std::vector<AuditOverflow> others;     // in ascending order of the agents
  std::uint64_t uncounted = 0;           // uses, and rows of effects, for which there was not even room to say whose they were

  bool operator==(const AuditBatch&) const = default;
};

/// Where a device's log stands, as its broker keeps it. While `openSinceNanoseconds` is there, uses may have happened
/// that no batch tells of yet.
struct AuditMark
{
  std::optional<Crypto::Hash256> log; // its name, once it was created
  std::uint64_t nextNumber = 1;
  std::optional<Crypto::Hash256> lastChange;
  std::optional<std::uint64_t> openSinceNanoseconds;

  bool operator==(const AuditMark&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAuditBatch(const AuditBatch& _batch) noexcept;
[[nodiscard]] std::expected<AuditBatch, EncodingFault> ReadAuditBatch(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteAuditMark(const AuditMark& _mark) noexcept;
[[nodiscard]] std::expected<AuditMark, EncodingFault> ReadAuditMark(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
