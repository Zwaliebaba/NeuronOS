// Encoding/Effect.h
//
// What leaves your devices for a machine that is not yours, and what you decided about it (Design/Execution.md,
// "Egress"; Design/Workspace.md, "The effects journal" and "Approval"; ADR-088, ADR-089).
//
// An order says what is to be sent: to which destination, by which operation of that destination's interface, and field
// by field. It is typed so that the identity broker can hold each field against what was decided, which it could not do
// with a stream of bytes. An order travels as the values of a call to the object of the task it belongs to
// (Encoding/CallRecord.h), so the call's signature, intent and fingerprint cover it.
//
// An export decision says which fields of a task may leave, and for where. The approval of an effect says who may cause
// which kind of effect there. The device that decides the task makes both when you ask it to, keeps them, and is asked
// each time something is to leave: neither is sent to your other devices as a credential, so no device acts on one it
// heard of long ago. Each is named by the hash of its bytes, and a withdrawal ends either by that name
// (Encoding/Approval.h). An approval that lets money be spent is an Approval with a root key's signature, and not one of
// these.
//
// A journal entry is what the deciding device keeps of one intent. It is that device's own and is sent nowhere.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/Token.h"
#include "PCode/Outcome.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t EFFECT_ORDER_VERSION = 1;
inline constexpr std::uint16_t EXPORT_DECISION_VERSION = 1;
inline constexpr std::uint16_t EFFECT_APPROVAL_VERSION = 1;
inline constexpr std::uint16_t JOURNAL_ENTRY_VERSION = 1;

inline constexpr std::size_t EFFECT_ORDER_BYTES_MAX = std::size_t{768} * 1024;
inline constexpr std::size_t EXPORT_DECISION_BYTES_MAX = std::size_t{16} * 1024;
inline constexpr std::size_t EFFECT_APPROVAL_BYTES_MAX = std::size_t{16} * 1024;
inline constexpr std::size_t JOURNAL_ENTRY_BYTES_MAX = std::size_t{1024} * 1024;

inline constexpr std::size_t ORDER_FIELDS_MAX = 256;
inline constexpr std::size_t EXPORTED_FIELDS_MAX = 1024;
inline constexpr std::size_t EXPORT_REGIONS_MAX = 64;
inline constexpr std::size_t RECEIPT_BYTES_MAX = std::size_t{128} * 1024;

/// The type of a task's object, whose order of writes on the deciding device is the task's effects journal (ADR-087,
/// ADR-088).
inline constexpr std::uint32_t TASK_OBJECT_TYPE = 3;
/// The version of what a journal's write holds: nothing but the intent its change names, so its manifest has no chunk.
inline constexpr std::uint32_t JOURNAL_CONTENT_VERSION = 1;

/// The operations of the interface a task's object is called by. The device that decides the task serves them, and no
/// component does.
///
/// The first carries out the order in the values, once for its intent, and answers with what the destination said. An
/// order that only sends data is not carried out there: the broker of the device that holds the data asks with the
/// second operation, whose values are the order without the bytes of its fields and whose answer is an ExportPermit, and
/// sends the data itself.
///
/// The others are yours to ask, at the device that decides the task and from that device alone. The third takes an
/// ExportDecision and the fourth an EffectApproval, and each answers with the name it is kept under. The fifth ends
/// either, by that name, for good. The sixth answers with the SpendingTotal kept under a name. The seventh says that
/// nothing the device that decided before this one may have sent has to be waited for (ADR-088).
inline constexpr std::uint32_t EFFECT_OPERATION = 0;
inline constexpr std::uint32_t EXPORT_OPERATION = 1;
inline constexpr std::uint32_t DECIDE_EXPORT_OPERATION = 2;
inline constexpr std::uint32_t APPROVE_EFFECT_OPERATION = 3;
inline constexpr std::uint32_t END_DECISION_OPERATION = 4;
inline constexpr std::uint32_t TOTAL_OPERATION = 5;
inline constexpr std::uint32_t ACCEPT_GAP_OPERATION = 6;

/// What is done outside (Design/Workspace.md, "Approval").
enum class EffectKind : std::uint8_t
{
  SendData = 1, // to untrusted compute, a cloud model included: it leaves from the device that sends it, and changes nothing there
  Booking = 2,
  Message = 3,
  Payment = 4
};

struct OrderField
{
  std::uint32_t number = 0; // its place in the operation's parameters, from zero
  std::vector<std::uint8_t> bytes;

  bool operator==(const OrderField&) const = default;
};

struct EffectOrder
{
  Principal caller; // who asks: an instance of the task on the device that sends the call, or that device itself
  EffectKind kind = EffectKind::SendData;
  Crypto::Hash256 destination{};
  Crypto::Hash256 interfaceHash{}; // of the destination's interface
  std::uint32_t operation = 0;
  std::uint64_t costMicrocentsMax = 0; // the most it may spend; zero where it spends nothing
  Crypto::Hash256 decision{};          // the export decision that lets its fields leave, by name
  std::optional<Crypto::Hash256> approval; // what lets the caller cause it: an EffectApproval or, to spend, an Approval
  std::vector<OrderField> fields;      // in ascending order of their numbers, each once

  bool operator==(const EffectOrder&) const = default;
};

struct ExportedField
{
  std::uint32_t operation = 0;
  std::uint32_t field = 0;

  auto operator<=>(const ExportedField&) const = default;
};

