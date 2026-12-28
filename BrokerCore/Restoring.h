// BrokerCore/Restoring.h
//
// What a device does that came back from a backup (BrokerCore/Recovering.h), until the backup is judged (ADR-083,
// "Coming back"). It has the log, its own keys and a note of where the backup is (Encoding/RecoveryNote.h). It reads
// and does nothing else: no other device is asked or answered, it decides nothing, and nothing of it leaves.
//
// The backup of each lost device answers as that device's store would. This device's own store runs its rounds of
// sync as with any device of yours (Sync/SyncMessage.h), the broker is asked to carry each message to the lost device,
// and answers it here from what the node holds. So nothing is taken that sync would not take from a device: the store
// asks this broker about every key event, credential and stretch of a chain, as it always does, and holds every item
// against its hash. A node can leave things out, and that is all it can do.
//
// What is judged, once the store has taken what the backups name:
//
//   - A backup counts if its manifest is a link of its device's chain as the chain came back, at or below any cut of
//     that device. A lost device that was removed or suspended has a cut, and what it signed above it is passed over,
//     here and at the checkpoint: so a stolen device with a high number does not make the backup look old.
//   - Whole: the store holds every change with what it leads to, every key event and every credential that the
//     manifests name. The store is asked (Encoding/BackupReading.h, AskBackupHeld).
//     A version that the store took without its content, because the backup has none and a later version is whole, is
//     not missing (ADR-130). Those are counted, and the person is told how many.
//   - As new as the checkpoint knows: every head the checkpoint node holds is a link of a chain that came back. A
//     signed head beyond one is a later backup that is not here: stale. A checkpoint that was not reached, or holds
//     nothing that counts, says nothing: unknown.
//
// Verified ends the reading only. Anything else stays read-only until the person says to go on from the backup as it
// is, at this desk. The verdict is kept with the note, so it is the same after a power cut.
#pragma once

#include "BrokerCore/NodeReader.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RecoveryNote.h"
#include "PCode/Outcome.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// R16. What of the nodes is kept in memory while a backup is read.
inline constexpr std::size_t RESTORE_HEADS_MAX = 16384;     // heads read from one node; a list that is longer is cut short
inline constexpr std::size_t RESTORE_DEVICE_HEADS_MAX = 64; // of one device, the newest that are kept of what was read
inline constexpr std::size_t RESTORE_KEPT_HEADS_MAX = 4096; // of all devices, also of those the log does not know
inline constexpr std::size_t RESTORE_STRETCHES_MAX = 65536; // stretches of chains, over all backups
inline constexpr std::size_t RESTORE_CREDENTIALS_MAX = std::size_t{1} << 18u;
/// How many items one answer to the store fetches from the node at most.
inline constexpr std::size_t RESTORE_GETS_MAX = 16;
/// The key events that the backups carry are kept in mind while this device reads, to this many bytes over all backups
/// (AGENTS.md R16). One backup's are at most Encoding::BACKUP_SUSPENSION_BYTES_MAX. Of a backup that finds no room, none
/// is kept, and nothing its manifest names is then passed over as void.
inline constexpr std::size_t RESTORE_CARRIED_BYTES_MAX = std::size_t{64} * 1024 * 1024;
/// How many events one question to the store has judged anew, at most, to find those that this log leaves out as void.
/// What is not judged is asked for, and judged at the next turn.
inline constexpr std::size_t RESTORE_VOID_JUDGINGS_MAX = 16;
inline constexpr std::uint64_t RESTORE_RETRY_NANOSECONDS = std::uint64_t{10} * NANOSECONDS_PER_SECOND;
inline constexpr std::uint64_t RESTORE_JUDGE_NANOSECONDS = std::uint64_t{2} * NANOSECONDS_PER_SECOND;
/// After this long without the store holding more, a backup that something is missing from is called incomplete.
inline constexpr std::uint64_t RESTORE_STILL_NANOSECONDS = std::uint64_t{150} * NANOSECONDS_PER_SECOND;

