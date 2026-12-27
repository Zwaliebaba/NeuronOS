// ObjectStoreCore/ItemFetching.h
//
// Single items that this store lacks and somebody wants: a program that reads a chunk, or a task that is kept for when
// there is no network (Design/Objects.md, "Where data lives"; ADR-117). A round of sync takes everything one other device
// has. This asks for a few items by name, of whichever device can be reached, piece by piece.
//
// An item is put together from pieces of any device, and goes on where the last one stopped. Nothing is believed: what is
// whole is held against its name. If it is something else and more than one device gave of it, nobody can say who was wrong.
// It is then fetched again from one device alone, and the device that gives a whole item of another name is not asked for
// it again.
#pragma once

#include "Crypto/Hash256.h"
#include "ObjectStoreCore/ObjectStorage.h"
#include "ObjectStoreCore/SyncRound.h"
#include "Sync/SyncMessage.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

namespace Neuron::ObjectStoreCore
{

/// How many items are wanted at once, and from how much of unfinished ones on nothing new is begun (AGENTS.md R16).
inline constexpr std::size_t FETCH_ITEMS_MAX = 512;
inline constexpr std::uint64_t FETCH_BEGUN_BYTES_MAX = std::uint64_t{32} << 20u;

/// An item, and a change here that leads to it: the other device gives it only for that.
struct NeededItem
{
  Sync::NeededKind kind = Sync::NeededKind::Chunk;
  Crypto::Hash256 name{};
  Crypto::Hash256 change{};
  Crypto::Hash256 object{};
};

enum class FetchUrgency : std::uint8_t
{
  Waited, // somebody waits for it: it goes first
  Behind  // it is to be here when it is needed
};

class ItemFetching
{
public:
  using ItemKey = std::pair<Sync::NeededKind, Crypto::Hash256>;

  /// The storage outlives this.
  explicit ItemFetching(ObjectStorage& _storage) noexcept;

  // ── What is wanted ──

  /// False if there is no room for one more. One that is wanted already is asked for of every device again when somebody
  /// new waits for it.
  [[nodiscard]] bool Want(const NeededItem& _item, FetchUrgency _urgency) noexcept;
  /// Whether some of these devices has yet to say that it does not have the item, or that it can't be reached.
  [[nodiscard]] bool MayStillCome(const ItemKey& _key, std::span<const Crypto::Hash256> _devices) const noexcept;
  /// Whether some device has said that it can't give the item, nothing of it is here and nobody is asked for it now.
  [[nodiscard]] bool HasComeToNothing(const ItemKey& _key) const noexcept;
  /// Forgets what nobody waits for and is not among these any more.
  void KeepOnly(const std::set<ItemKey>& _behind) noexcept;
  /// How large an item is, once a device has said it.
  [[nodiscard]] std::optional<std::uint32_t> SizeOf(const ItemKey& _key) const noexcept;

  // ── Asking ──

  /// What to ask of a device now, while no question to it is out. `_isOneObject` keeps a question to one object, for a
  /// device that may not be asked for every object: the whole question would be refused for one.
  [[nodiscard]] std::optional<AskPeer> AskOf(const Crypto::Hash256& _device, bool _isOneObject) noexcept;
  /// The question could not be put, and nothing is known of the device.
  void NoteNotAsked(const Crypto::Hash256& _device) noexcept;
  /// It did not answer, or the broker would not carry the question. It has nothing for now.
  void NoteNotReached(const Crypto::Hash256& _device) noexcept;
  /// It was heard from: what it could not give before is asked for once more.
  void NoteHeard(const Crypto::Hash256& _device) noexcept;
  void TakeAnswer(const Crypto::Hash256& _device, const Sync::ItemsFetched& _fetched) noexcept;
  /// The versions that the answer taken last said stood long on its device, each a change it was asked about.
  [[nodiscard]] std::vector<Crypto::Hash256> TakeHeardStoodLong() noexcept;

  /// Stores what is whole and found no room before.
  void KeepWhole() noexcept;

private:
  struct Wanted
  {
    NeededItem item;
    FetchUrgency urgency = FetchUrgency::Behind;
    std::uint32_t itemBytes = 0;
    std::vector<std::uint8_t> bytes;
    std::set<Crypto::Hash256> givers;     // of the bytes that are here
    std::set<Crypto::Hash256> triedFor;   // the devices that have nothing for now
    std::set<Crypto::Hash256> brokenWith; // those that gave something else by this name
    bool isFromOne = false;               // it was put together wrong from several, and is now taken from one
    bool isWhole = false;                 // and waits for room in the store
    bool isAsked = false;                 // of a device whose answer is out
  };

  /// Nobody is asked for it, and some device said that it can't give it.
  [[nodiscard]] static bool IsIdle(const Wanted& _wanted) noexcept;
  void NoteHasNothing(const Crypto::Hash256& _device, Wanted& _wanted) noexcept;
  void TakePiece(const Crypto::Hash256& _device, Wanted& _wanted, const Sync::FetchedPiece& _piece) noexcept;
  void StartOver(Wanted& _wanted) noexcept;
  /// What it was asked for.
  std::set<ItemKey> EndQuestion(const Crypto::Hash256& _device) noexcept;
  [[nodiscard]] std::uint64_t BegunBytes() const noexcept;

  ObjectStorage& m_storage;
  std::map<ItemKey, Wanted> m_wanted;
  /// The questions that are out, by the device each was put to. An item may have come another way since.
  std::map<Crypto::Hash256, std::set<ItemKey>> m_questions;
  std::vector<Crypto::Hash256> m_heardStoodLong; // of one answer, at most what a question asks about
};

/// The largest an item of a kind can be.
[[nodiscard]] std::size_t CeilingOf(Sync::NeededKind _kind) noexcept;

} // namespace Neuron::ObjectStoreCore
