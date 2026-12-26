// BrokerCore/EffectsJournal.h
//
// The effects journal of a task, on the device that decides the task (Design/Workspace.md, "The effects journal" and
// "Approval"; Design/Execution.md, "Egress"; ADR-088, ADR-089). An effect outside is asked for by a call to the task's
// object, and this serves such calls in place of the runtime. Nothing is sent before the intent, the decision that lets
// it leave and what it may spend are durable, and an intent is sent once.
//
// One request is served at a time, from its first read to its last commit. So the check of an approval and the
// reservation of what it allows are one step, nothing ends a decision between a check and the send, and a second
// request for an intent finds what the first one wrote. A destination that is slow to answer holds up every other effect
// of this device until its deadline: that is the price, and it is stated in ADR-088.
//
// What the journal keeps, and where:
//
// - That an intent was taken is a write of the task's object, with the intent in its change and no content. It is
//   synced as any write is, so the device that decides the task next finds it (ADR-077).
// - What was decided, reserved, sent and answered is a JournalEntry that the store keeps for this broker, made durable
//   in the same commit as that write. It stays on this device.
// - Export decisions and approvals of effects are kept the same way, under the hash of their bytes. One that was ended
//   leaves a mark under its name, so the same bytes are not taken again.
//
// A device that decides a task as an heir does not start an intent that the device before it took, and for as long as
// that device may still be taking intents it does not start one it can't tell from those (ADR-088).
#pragma once

#include "BrokerCore/Outside.h"
#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/AnswerRecord.h"
#include "Encoding/CallRecord.h"
#include "Encoding/Change.h"
#include "Encoding/Effect.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long after now an intent of an effect may end. A guess: it is as long as a sender goes on retrying.
inline constexpr std::uint64_t EFFECT_END_NANOSECONDS_MAX = NANOSECONDS_PER_SECOND * 3600;
/// How long an export decision or the approval of an effect may last, and how old one may be when it is brought here.
inline constexpr std::uint64_t EFFECT_DECISION_NANOSECONDS_MAX = HOSTING_APPROVAL_NANOSECONDS_MAX;
inline constexpr std::uint64_t EFFECT_DECISION_AGE_NANOSECONDS_MAX = FRESHNESS_NANOSECONDS;
/// For how long a device that asked may send data by one answer.
inline constexpr std::uint64_t EXPORT_PERMIT_NANOSECONDS = NANOSECONDS_PER_SECOND * 60;
/// For how long an heir can't tell a new intent from one the device before it took: that device goes on for as long as
/// its view stays fresh, its clock may be as far off as a view may be old, and an intent ends within the longest end.
inline constexpr std::uint64_t JOURNAL_GAP_NANOSECONDS = 2 * FRESHNESS_NANOSECONDS + EFFECT_END_NANOSECONDS_MAX;

/// AGENTS.md R16: requests that wait or are served, how many of them may be effects, so that taking a decision back
/// always finds room, tasks whose state is at hand, and intents of one task read from its writes.
inline constexpr std::size_t JOURNAL_ASKED_MAX = 64;
inline constexpr std::size_t JOURNAL_EFFECTS_ASKED_MAX = 48;
inline constexpr std::size_t JOURNAL_TASKS_MAX = 256;
inline constexpr std::size_t JOURNAL_TAKEN_MAX = std::size_t{1} << 16u;

/// Whether an export decision lets the fields of an order leave for its destination now. It says nothing of the region.
[[nodiscard]] bool IsOrderCovered(const Encoding::ExportDecision& _decision, const Crypto::Hash256& _task,
                                  const Encoding::EffectOrder& _order, std::uint64_t _nowNanoseconds) noexcept;

class EffectsJournal
{
public:
  using OnAnswer = std::function<void(Encoding::AnswerRecord&&)>;

  /// The parts outlive this.
  explicit EffectsJournal(ServingParts& _parts) noexcept;

  /// A call to the object of a task, whose signature held. The answer comes in one call of the continuation.
  void Take(Encoding::CallRecord&& _call, const Crypto::Hash256& _fingerprint, std::uint64_t _deadlineNanoseconds,
            OnAnswer&& _onAnswer) noexcept;

private:
  struct Refused
  {
    PCode::Outcome outcome = PCode::Outcome::Rejected;
    std::uint32_t detail = 0;
  };
  using Judged = std::expected<void, Refused>;

