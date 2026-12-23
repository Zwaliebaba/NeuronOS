// ObjectStoreCore/ObjectStorage.h
//
// The object store's one byte store and the index over it (ADR-054, ADR-055). Whatever is taken is in the index at
// once, so that the next writer is judged against it, and durable only later. Nobody may be told anything, not even
// what a read found, before all that was taken by then is durable: hence the receipts.
//
// There is one way back from a failure, and it is the one from a crash. Once this has failed the process ends, and the
// next one reads what is durable.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/CommitJudge.h"
#include "ObjectStoreCore/ItemReading.h"
#include "ObjectStoreCore/StoreIndex.h"
#include "Platform/Event.h"
#include "Platform/Identifiers.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <map>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How much may be taken and not yet handed to the port (AGENTS.md R16). It has room for the largest item several
/// times over; what comes on top of it is told Busy.
inline constexpr std::uint64_t WAITING_BYTES_MAX = std::uint64_t{64} << 20u;

/// The heads a broker has stated that are kept at once (AGENTS.md R16). They are forgotten together when there would be
/// more, and a broker states one again when a write of its own is refused for it.
inline constexpr std::size_t STATED_HEADS_MAX = 4096;

/// An epoch's record or a key grant, with which of the two it is.
using KeyRecord = std::pair<Encoding::ItemKind, std::vector<std::uint8_t>>;

/// Why this can't go on: the port, or what a record that was read says.
using StorageFailure = std::variant<Platform::PortFault, StoreFault>;

class ObjectStorage
{
public:
  /// The port outlives this.
  explicit ObjectStorage(Platform::Port& _port, std::uint64_t _heldBytesMax = HELD_BYTES_MAX) noexcept;

  // ── The port's side ──

  /// Asks for the byte store. Its records follow as events.
  void Open() noexcept;

  /// Takes an event of the port, whatever it is about.
  void Handle(const Platform::Event& _event) noexcept;

  /// Hands the port what waits, as far as it takes it, and asks for it to be made durable. One request is out at a
  /// time, so whatever is taken meanwhile shares the next.
  void WriteWaiting() noexcept;

  /// Whether every record has been read. Before that the index is not whole, and nothing may be asked of it.
  [[nodiscard]] bool IsOpen() const noexcept;

  [[nodiscard]] const std::optional<StorageFailure>& Failure() const noexcept;

  // ── Taking ──

  /// Stores an item under the name its own bytes give it.
  [[nodiscard]] std::expected<Crypto::Hash256, Refusal> KeepItem(Encoding::ItemKind _kind, std::vector<std::uint8_t> _item) noexcept;

  /// Stores the manifests and then the commit, or nothing. What this device makes now is Own. What another device made
  /// and sync brought is Settled: it may stand anywhere on its signer's chain, and whatever of it is here already is
  /// passed over.
  ///
  /// `_keyRecords` are epochs' records and key grants that the commit puts on this device's chain. They are stored before
  /// it, as the manifests are, and each is one its reader takes.
  [[nodiscard]] std::expected<void, Refusal> Commit(const Encoding::StoreCommit& _commit, std::vector<std::vector<std::uint8_t>> _manifests,
                                                    CommitOrigin _origin, std::vector<KeyRecord> _keyRecords = {},
                                                    const InheritedHeads& _inheritedHeads = {}) noexcept;

  /// Where the order of an object ends that an heir decides, as this device's broker judges it (ADR-077). It is kept in
  /// memory alone, and a write that an heir makes here moves it. Nothing is checked of it: a head that the object has no
  /// such write for is not given to anybody.
  void StateOrderHead(const Crypto::Hash256& _object, const Crypto::Hash256& _head) noexcept;
  /// Who inherits from whom, which says whose writes move the heads (StoreIndex::StateHeirs).
  void StateHeirs(const std::vector<Encoding::DeviceHeir>& _heirs) noexcept;
  /// The changes of an object that nothing follows, or the one a broker stated in their place. Empty where no such
  /// object is held.
  [[nodiscard]] std::vector<Crypto::Hash256> HeadsFor(const Crypto::Hash256& _object) const noexcept;

  // ── Reading back ──

  /// Asks for the records that `_reading` lacks, as many at once as the port takes, and hands them to it as they come.
  /// Asked again for the same one, it goes on. It is one at a time, and outlives its reading or ends it with StopReading.
  void ReadFor(ItemReading& _reading) noexcept;
  void StopReading() noexcept;

  // ── Answering ──

  [[nodiscard]] const StoreIndex& Index() const noexcept;

  /// Everything taken so far. An answer that is made now may be given once IsDurable says so of this.
  [[nodiscard]] std::uint64_t Receipt() const noexcept;
  [[nodiscard]] bool IsDurable(std::uint64_t _receipt) const noexcept;
  /// How many records there were when the store was opened. Each was read then, and every item held against its name.
  [[nodiscard]] std::uint64_t OpenedCount() const noexcept;

  /// Ends this as for a record that can't be read: an item was read back and is not what its name says.
  void FailForItem() noexcept;

private:
  using Records = std::vector<std::vector<std::uint8_t>>;

  void Fail(const StorageFailure& _failure) noexcept;
  /// Whether the records may be queued, and whether what they bring, `_heldBytes`, may be held.
  [[nodiscard]] std::expected<void, StoreFault> CheckRoom(const Records& _records, std::uint64_t _heldBytes) const noexcept;
  void TakeReadRecord(std::uint64_t _record, std::span<const std::uint8_t> _bytes) noexcept;
  void Queue(Records _records) noexcept;

  Platform::Port& m_port;
  std::optional<Platform::StoreId> m_store;
  std::optional<StorageFailure> m_failure;
  StoreIndex m_index;
  std::map<Crypto::Hash256, Crypto::Hash256> m_statedHeads; // by object
  bool m_isOpen = false;
  bool m_isFull = false;
  bool m_isFlushing = false;
  std::deque<std::vector<std::uint8_t>> m_waiting;
  std::uint64_t m_waitingBytes = 0;
  // Counts of records from the store's first on: taken here, handed to the port, and durable.
  std::uint64_t m_openedCount = 0;
  std::uint64_t m_takenCount = 0;
  std::uint64_t m_writtenCount = 0;
  std::uint64_t m_durableCount = 0;
  /// Where each record the port was handed is, in their order: record number 1 first.
  std::vector<Platform::RecordPlace> m_places;
  ItemReading* m_reading = nullptr;
  std::deque<std::uint64_t> m_askedRecords; // of the port, which gives them in this order
};

} // namespace Neuron::ObjectStoreCore