class Restoring
{
public:
  using OnAnswer = std::function<void(Encoding::OwnerAnswer&&)>;
  /// The outcome, and with Done the SyncAnswer.
  using OnCarried = std::function<void(PCode::Outcome, std::vector<std::uint8_t>&&)>;

  /// The parts outlive this.
  explicit Restoring(ServingParts& _parts) noexcept;

  Restoring(const Restoring&) = delete;
  Restoring& operator=(const Restoring&) = delete;

  /// With the note the store keeps, if it keeps one. Before the device serves anything.
  void Start(std::optional<Encoding::RecoveryNote>&& _note) noexcept;
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

  /// Whether this device came back from a backup, however long ago.
  [[nodiscard]] bool HasComeBack() const noexcept
  {
    return m_note.has_value();
  }
  /// Whether the backup is still being read or judged: then every device's sync is answered here or not at all.
  [[nodiscard]] bool IsReading() const noexcept;
  /// Whether a backup answered the store in this device's place since this process started. A round with such a device
  /// says nothing about how fresh this view is, also when it ends after the verdict.
  [[nodiscard]] bool HasAnsweredFor(const Crypto::Hash256& _device) const noexcept;
  /// The nodes, which the sessions have to know by their keys while it reads.
  [[nodiscard]] std::vector<Encoding::KnownMachine> Nodes() const noexcept;
  /// A message of this device's store for a device, answered from that device's backup. Unreachable where there is none.
  void Carry(const Crypto::Hash256& _device, std::span<const std::uint8_t> _message, OnCarried&& _onCarried) noexcept;

  /// The recovery key's locks as the lost devices backed them up, once there is a verdict: only those that a proven
  /// manifest names, each device's apart (ADR-137). They stay for as long as the device keeps the note.
  [[nodiscard]] std::span<const Encoding::RestoredLocks> Locks() const noexcept;

  [[nodiscard]] static bool IsAskedHere(const Encoding::BackupRequest& _request) noexcept;
  void Serve(const Encoding::BackupRequest& _request, OnAnswer&& _onAnswer) noexcept;

private:
  struct StretchPlace
  {
    Crypto::Hash256 name{}; // of the BackedChain record
    Encoding::ItemLink start;
    Encoding::ItemLink end;
    bool isHeld = false; // the store holds every item of it whole
  };
  struct ChainTable
  {
    Crypto::Hash256 device{};
    std::vector<StretchPlace> stretches;
  };
  struct CredentialList
  {
    Crypto::Hash256 name{};
    std::size_t firstIndex = 0; // in `credentials`
    std::size_t count = 0;
    bool isHeld = false;
  };
  struct BackedSuspension
  {
    Crypto::Hash256 record{}; // the BackedSuspensions record that holds it
    Crypto::Hash256 signer{}; // of a suspension; all zeros for any other key event
  };
  /// One lost device's backup.
  struct Source
  {
    Crypto::Hash256 device{};
    std::vector<Encoding::BackupHead> heads; // newest first
    std::size_t candidate = 0;               // which of them is tried
    std::uint64_t loadNumber = 0;            // counts the tries, so that an answer for an earlier one finds nothing
    std::uint64_t retryAtNanoseconds = 0;    // a node did not answer: the same candidate again then
    bool isLoading = false;
    bool isLoaded = false;
    bool isGone = false;   // no head of it is left to try
    bool wasTried = false; // a head of it at or below its cut was tried, whatever came of it
    Encoding::BackupManifest manifest;
    Crypto::Hash256 manifestLink{}; // the link its place and name make on the device's chain
    std::vector<Encoding::BackedCredentialPlace> credentials;
    std::map<Crypto::Hash256, Crypto::Hash256> credentialRecords;
    std::vector<CredentialList> lists;
    std::vector<ChainTable> chains;
    /// The versions this backup says its device held without content (ADR-130), as far as there is room for them.
    std::set<Crypto::Hash256> saidWithoutContent;
    std::vector<Crypto::Hash256> eventNames;                 // the log's, and the key events this backup carries
    std::map<Crypto::Hash256, BackedSuspension> suspensions; // those it carries that the node's log lacks, by their names
    /// Every key event this backup carries, by its name, with the signatures its device held it with: what the manifest
    /// names, and so the device's own word. Kept to ask the log which of them it leaves out as void.
    std::map<Crypto::Hash256, Encoding::SignedRecord> carried;
    std::size_t carriedBytes = 0;
    bool isCarriedCut = false; // they found no room, and none is kept
    /// What the log said of the carried events that are not held, while its events were those of `voidRevision`.
    std::map<Crypto::Hash256, bool> isVoid;
    std::uint64_t voidRevision = 0;
    std::optional<std::uint64_t> passedOverAt;          // the log's revision when an event was last passed over as void
    std::vector<std::vector<std::uint8_t>> lockRecords; // the records of locks the manifest names, in its order
    std::size_t suspensionBytes = 0;                    // of the records of suspensions that were read
    std::uint64_t cut = 0;                              // the cut that the candidates were last passed over by
    bool isFrontierHeld = false;
    bool isProven = false;
    bool isComplete = false;
    bool isJudging = false;
  };