/// These fields of a task that is not sensitive may be sent to this destination while it is in one of these regions.
struct ExportDecision
{
  Crypto::Hash256 task{};
  Crypto::Hash256 decidedBy{}; // the device that decides the task, and made this
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;
  Crypto::Hash256 destination{};
  std::vector<std::uint32_t> regions; // in ascending order, each once, and never zero
  Crypto::Hash256 interfaceHash{};
  std::vector<ExportedField> fields; // in ascending order, each once

  bool operator==(const ExportDecision&) const = default;
};

/// What the deciding device answers a device that asks whether data may leave: the decision that lets it, and until when
/// the asker may go by this answer without asking again.
struct ExportPermit
{
  Crypto::Hash256 decision{};
  std::uint64_t goodUntilNanoseconds = 0;
  std::vector<std::uint32_t> regions; // the decision's: the asker sends only while the destination is in one of them

  bool operator==(const ExportPermit&) const = default;
};

/// This principal may cause effects of this kind at this destination, for this task, and spend nothing by them.
struct EffectApproval
{
  Crypto::Hash256 task{};
  Crypto::Hash256 decidedBy{}; // the device that decides the task, and made this
  std::uint64_t issuedAtNanoseconds = 0;
  std::uint64_t expiresAtNanoseconds = 0;
  Principal who;
  EffectKind kind = EffectKind::Booking; // never SendData: the export decision is what lets data leave
  Crypto::Hash256 destination{};

  bool operator==(const EffectApproval&) const = default;
};

/// How far an intent has come in the journal.
enum class JournalStep : std::uint8_t
{
  Dispatching = 1, // taken, decided and reserved, and about to be sent or sent: what became of it is not known
  Ended = 2
};

/// What the deciding device keeps of one intent (Design/Workspace.md, "The effects journal"): the intent, the decision,
/// the reservation, the dispatch and the outcome.
struct JournalEntry
{
  Crypto::Hash256 task{};
  Crypto::Hash256 intent{};
  Crypto::Hash256 fingerprint{}; // of the call that brought it
  Principal caller;
  EffectKind kind = EffectKind::Booking;
  Crypto::Hash256 destination{};
  Crypto::Hash256 decision{};               // the export decision that let its fields leave
  Crypto::Hash256 approval{};               // the approval that covered it, checked in the step that reserved
  std::uint64_t reservedMicrocents = 0;     // what it may spend, taken from what the approval allows
  std::uint64_t endsAtNanoseconds = 0;      // of the intent
  std::uint64_t dispatchedAtNanoseconds = 0;
  JournalStep step = JournalStep::Dispatching;
  // Of an entry that ended:
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  std::uint64_t spentMicrocents = 0; // no more than was reserved
  std::uint64_t endedAtNanoseconds = 0;
  std::vector<std::uint8_t> receipt; // what the destination answered

  bool operator==(const JournalEntry&) const = default;
};

/// What an approval or a journal has taken from an amount so far.
struct SpendingTotal
{
  std::uint64_t reservedMicrocents = 0; // by intents whose outcome is not known
  std::uint64_t spentMicrocents = 0;
  std::uint64_t effectCount = 0; // intents that were sent

  bool operator==(const SpendingTotal&) const = default;
};

/// What a device keeps of a task it decides as the heir of another (ADR-088).
struct JournalStart
{
  std::uint64_t tookOverAtNanoseconds = 0; // when it first served the task's journal, on its own clock
  bool isGapAccepted = false;              // you said that nothing the device before it sent has to be waited for

  bool operator==(const JournalStart&) const = default;
};

/// The interface a task's object is called by, as a call names it.
[[nodiscard]] Crypto::Hash256 EffectsInterface() noexcept;

/// The names the deciding device's broker keeps things under: an intent's entry, the total of an approval or, with
/// the task's name, of a principal in a task, and what it keeps as an heir. No intent is all zero, so no entry has that
/// last name.
[[nodiscard]] Crypto::Hash256 JournalEntryName(const Crypto::Hash256& _task, const Crypto::Hash256& _intent) noexcept;
[[nodiscard]] Crypto::Hash256 SpendingTotalName(const Crypto::Hash256& _task, const Crypto::Hash256& _approvalOrPrincipal) noexcept;
[[nodiscard]] Crypto::Hash256 JournalStartName(const Crypto::Hash256& _task) noexcept;
/// The name an export decision or the approval of an effect is kept and ended by: the hash of its bytes.
[[nodiscard]] Crypto::Hash256 ExportDecisionName(std::span<const std::uint8_t> _decision) noexcept;
[[nodiscard]] Crypto::Hash256 EffectApprovalName(std::span<const std::uint8_t> _approval) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteEffectOrder(const EffectOrder& _order) noexcept;
[[nodiscard]] std::expected<EffectOrder, EncodingFault> ReadEffectOrder(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteExportDecision(const ExportDecision& _decision) noexcept;
[[nodiscard]] std::expected<ExportDecision, EncodingFault> ReadExportDecision(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteExportPermit(const ExportPermit& _permit) noexcept;
[[nodiscard]] std::expected<ExportPermit, EncodingFault> ReadExportPermit(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteEffectApproval(const EffectApproval& _approval) noexcept;
[[nodiscard]] std::expected<EffectApproval, EncodingFault> ReadEffectApproval(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteJournalEntry(const JournalEntry& _entry) noexcept;
[[nodiscard]] std::expected<JournalEntry, EncodingFault> ReadJournalEntry(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteSpendingTotal(const SpendingTotal& _total) noexcept;
[[nodiscard]] std::expected<SpendingTotal, EncodingFault> ReadSpendingTotal(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteJournalStart(const JournalStart& _start) noexcept;
[[nodiscard]] std::expected<JournalStart, EncodingFault> ReadJournalStart(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
