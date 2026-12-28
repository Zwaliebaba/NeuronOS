// BrokerCore/Backup.h
//
// A home device's backup (ADR-082, ADR-083): the storage nodes its person named at the backup desk of the owner's door,
// and the sending of everything its store holds to them.
//
// One backup goes like this, one request at a time. The key events first, so that the node knows of a removal before it
// is asked anything else. Then, part by part as the store lists them, every record and every item the node does not
// say it has: sent, and read back, and held against its name. Then the device signs a backup manifest, as an item of
// its signing chain, which says what the backup holds; the manifest is sent and read back; and last its head goes to
// the backup node and to the checkpoint node. So a manifest never promises what is not there, and a head never names a
// manifest that is not there.
//
// Whether a request may leave is BrokerCore/BackupEgress.h's to say, and Send is the only place that hands one to a
// session. Nothing here reads content: the store's items are ciphertext, and are passed on as they are.
#pragma once

#include "BrokerCore/OwnerDoor.h"
#include "BrokerCore/ServingParts.h"
#include "Encoding/BackupBook.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/BackupReading.h"
#include "Encoding/BackupRecords.h"
#include "Encoding/KnownMachines.h"
#include "Platform/Program.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace Neuron::BrokerCore
{

/// From one whole backup to the next, and from a try that ended early to the next try.
inline constexpr std::uint64_t BACKUP_EVERY_NANOSECONDS = std::uint64_t{3600} * NANOSECONDS_PER_SECOND;
inline constexpr std::uint64_t BACKUP_AGAIN_NANOSECONDS = std::uint64_t{300} * NANOSECONDS_PER_SECOND;
/// After a start, so that a device that starts and stops all day still backs up.
inline constexpr std::uint64_t BACKUP_FIRST_NANOSECONDS = std::uint64_t{60} * NANOSECONDS_PER_SECOND;
/// What one request to a node or to the store has.
inline constexpr std::uint64_t BACKUP_REQUEST_NANOSECONDS = std::uint64_t{60} * NANOSECONDS_PER_SECOND;
/// How many names of things a node was seen to have are remembered, so that a later backup does not ask after them.
inline constexpr std::size_t BACKUP_SEEN_NAMES_MAX = 200'000;
/// How many stretches a store may hand over before the end of their chain names them: those of one chain, and some more
/// for chains that are too long for a manifest and so get no end. These count until the run ends, and beyond the bound the
/// backup fails as too large: that takes several chains of more than 67 million links each.
inline constexpr std::size_t BACKUP_STRETCHES_WAITING_MAX = 4 * Encoding::BACKUP_STRETCHES_MAX;

class Backup
{
public:
  using OnAnswer = OwnerDoor::OnAnswer;

  /// The parts outlive this.
  explicit Backup(ServingParts& _parts) noexcept;

  Backup(const Backup&) = delete;
  Backup& operator=(const Backup&) = delete;

  /// Reads the book from the store. Until it is read nothing is sent and the desk is busy. `_known` are the machines
  /// this device was told the keys of otherwise, which stay peers beside the nodes.
  void Start(std::span<const Encoding::KnownMachine> _known) noexcept;
  /// What the person asks at the backup desk of this device. The answer is given once.
  void Serve(std::span<const std::uint8_t> _body, OnAnswer&& _onAnswer) noexcept;
  /// The nodes in the book as it stands, and none before it was read.
  [[nodiscard]] const std::vector<Encoding::NamedNode>& Nodes() const noexcept;
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;

private:
  /// Something that is to be on a node: a record, whose bytes are here, or an item of the store, whose bytes are read
  /// when it is sent.
  struct Wanted
  {
    Encoding::NodeItemName name;
    std::vector<std::uint8_t> bytes; // empty for an item of the store
  };
  using OnNodeAnswer = std::function<void(Encoding::NodeAnswer&&)>;
  using OnDone = std::function<void()>;

  struct Run
  {
    std::uint64_t number = 0;
    Encoding::NamedNode backup;
    std::optional<Encoding::NamedNode> checkpoint;
    std::vector<Encoding::SignedRecord> events;
    std::vector<std::vector<std::uint8_t>> suspensionRecords; // all of them as records of the backup, until they are sent
    std::vector<Crypto::Hash256> suspensionLists;             // the names of those records
    Encoding::BackupCursor cursor;
    std::vector<Wanted> wanted; // of the part at hand, in ascending order of their names
    std::size_t nextWanted = 0;
    std::vector<Encoding::BackedObject> objects;
    std::vector<Encoding::BackedChainEnd> chains;
    std::set<Crypto::Hash256> stretches;          // the names of the stretches that were handed over and are in no chain's end yet
    std::vector<Crypto::Hash256> credentialLists; // the names of the lists, as the store handed them over
    std::vector<Crypto::Hash256> frontier;
  };

  void Use(Encoding::BackupBook&& _book) noexcept;
  void Keep(Encoding::BackupBook&& _book, std::function<void(bool)>&& _onKept) noexcept;
  [[nodiscard]] Encoding::BackupState State() const noexcept;
  [[nodiscard]] const Encoding::NamedNode* FindNode(Encoding::NodeRole _role) const noexcept;
  [[nodiscard]] static Crypto::Hash256 NameOfNode(const Encoding::NamedNode& _node) noexcept;

  void Begin() noexcept;
  void Fail(Encoding::BackupTrouble _trouble) noexcept;
  [[nodiscard]] bool IsRun(std::uint64_t _number) const noexcept;

  /// The one way out. Whether the request was handed to a session: where not, the backup has failed already.
  void Send(const Encoding::NamedNode& _node, const Encoding::NodeRequest& _request, std::span<const std::uint8_t> _wholeItem,
            OnNodeAnswer&& _onAnswer) noexcept;
  void AskStore(const Encoding::BackupQuestion& _question, std::function<void(Encoding::BackupAnswer&&)>&& _onAnswer) noexcept;

  void SendLog(const Encoding::NamedNode& _node, std::size_t _from, OnDone&& _onDone) noexcept;
  [[nodiscard]] bool ListSuspensions() noexcept;
  void ReadPart() noexcept;
  void AskWhatIsThere(std::size_t _from) noexcept;
  void SendNextWanted() noexcept;
  void ReadItem(std::vector<std::uint8_t>&& _read, OnDone&& _onDone) noexcept;
  void SendItem(const Encoding::NamedNode& _node, const Encoding::NodeItemName& _name, std::vector<std::uint8_t>&& _bytes,
                OnDone&& _onDone) noexcept;
  void PutPiece(const Encoding::NamedNode& _node, const Encoding::NodeItemName& _name,
                const std::shared_ptr<const std::vector<std::uint8_t>>& _bytes, std::uint32_t _offsetBytes, std::size_t _triesLeft,
                OnDone&& _onDone) noexcept;
  void ReadBack(const Encoding::NamedNode& _node, const Encoding::NodeItemName& _name,
                const std::shared_ptr<const std::vector<std::uint8_t>>& _bytes, std::uint32_t _offsetBytes, OnDone&& _onDone) noexcept;
  void SignManifest() noexcept;
  void Publish(Encoding::BackupHead&& _head, std::vector<std::uint8_t>&& _manifest,
               std::optional<std::vector<std::uint8_t>>&& _locks) noexcept;
  void PublishManifest(Encoding::BackupHead&& _head, std::vector<std::uint8_t>&& _manifest) noexcept;
  void Finish(std::uint64_t _generation) noexcept;

  ServingParts& m_parts;
  std::vector<Encoding::KnownMachine> m_known;
  Encoding::BackupBook m_book;
  bool m_isRead = false;
  bool m_isKeeping = false;
  std::optional<Run> m_run;
  std::uint64_t m_runCount = 0;
  Encoding::BackupTrouble m_trouble = Encoding::BackupTrouble::None;
  bool m_hasFailed = false;
  std::uint64_t m_nextRunNanoseconds = Platform::WAIT_FOREVER; // by the monotonic clock
  /// What each node was seen to have or to have taken, in this life of the process: by node, the names.
  std::map<Crypto::Hash256, std::set<Encoding::NodeItemName>> m_seen;
  std::map<Crypto::Hash256, std::set<Crypto::Hash256>> m_sentEvents;
};

} // namespace Neuron::BrokerCore
