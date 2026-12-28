// ObjectStoreCore/ContentKeeping.h
//
// Which chunks stay on this device, and whether a task could be gone on with here alone (Design/Objects.md, "Where data
// lives"; ADR-117).
//
// A home device's store keeps everything. A cache device's holds every change, manifest and epoch's record, and of the
// chunks those that a pinned task needs and those that were used lately. When the others take more room than they may, the
// objects that were used longest ago give way. A chunk is only dropped when another home device has shown that it holds a
// version that names it.
//
// A task is ready for when there is no network once every item it needs is here, was read back from the byte store by this
// process and is what its name says, and this device was handed the key to all of it. The apps of its active objects are
// among what it needs. That is worked out anew whenever
// something was stored or dropped, so it is withdrawn as it was given.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RuntimeStoreCalls.h"
#include "Encoding/StoreRecord.h"
#include "ObjectStoreCore/ItemFetching.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How long after one look at what is kept the next one is taken, whatever was stored in between: a look goes through
/// everything the pinned tasks need. Not measured.
inline constexpr std::uint64_t KEEPING_LOOK_NANOSECONDS = 1'000'000'000;

/// An object that was used within this time gives nothing away: a program may be about to name a chunk it was just told is
/// here.
inline constexpr std::uint64_t KEEPING_USED_NANOSECONDS = 60'000'000'000;

/// How many chunks of versions without content are remembered as asked for in vain, so that the next have their turn.
/// Beyond it they stay wanted, and what comes after them waits (AGENTS.md R16).
inline constexpr std::size_t CONTENT_TRIED_MAX = 65'536;

/// How many items are fetched for pinned tasks at once. The rest of ItemFetching's room is for what somebody waits for.
inline constexpr std::size_t KEEPING_FETCH_MAX = FETCH_ITEMS_MAX / 2;

class ContentKeeping
{
public:
  using StoredItem = std::pair<Encoding::ItemKind, Crypto::Hash256>;
  /// What one other home device has shown of a chain: the number up to which it holds every change, and the numbers
  /// inside which it vouches for no content, since it took a version there without its chunks or may (ADR-130).
  struct ShownChain
  {
    std::uint64_t number = 0;
    std::vector<Sync::NumberSpan> withoutContent;
  };
  /// For each device's chain, what each other home device has shown of it. A change's content is shown where one of
  /// them holds the change and vouches for it.
  using ShownNumbers = std::map<Crypto::Hash256, std::vector<ShownChain>>;

  /// Both outlive this.
  ContentKeeping(ObjectStorage& _storage, ItemFetching& _fetching) noexcept;

  void State(Encoding::StatePinned _pinned) noexcept;
  /// The key group that epochs' keys are wrapped for when they are for this device.
  void NoteReader(const Crypto::Hash256& _self, const Crypto::Hash256& _group) noexcept;
  void NoteUse(const Crypto::Hash256& _object, std::uint64_t _nowNanoseconds) noexcept;
  /// Another device has shown something new, so more may give way.
  void NoteShown() noexcept;
  /// A round with a device came to its end: what nobody could give is asked for once more.
  void NoteHeard() noexcept;
  /// The devices that can be asked for single items now.
  void NoteReachable(std::vector<Crypto::Hash256> _devices) noexcept;
  /// A device answered a question for single items. Where more content is asked for than at once, the next is due.
  void NoteFetchAnswered() noexcept;

  /// Works out what each task lacks, asks for it, and lets go of what has to give way. Does nothing while a look is not due.
  void Advance(std::uint64_t _nowNanoseconds, const std::function<ShownNumbers()>& _shown) noexcept;
  [[nodiscard]] std::uint64_t NextLookNanoseconds() const noexcept;

  /// As it is now. Nothing for a task that is not pinned.
  [[nodiscard]] std::optional<Encoding::OfflineStateRead> StateOf(const Crypto::Hash256& _task) noexcept;
  /// The tasks that became ready, or are ready no longer, since this was last asked.
  [[nodiscard]] std::set<Crypto::Hash256> TakeChangedTasks() noexcept;

  // ── For what gives old versions up (ADR-130) ──