  [[nodiscard]] NodeReader& Backup() noexcept;
  void Open() noexcept;
  void ListHeads(std::size_t _reader) noexcept;
  void ReadHeads(std::size_t _reader, std::vector<Crypto::Hash256>&& _names, std::size_t _next,
                 std::vector<Encoding::BackupHead>&& _heads) noexcept;
  void KeepHead(std::vector<Encoding::BackupHead>& _heads, Encoding::BackupHead&& _head) noexcept;
  [[nodiscard]] bool IsSuspendedOnly(const Crypto::Hash256& _device) const noexcept;
  [[nodiscard]] bool IsAnyPassedOverForASuspension() const noexcept;
  void OnHeadsRead(std::size_t _reader, std::optional<std::vector<Encoding::BackupHead>>&& _heads) noexcept;
  void LoadCandidate(const Crypto::Hash256& _device) noexcept;
  void LoadList(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _list) noexcept;
  void LoadStretch(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _chain, std::size_t _stretch) noexcept;
  void LoadSuspensions(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _list) noexcept;
  /// Forgets the key events that a backup carried.
  void DropCarried(Source& _source) noexcept;
  /// Takes out of a question to the store the key events that this backup carries and that this device's log leaves out
  /// as void, or as ended by a removal. True if any was taken out.
  [[nodiscard]] bool LeaveOutVoid(Source& _source, std::vector<Crypto::Hash256>& _records) noexcept;
  void LoadLocks(const Crypto::Hash256& _device, std::uint64_t _loadNumber, std::size_t _record) noexcept;
  [[nodiscard]] bool AddLocks() noexcept;
  void ProveSources() noexcept;
  void ProveOn() noexcept;
  void Drop(Source& _source, bool _isMissing) noexcept;
  void LoadAgainLater(Source& _source) noexcept;
  [[nodiscard]] Source* FindLoad(const Crypto::Hash256& _device, std::uint64_t _loadNumber) noexcept;
  /// The lowest cut that stands for the device, or the highest number if none. Without suspensions: of removals only.
  [[nodiscard]] std::uint64_t CutOf(const Crypto::Hash256& _device, bool _isWithSuspensions = true) const noexcept;

  void Answer(Source& _source, const Sync::ListRecords& _asked, OnCarried&& _onCarried) noexcept;
  void Answer(Source& _source, const Sync::FetchRecords& _asked, OnCarried&& _onCarried) noexcept;
  void Answer(Source& _source, const Sync::CompareChains& _asked, OnCarried&& _onCarried) noexcept;
  void Answer(Source& _source, const Sync::FetchChanges& _asked, OnCarried&& _onCarried) noexcept;
  void Answer(Source& _source, const Sync::FetchItems& _asked, OnCarried&& _onCarried) noexcept;
  void Answer(Source& _source, const Sync::AskStood& _asked, OnCarried&& _onCarried) noexcept;
  struct Comparing;
  void CompareNext(const std::shared_ptr<Comparing>& _comparing) noexcept;
  void FetchNext(const std::shared_ptr<Sync::FetchRecords>& _asked, Crypto::Hash256 _device, std::uint64_t _loadNumber, std::size_t _next,
                 std::size_t _bytes, const std::shared_ptr<Sync::RecordsFetched>& _fetched,
                 const std::shared_ptr<OnCarried>& _onCarried) noexcept;