  struct Asked
  {
    Encoding::CallRecord call;
    Crypto::Hash256 task{};
    Crypto::Hash256 fingerprint{};
    std::uint64_t deadlineNanoseconds = 0;
    OnAnswer onAnswer;
    bool isHeir = false;
    std::optional<Encoding::Principal> agent; // that asked, once the trail has a use of it under way

    // Of an effect and of a question whether data may leave:
    Encoding::EffectOrder order;
    Crypto::Hash256 intent{};
    std::uint64_t endsAtNanoseconds = 0;
    bool isLookUp = false;
    bool isRetry = false;
    Crypto::Hash256 boundTo{};

    std::optional<Encoding::JournalEntry> kept; // what was kept of the intent when it was read
    bool isResuming = false;                    // it was being sent when the broker last ended
    std::optional<Encoding::JournalStart> start;
    std::vector<Encoding::RegionName> decidedRegions; // of the export decision
    bool isSpending = false;                          // the approval is a root key's, with an amount
    std::uint64_t approvedMicrocents = 0;
    Encoding::SpendingTotal approvalTotal;
    Encoding::SpendingTotal principalTotal;
    Encoding::JournalEntry entry;
    std::vector<Crypto::Hash256> follows;
    std::optional<Crypto::Hash256> inheritedHead;
    Crypto::Hash256 taken{}; // the write that says the intent was taken
    std::size_t commitCount = 0;
  };
  using AskedPtr = std::shared_ptr<Asked>;

  /// What the store kept under a name: the bytes, none where there is nothing, or false where the store did not say.
  using Kept = std::expected<std::optional<std::vector<std::uint8_t>>, bool>;

  enum class OrderStep : std::uint8_t
  {
    Follows,
    NeedsWrites,
    Lost
  };

  /// Whether what is asked may be asked here, by whoever asks. None when a creation is missing.
  [[nodiscard]] std::optional<Judged> Judge(Asked& _asked, bool _isLast) noexcept;
  [[nodiscard]] std::optional<Judged> JudgeOrderCaller(const Asked& _asked, bool _isLast) noexcept;

  void Pump() noexcept;
  /// Has the audit log begin the use where an agent asks from a device on which it works, and then checks. False where it
  /// is no agent's use, or one that has begun.
  [[nodiscard]] bool BeginAsAgent(const AskedPtr& _asked) noexcept;
  void Check(const AskedPtr& _asked) noexcept;
  /// What is kept of the effect now, for the audit trail.
  void NoteEntry(const Asked& _asked) noexcept;
  void Begin(const AskedPtr& _asked) noexcept;
  void Finish(const AskedPtr& _asked, Encoding::AnswerRecord&& _answer) noexcept;
  void Refuse(const AskedPtr& _asked, PCode::Outcome _outcome, std::uint32_t _detail) noexcept;

  void ReadKept(const Crypto::Hash256& _name, std::function<void(Kept&&)>&& _onRead) noexcept;
  /// Has the store keep the values, in one commit, and says whether it did. A commit that reserves is not made where
  /// MayStillReserve is false: whoever asked has then been answered, and the continuation is not called.
  void CommitKept(const AskedPtr& _asked, std::vector<Encoding::KeptValue>&& _values, bool _isReserving,
                  std::function<void(bool)>&& _onDone) noexcept;
  /// Whether what was checked still holds at the moment the commit is built. Answers where it does not.
  [[nodiscard]] bool MayStillReserve(const AskedPtr& _asked) noexcept;