  /// Whether a version is here with its manifest and every chunk, all of it durable and read back from the byte store
  /// in this life of the process, or there when it opened.
  [[nodiscard]] bool IsReadBackWhole(const Crypto::Hash256& _version) const noexcept;
  /// A version that is to be read back although no task needs it: the head beside which something is about to go.
  /// It is asked for at each look that wants it.
  void WantReadBack(const Crypto::Hash256& _version) noexcept;
  /// Whether something of the object was read or written within KEEPING_USED_NANOSECONDS.
  [[nodiscard]] bool WasUsedLately(const Crypto::Hash256& _object, std::uint64_t _nowNanoseconds) const noexcept;

  // ── Reading back ──

  /// An item to be read back and held against its name, or none.
  [[nodiscard]] std::optional<StoredItem> NextToReadBack() const noexcept;
  /// What was read. If it is not what its name says, the store can't be trusted, and ends.
  void NoteReadBack(const StoredItem& _item, std::span<const std::uint8_t> _bytes) noexcept;

private:
  struct Task
  {
    Encoding::PinnedTask pinned;
    Encoding::OfflineStateRead read;
  };

  /// What a task needs as far as this store knows.
  struct Needs
  {
    std::map<StoredItem, NeededItem> items;
    std::map<Crypto::Hash256, Crypto::Hash256> epochs; // with their objects
    bool isUnknown = false;                            // an object is not known here
  };

  [[nodiscard]] Needs NeedsOf(const Encoding::PinnedTask& _task) const noexcept;
  void AddVersion(const Crypto::Hash256& _write, Needs& _needs) const noexcept;
  void AddGrants(Needs& _needs) const noexcept;
  void Look() noexcept;
  /// The chunks of versions that a home device took without content are still asked of the others, since one that
  /// kept them may yet be met, and a version whose chunks have all come is noted as here again (ADR-130). What this
  /// store gave up itself is not asked for.
  void LookForContent(std::set<ItemFetching::ItemKey>& _behind, std::vector<NeededItem>& _toFetch) noexcept;
  void MakeRoom(std::uint64_t _nowNanoseconds, const ShownNumbers& _shown) noexcept;
  [[nodiscard]] bool WasReadBack(const StoredItem& _item, const HeldItem& _held) const noexcept;
  /// A grant that gives this device the key to an epoch, or none.
  [[nodiscard]] const Crypto::Hash256* GrantOf(const Crypto::Hash256& _epoch) const noexcept;
  [[nodiscard]] bool HasKeyTo(const Crypto::Hash256& _epoch) const noexcept;
  /// The size of a chunk that is here, or that a device has said.
  [[nodiscard]] std::uint64_t BytesOf(const StoredItem& _item) const noexcept;
  [[nodiscard]] bool IsStale() const noexcept;

  ObjectStorage& m_storage;
  ItemFetching& m_fetching;
  bool m_isStated = false;
  std::vector<Task> m_tasks; // in the order they were stated
  std::uint64_t m_pinnedBytesMax = 0;
  std::uint64_t m_recentBytesMax = 0;
  std::optional<Crypto::Hash256> m_unwrappingGroup;
  Crypto::Hash256 m_self{}; // where the group is known

  // As of the last look.
  std::set<StoredItem> m_pinned; // what the tasks need that fit
  std::uint64_t m_pinnedHeldBytes = 0;
  std::set<StoredItem> m_toReadBack;
  std::uint64_t m_lookedReceipt = 0;
  std::size_t m_lookedGrantCount = 0;
  bool m_awaitsDurable = false; // something is here that no read back would say anything about yet
  bool m_isDirty = false;
  /// Chunks of versions without content that were asked for and that no device that can be reached could give. They make way for the
  /// next ones until a round with a device has come to its end again.
  std::set<Crypto::Hash256> m_contentTried;
  std::vector<Crypto::Hash256> m_reachable;
  bool m_hasMoreContent = false; // more of it is to be asked for than there was room for at the last look
  std::uint64_t m_lookedNanoseconds = 0;

  std::set<Crypto::Hash256> m_headsToReadBack;           // versions, for VersionAging; taken at the next look
  std::set<StoredItem> m_readBack;                       // since this process opened the store, or the store was written anew
  std::uint64_t m_rewriteCount = 0;                      // of the store, when m_readBack was last right
  std::set<Crypto::Hash256> m_epochsForThis;             // whose records wrap the key for this device
  std::map<Crypto::Hash256, std::uint32_t> m_chunkBytes; // of what the tasks need, here or not, where known
  std::map<Crypto::Hash256, std::uint64_t> m_usedNanoseconds;
  std::set<Crypto::Hash256> m_changedTasks;
};

} // namespace Neuron::ObjectStoreCore
