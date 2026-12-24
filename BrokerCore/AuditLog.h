// BrokerCore/AuditLog.h
//
// This device's part of the audit trail (Design/Workspace.md, "Audit trail"; ADR-091): one object that this broker alone
// writes, and in it a batch at a time of what agents used here and what became of effects.
//
// The order that everything here rests on: before a use by an agent is let through, a mark is durable that says that a
// batch is open. The batch and the end of the mark are one commit. So a power cut can lose what a batch held, and never
// that there was one.
//
// Nothing that an agent chooses goes into the log. An object is named only where it was given to the agent, and an
// operation only where it is one of the interface that the object has.
//
// THE ENCRYPTION OF THE LOG IS THAT OF EVERY OBJECT, and has had no independent review (ADR-072).
#pragma once

#include "BrokerCore/ServingParts.h"
#include "Crypto/Hash256.h"
#include "Encoding/AuditBatch.h"
#include "Encoding/Effect.h"
#include "Encoding/EpochKey.h"
#include "Encoding/Manifest.h"
#include "Encoding/Token.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// How long after a write that failed the same batch is written again, and at least how long after one the next that is
/// written only for being full: no agent can make this device write without end.
inline constexpr std::uint64_t AUDIT_RETRY_NANOSECONDS = NANOSECONDS_PER_SECOND * 60;
/// How long an epoch to write under is waited for.
inline constexpr std::uint64_t AUDIT_KEY_NANOSECONDS = NANOSECONDS_PER_SECOND * 30;
/// An operation with a higher number than this is counted without it. No interface has as many.
inline constexpr std::uint32_t AUDIT_OPERATION_MAX = 4095;
/// Of the AUDIT_USES_PER_AGENT_MAX rows an agent has in a batch: beyond the first of these a call is written down without
/// its operation, beyond the second it is only counted, and beyond the third so is anything but data that left.
inline constexpr std::size_t AUDIT_ROWS_FOR_OPERATIONS = 32;
inline constexpr std::size_t AUDIT_ROWS_FOR_CALLS = 40;
inline constexpr std::size_t AUDIT_ROWS_BUT_DATA_SENT = 56;

/// One time that an agent's authority was asked for, and what the broker said.
struct AgentUse
{
  Crypto::Hash256 agent{};
  Encoding::AuditUseKind kind = Encoding::AuditUseKind::Read;
  Crypto::Hash256 object{};
  std::optional<Crypto::Hash256> interfaceHash; // of a call: what the caller says the object's interface is
  std::uint32_t operation = 0;
  std::uint32_t detail = 0; // zero where it was let through
};

class AuditLog
{
public:
  /// Told whether what was asked may go on.
  using OnTold = std::function<void(bool)>;

  /// The parts outlive this.
  explicit AuditLog(ServingParts& _parts) noexcept;

  AuditLog(const AuditLog&) = delete;
  AuditLog& operator=(const AuditLog&) = delete;

  /// Where the log stands, as the store has it. A batch that was open then is lost, and is written down as a gap.
  void Start(const Encoding::AuditMark& _kept) noexcept;

  /// Asked before a use by an agent is judged. False when nothing could be made durable, and then the use is refused with
  /// ServiceDetail::TrailNotKept. After true, NoteUse has to follow once, whatever comes of the use.
  void Begin(OnTold&& _onBegun) noexcept;
  void NoteUse(const AgentUse& _use) noexcept;
  /// What the journal holds of an effect from now on, whoever asked for it.
  void NoteEffect(const Encoding::JournalEntry& _entry, const Crypto::Hash256& _fromDevice) noexcept;

