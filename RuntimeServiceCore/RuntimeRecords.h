// RuntimeServiceCore/RuntimeRecords.h
//
// What the runtime has the object store keep for itself (ADR-060): where an activation started and what it has sent,
// and an intent an active object has kept. The store can't read them and shows them to no other service
// (Encoding/ServiceParts.h, KeptValue). A served intent's reply is one of these too.
//
// They are stored, so each begins with a version, and a change to any of them is a new version.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/CallRecord.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/StartedPrograms.h"
#include "PCode/Outcome.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

inline constexpr std::uint16_t RUNTIME_RECORD_VERSION = 1;

/// How many writes across splittable links one activation may send. One more stops it.
inline constexpr std::size_t SENT_NOTES_MAX = 256;

/// What an activation's caller was told, where the effect is known.
struct StoredAnswer
{
  PCode::Outcome outcome = PCode::Outcome::Done;
  std::uint32_t detail = 0;
  bool isWorkOwed = false;
  std::vector<std::uint8_t> values;

  bool operator==(const StoredAnswer&) const = default;
};

/// An outcome that says that nothing happened, as the component was told it.
struct NothingHappened
{
  PCode::Outcome outcome = PCode::Outcome::Unreachable;
  std::uint32_t detail = 0;

  bool operator==(const NothingHappened&) const = default;
};

/// A write an activation has made across a splittable link: which of its writes it was, what it asked, and the machine
/// it is bound to (Design/Failure.md, "Intents and safe retries").
struct SentNote
{
  std::uint64_t callNumber = 0;
  Crypto::Hash256 fingerprint{};
  std::optional<Crypto::Hash256> receiver; // none if it was never sent
  /// The end it was first sent with. Every retry and every lookup of it names the same one (ADR-116).
  std::uint64_t endsAtNanoseconds = 0;
  /// Set once the component was told that nothing happened. It may then have done the work some other way, so a run that
  /// serves the same call again tells it the same and does not send the write after all (ADR-116).
  std::optional<NothingHappened> told;

  bool operator==(const SentNote&) const = default;
};

/// Where an activation started, so that the same call served again asks for the same things under the same intents
/// (Design/ActiveObjects.md, "Calls").
struct ActivationRecord
{
  Crypto::Hash256 intent{};      // the one being served
  Crypto::Hash256 fingerprint{}; // of the call that is served
  std::uint64_t startChangeCount = 0;
  std::vector<Crypto::Hash256> startHeads; // in ascending order; none for a program the installation starts
  std::vector<SentNote> sent;              // in ascending order of their numbers
  /// What was answered, where no version of the object holds it. That the intent never happens is an answer too, and
  /// then the record may be of an activation that never started (ADR-116).
  std::optional<StoredAnswer> answer;
  /// The end of the intent that is served, by which the record may be forgotten one day (ADR-115). Zero where it has
  /// none: a program the installation starts, whose record is never forgotten.
  std::uint64_t endsAtNanoseconds = 0;

  bool operator==(const ActivationRecord&) const = default;
};

enum class KeptState : std::uint8_t
{
  Pending = 1,  // still to be answered by its receiver
  Resolved = 2, // answered, and the object has not been told yet
  Delivered = 3 // the object has been told; the record may be forgotten
};

/// An intent an active object has kept: the whole request, which the runtime sends again word for word without
/// starting an instance (Design/ActiveObjects.md, "Calls").
struct KeptIntentRecord
{
  Crypto::Hash256 object{}; // the active object that kept it, which is the caller
  Crypto::Hash256 intent{};
  std::uint64_t token = 0; // the object's own number for it
  std::uint64_t attemptNanoseconds = 0;
  Encoding::RemoteCapability capability;
  Crypto::Hash256 interfaceHash{};
  std::uint32_t operation = 0;
  std::vector<std::uint8_t> values;
  std::optional<Crypto::Hash256> receiver; // the machine it is bound to, from the first send on
  bool wasSent = false;
  std::uint64_t endsAtNanoseconds = 0; // set at the first attempt that is sent; zero before
  KeptState state = KeptState::Pending;
  PCode::Outcome outcome = PCode::Outcome::Done; // once resolved
  std::uint32_t detail = 0;

  bool operator==(const KeptIntentRecord&) const = default;
};

using RuntimeRecord = std::variant<ActivationRecord, KeptIntentRecord>;

/// The name the store keeps an activation's record under, and a kept intent's. Both are derived from the intent with a
/// number no call of an activation has, so neither is the name of an intent.
[[nodiscard]] Crypto::Hash256 ActivationRecordName(const Crypto::Hash256& _intent) noexcept;
[[nodiscard]] Crypto::Hash256 KeptIntentName(const Crypto::Hash256& _intent) noexcept;

/// The intent under which an object is told that an intent it kept was resolved.
[[nodiscard]] Crypto::Hash256 DeliveryIntent(const Crypto::Hash256& _keptIntent) noexcept;

/// The intent a program the installation starts runs under: the same for the same entry of the same record, so that a
/// program that is started again after the installation ended writes under the IDs it wrote under before (ADR-060).
/// The entry names its holder, so two installations do not share one. `_number` is its place in the record, from 1.
[[nodiscard]] Crypto::Hash256 ProgramIntent(const Encoding::StartedProgram& _program, std::uint64_t _number) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> WriteRuntimeRecord(const RuntimeRecord& _record) noexcept;
[[nodiscard]] std::expected<RuntimeRecord, Encoding::EncodingFault> ReadRuntimeRecord(std::span<const std::uint8_t> _bytes) noexcept;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> WriteStoredAnswer(const StoredAnswer& _answer) noexcept;
[[nodiscard]] std::expected<StoredAnswer, Encoding::EncodingFault> ReadStoredAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::RuntimeServiceCore