  // An effect.
  void OnEntryRead(const AskedPtr& _asked, Kept&& _kept) noexcept;
  void AnswerUnknownIntent(const AskedPtr& _asked) noexcept;
  void ReadTaken(const AskedPtr& _asked, std::function<void()>&& _onRead) noexcept;
  void CheckAsHeir(const AskedPtr& _asked) noexcept;
  void LoadDecision(const AskedPtr& _asked) noexcept;
  void LoadApproval(const AskedPtr& _asked) noexcept;
  void LoadTotals(const AskedPtr& _asked) noexcept;
  void Reserve(const AskedPtr& _asked) noexcept;
  void TakeIntent(const AskedPtr& _asked) noexcept;
  /// Ends a request that is not carried out: refused, or, of an intent that was being sent before, as unknown.
  void Stop(const AskedPtr& _asked, PCode::Outcome _outcome, std::uint32_t _detail) noexcept;
  /// Asks the destination what became of an intent that was sent, where its interface promises an answer. What it can't
  /// say is answered as `_otherwise` is, and changes nothing that is kept.
  void LookUpOutside(const AskedPtr& _asked, std::function<void()>&& _otherwise) noexcept;
  /// The totals that an intent was counted in when it was sent, for when its outcome is learned later.
  void LoadTotalsOfEntry(const AskedPtr& _asked, std::function<void(bool)>&& _onLoaded) noexcept;
  /// Whether the destination of an order is in a region where the task may go now, or why not. It is asked again when
  /// the reservation is made.
  [[nodiscard]] std::optional<std::uint32_t> FaultOfRegion(const Asked& _asked) const noexcept;
  /// The export decision an order names, if what was kept under that name is one that lets the order leave now.
  [[nodiscard]] std::expected<Encoding::ExportDecision, std::uint32_t> CheckDecision(const Asked& _asked, const Kept& _kept) const noexcept;
  [[nodiscard]] OrderStep FollowOrder(Asked& _asked, bool _isLast) noexcept;
  [[nodiscard]] std::optional<CommitPlan> BuildTaken(const AskedPtr& _asked, const Encoding::ChainPlace& _place) noexcept;
  void Dispatch(const AskedPtr& _asked) noexcept;
  /// The answer to an intent that was sent, for the first time or once more.
  void OnSent(const AskedPtr& _asked, OutsideAnswer&& _answer) noexcept;
  void End(const AskedPtr& _asked, OutsideAnswer&& _answer) noexcept;
  /// What one commit keeps of an intent: its entry, the totals where they were read, and what an heir keeps. Empty
  /// where one of them could not be written.
  [[nodiscard]] std::vector<Encoding::KeptValue> KeptOf(const Asked& _asked, bool _hasTotals) const noexcept;
  /// Whether the approval of a root key that the order names still lets its caller spend that. Kept ones are read.
  [[nodiscard]] Judged CheckSpendingApproval(const Asked& _asked) const noexcept;

  // The rest of a task's interface.
  void ServePermit(const AskedPtr& _asked) noexcept;
  void ServeDecision(const AskedPtr& _asked) noexcept;
  void ServeEnding(const AskedPtr& _asked) noexcept;
  void ServeTotal(const AskedPtr& _asked) noexcept;
  void ServeGap(const AskedPtr& _asked) noexcept;

  struct TaskState
  {
    std::vector<Crypto::Hash256> heads;         // of the task's object, as the store last said; empty before it said
    std::set<Crypto::Hash256> taken;            // intents in the writes of the task's object
    std::uint64_t readCount = 0;                // how many of those writes were read
    std::uint64_t firstServedAtNanoseconds = 0; // as an heir, by this broker since it started
  };
  [[nodiscard]] TaskState& StateOf(const Crypto::Hash256& _task) noexcept;

  /// What is being served of one task. Requests of one task are served one after another, and those of two tasks don't
  /// wait for each other. A request whose commits rest on what it read is `now`. One that waits for a machine that is not
  /// yours is `abroad` until it ends: it reads no decision any more and writes its own intent and the totals, so what
  /// touches neither goes on beside it.
  struct Lane
  {
    AskedPtr now;
    AskedPtr abroad;
  };
  [[nodiscard]] bool MayStart(const Asked& _asked) const noexcept;
  /// Call it before anything is asked of the destination.
  void GoAbroad(const AskedPtr& _asked) noexcept;

  ServingParts& m_parts;
  std::deque<AskedPtr> m_waiting;
  std::map<Crypto::Hash256, Lane> m_lanes; // by task, and only of those that are served now
  std::map<Crypto::Hash256, TaskState> m_tasks;
};

} // namespace Neuron::BrokerCore