  void FetchSuspensions(const std::shared_ptr<Sync::FetchRecords>& _asked, Crypto::Hash256 _device, std::uint64_t _loadNumber,
                        std::size_t _next, std::size_t _bytes, const std::shared_ptr<Sync::RecordsFetched>& _fetched,
                        const std::shared_ptr<OnCarried>& _onCarried) noexcept;

  void Judge() noexcept;
  void JudgeSource(const Crypto::Hash256& _device) noexcept;
  /// Asks the store whether it holds all of this. A version it names as one without content counts as held only if it is
  /// in `_saidWithoutContent`: the backup that is judged says so of it, under its device's signature.
  void AskHeld(const Crypto::Hash256& _device, std::uint64_t _loadNumber, Encoding::AskBackupHeld&& _asked,
               std::set<Crypto::Hash256>&& _saidWithoutContent, std::function<void(Source&)>&& _onHeld) noexcept;
  void CountWithoutContent(std::span<const Crypto::Hash256> _versions) noexcept;
  void Conclude(Encoding::BackupVerdict _verdict) noexcept;
  [[nodiscard]] Encoding::BackupVerdict AgainstCheckpoint() const noexcept;
  [[nodiscard]] bool IsSignedBy(const Crypto::Hash256& _device, const Crypto::Hash256& _link,
                                std::span<const std::uint8_t> _signatures) const noexcept;
  void KeepNote(std::function<void(bool)>&& _onKept) noexcept;
  void Close() noexcept;
  [[nodiscard]] Encoding::RecoveryState State() const noexcept;

  ServingParts& m_parts;
  std::optional<Encoding::RecoveryNote> m_note;
  std::vector<std::unique_ptr<NodeReader>> m_readers; // the backup node, then the checkpoint; none once it is closed
  bool m_isOpen = false;                              // the heads are read: the backups answer
  bool m_isOpening = false;
  bool m_isKeeping = false;
  std::uint64_t m_openAtNanoseconds = 0;
  std::uint64_t m_judgeAtNanoseconds = 0;
  std::uint64_t m_lastProgressNanoseconds = 0;
  std::vector<Encoding::SignedRecord> m_events; // the log as the backup node holds it
  std::vector<Crypto::Hash256> m_eventNames;
  std::map<Crypto::Hash256, Source> m_sources;
  std::optional<std::vector<Encoding::BackupHead>> m_checkpointHeads; // none: the checkpoint was not reached
  /// A node's list of heads was longer than is read, or more heads came than are kept: the newest may not be among them.
  bool m_isHeadListCut = false;
  std::set<Crypto::Hash256> m_answeredFor; // devices a backup answered for; kept over the verdict
  bool m_isCheckpointLacking = false;      // the checkpoint node listed a head and could not give it
  std::size_t m_stretchCount = 0;
  std::size_t m_saidWithoutContentCount = 0; // over all backups
  std::size_t m_carriedBytes = 0;            // of the key events that are kept of all backups
  bool m_hadMissing = false;                 // a node did not hold, or held changed, something a head or a manifest names
  /// The store asked the backup for an item it did not give. That alone says nothing, since a store also asks for what
  /// it can do without; it counts once nothing comes back any more and a manifest is still not whole here.
  bool m_hadUnanswered = false;
  /// The old versions that the store holds without content, as a backup says of them, up to RESTORED_WITHOUT_CONTENT_MAX.
  std::set<Crypto::Hash256> m_withoutContent;
  std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
};

} // namespace Neuron::BrokerCore