  /// Has everything written that was noted until now.
  void Flush(OnTold&& _onWritten) noexcept;

  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  struct Count
  {
    std::uint64_t count = 0;
    std::uint64_t firstNanoseconds = 0;
    std::uint64_t lastNanoseconds = 0;
  };
  /// What was noted since the last batch was closed.
  struct Open
  {
    std::uint64_t openedAtNanoseconds = 0; // zero before anything is in it
    std::optional<Encoding::AuditGap> gap;
    std::map<Encoding::AuditUseKey, Count> uses;
    std::map<Crypto::Hash256, std::size_t> rowsOf; // by agent
    std::vector<Encoding::AuditEffect> effects;
    std::map<Crypto::Hash256, std::uint64_t> others;
    std::uint64_t uncounted = 0;
    std::vector<OnTold> waiting; // for it to be written
  };
  /// Counts a use in its row, or in a new one while there is room for one of its kind.
  [[nodiscard]] static bool AddTo(Open& _open, const Encoding::AuditUseKey& _key, std::uint64_t _nowNanoseconds) noexcept;
  /// A batch on its way to the store. It keeps its bytes until it is there.
  struct Writing
  {
    std::vector<std::uint8_t> content;
    std::vector<OnTold> waiting;
    bool isUnderWay = false;
    std::size_t keyCount = 0; // how often an epoch was looked for
    Encoding::ManifestChunk chunk;
    Crypto::Hash256 created{}; // the log, where this makes it
    std::vector<std::uint8_t> creation;
    Encoding::AuditMark mark; // as it stands once the commit is durable
  };

  /// A node has no log of its own: an object of no task is on none. A device that only reads writes nothing.
  [[nodiscard]] bool HasLog() const noexcept;
  [[nodiscard]] bool IsMarked() const noexcept;
  [[nodiscard]] bool IsEmpty() const noexcept;
  [[nodiscard]] std::uint64_t Now() const noexcept;
  /// The batch that is open, from now on if there is none.
  [[nodiscard]] Open& Opened() noexcept;
  /// The batch is written no later than its time from now.
  void SetDue() noexcept;
  void KeepMark() noexcept;
  void EndMark() noexcept;
  void TellBeginning(bool _isKept) noexcept;
  /// The entry that keeps a mark, or none where it could not be written.
  [[nodiscard]] static std::optional<Encoding::CommitEntry> EntryOf(const Encoding::AuditMark& _mark) noexcept;

  /// Closes the batch and makes its bytes.
  void Close() noexcept;
  void Write() noexcept;
  void Create() noexcept;
  [[nodiscard]] std::optional<CommitPlan> BuildCreation(const Encoding::ChainPlace& _place) noexcept;
  void FindKey() noexcept;
  void Seal(const Crypto::Hash256& _epoch, const Encoding::EpochKey& _key) noexcept;
  void Commit() noexcept;
  [[nodiscard]] std::optional<CommitPlan> BuildVersion(const Encoding::ChainPlace& _place) noexcept;
  void Fail() noexcept;

  ServingParts& m_parts;
  Encoding::AuditMark m_mark;      // as the store has it
  bool m_isMarking = false;        // a commit of the mark alone waits or is under way
  bool m_isEnding = false;         // one that ends the mark is under way
  std::size_t m_underWay = 0;      // uses that began and were not noted yet
  std::vector<OnTold> m_beginning; // uses that wait for the mark
  Open m_open;
  std::unique_ptr<Writing> m_writing;          // the batch that is closed and not written yet, if there is one
  std::uint64_t m_dueNanoseconds = UINT64_MAX; // by the monotonic clock, as the next two
  std::uint64_t m_retryNanoseconds = 0;        // not before this, of a batch that failed
  std::uint64_t m_nextFullNanoseconds = 0;     // not before this, only for being full
};

/// Begins a use where an agent is the one that asks, and goes on at once where it isn't.
void BeginUse(ServingParts& _parts, const Encoding::Principal& _caller, AuditLog::OnTold&& _goOn) noexcept;
/// Notes it, where an agent asked.
void NoteUse(ServingParts& _parts, const Encoding::Principal& _caller, AgentUse&& _use) noexcept;

} // namespace Neuron::BrokerCore
