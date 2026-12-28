// ObjectStoreCore/ContentKeeping.cpp
#include "pch.h"
#include "ObjectStoreCore/ContentKeeping.h"

#include "Encoding/EpochRecord.h"
#include "Ipc/Frame.h"

#include <algorithm>
#include <iterator>

namespace Neuron::ObjectStoreCore
{

using Encoding::ItemKind;
using Encoding::OfflineState;

namespace
{

/// The last record of an item that is held.
[[nodiscard]] std::uint64_t LastRecordOf(const HeldItem& _held) noexcept
{
  return _held.firstRecord + ((_held.itemBytes - 1) / Encoding::ITEM_PIECE_BYTES_MAX);
}

} // namespace

ContentKeeping::ContentKeeping(ObjectStorage& _storage, ItemFetching& _fetching) noexcept
  : m_storage(_storage),
    m_fetching(_fetching)
{
}

void ContentKeeping::State(Encoding::StatePinned _pinned) noexcept
{
  std::vector<Task> tasks;
  for (Encoding::PinnedTask& pinned : _pinned.tasks)
  {
    // One that was pinned before keeps the state it was last told of, so that only a change of it is told.
    const auto before = std::ranges::find(m_tasks, pinned.task, [](const Task& _task) { return _task.pinned.task; });
    tasks.push_back({.pinned = std::move(pinned), .read = before == m_tasks.end() ? Encoding::OfflineStateRead{} : before->read});
  }
  m_tasks = std::move(tasks);
  m_pinnedBytesMax = _pinned.pinnedBytesMax;
  m_recentBytesMax = _pinned.recentBytesMax;
  m_isStated = true;
  m_isDirty = true;
  m_lookedNanoseconds = 0;
}

void ContentKeeping::NoteReader(const Crypto::Hash256& _self, const Crypto::Hash256& _group) noexcept
{
  if (m_unwrappingGroup != _group)
  {
    // The records that were read back said whom they are for, and nobody was listening.
    std::erase_if(m_readBack, [](const StoredItem& _item) { return _item.first == ItemKind::EpochRecord; });
    m_isDirty = true;
  }
  m_unwrappingGroup = _group;
  m_self = _self;
}

void ContentKeeping::NoteUse(const Crypto::Hash256& _object, std::uint64_t _nowNanoseconds) noexcept
{
  if (m_storage.Index().FindObject(_object) != nullptr)
  {
    m_usedNanoseconds[_object] = _nowNanoseconds;
  }
}

void ContentKeeping::NoteShown() noexcept
{
  m_isDirty = true;
}

void ContentKeeping::NoteHeard() noexcept
{
  // Each device is asked once for each round with it that came to its end (ADR-130), as it is for any single item.
  m_isDirty = m_isDirty || !m_contentTried.empty();
  m_contentTried.clear();
}

void ContentKeeping::NoteReachable(std::vector<Crypto::Hash256> _devices) noexcept
{
  m_reachable = std::move(_devices);
}

void ContentKeeping::NoteFetchAnswered() noexcept
{
  m_isDirty = m_isDirty || m_hasMoreContent;
}

bool ContentKeeping::IsStale() const noexcept
{
  return m_isStated && (m_isDirty || m_lookedReceipt != m_storage.Receipt() || m_lookedGrantCount != m_storage.OpenedGrantCount() ||
                        m_awaitsDurable || m_rewriteCount != m_storage.RewriteCount());
}

std::uint64_t ContentKeeping::NextLookNanoseconds() const noexcept
{
  if (!IsStale())
  {
    return Ipc::NO_DEADLINE;
  }
  return m_lookedNanoseconds == 0 ? 0 : m_lookedNanoseconds + KEEPING_LOOK_NANOSECONDS;
}

void ContentKeeping::Advance(std::uint64_t _nowNanoseconds, const std::function<ShownNumbers()>& _shown) noexcept
{
  if (NextLookNanoseconds() > _nowNanoseconds)
  {
    return;
  }
  m_lookedNanoseconds = _nowNanoseconds;
  Look();
  if (m_storage.Index().IsCacheStore() && m_storage.Index().ChunkBytes() - m_pinnedHeldBytes > m_recentBytesMax)
  {
    MakeRoom(_nowNanoseconds, _shown());
  }
}

// ── What a task needs ──

void ContentKeeping::AddVersion(const Crypto::Hash256& _write, Needs& _needs) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  const HeldChange* change = index.FindChange(_write);
  const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
  if (manifest == nullptr || !change->manifest)
  {
    return; // the creation, which is a head until something follows it
  }
  const auto add = [&](Sync::NeededKind _kind, ItemKind _stored, const Crypto::Hash256& _name)
  {
    _needs.items.try_emplace(StoredItem{_stored, _name},
                             NeededItem{.kind = _kind, .name = _name, .change = _write, .object = change->object});
  };
  add(Sync::NeededKind::Manifest, ItemKind::Manifest, *change->manifest);
  for (const Crypto::Hash256& chunk : manifest->chunks)
  {
    add(Sync::NeededKind::Chunk, ItemKind::Chunk, chunk);
  }
  for (const Crypto::Hash256& epoch : manifest->epochs)
  {
    add(Sync::NeededKind::Epoch, ItemKind::EpochRecord, epoch);
    _needs.epochs.try_emplace(epoch, change->object);
  }
}

ContentKeeping::Needs ContentKeeping::NeedsOf(const Encoding::PinnedTask& _task) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  Needs needs;
  // An active object runs a component of the app that its creation names, and an app is an object whose versions hold its
  // components (ADR-096). So the app is needed as well, stated or not.
  std::set<Crypto::Hash256> names(_task.objects.begin(), _task.objects.end());
  for (const Crypto::Hash256& name : _task.objects)
  {
    const HeldObject* object = index.FindObject(name);
    if (object != nullptr && object->creation.binding)
    {
      names.insert(object->creation.binding->app);
    }
  }
  for (const Crypto::Hash256& name : names)
  {
    const HeldObject* object = index.FindObject(name);
    if (object == nullptr)
    {
      needs.isUnknown = true;
      continue;
    }
    // The value of a merge object is made from every version, and any other's is its last version's.
    if (std::holds_alternative<Encoding::MergeMode>(object->creation.mode))
    {
      for (const Crypto::Hash256& write : object->writes)
      {
        AddVersion(write, needs);
      }
    }
    else
    {
      for (const Crypto::Hash256& head : m_storage.HeadsFor(name))
      {
        AddVersion(head, needs);
      }
    }
  }
  AddGrants(needs);
  return needs;
}

void ContentKeeping::AddGrants(Needs& _needs) const noexcept
{
  for (const auto& [epoch, object] : _needs.epochs)
  {
    const Crypto::Hash256* grant = m_epochsForThis.contains(epoch) ? nullptr : GrantOf(epoch);
    if (grant != nullptr)
    {
      _needs.items.try_emplace(StoredItem{ItemKind::KeyGrant, *grant}, NeededItem{});
    }
  }
}

const Crypto::Hash256* ContentKeeping::GrantOf(const Crypto::Hash256& _epoch) const noexcept
{
  return m_unwrappingGroup ? m_storage.FindGrantThatOpens(_epoch, *m_unwrappingGroup, m_self) : nullptr;
}

bool ContentKeeping::HasKeyTo(const Crypto::Hash256& _epoch) const noexcept
{
  return m_epochsForThis.contains(_epoch) || GrantOf(_epoch) != nullptr;
}

bool ContentKeeping::WasReadBack(const StoredItem& _item, const HeldItem& _held) const noexcept
{
  // All that was there at the start was read then and held against its name (StoreIndex::TakeRecord). An epoch's record is
  // read once more, since it says whom the key is wrapped for.
  return (_item.first != ItemKind::EpochRecord && LastRecordOf(_held) <= m_storage.OpenedCount()) || m_readBack.contains(_item);
}

std::uint64_t ContentKeeping::BytesOf(const StoredItem& _item) const noexcept
{
  if (_item.first != ItemKind::Chunk)
  {
    return 0; // it stays, whatever is pinned
  }
  if (const HeldItem* held = m_storage.Index().FindItem(_item.first, _item.second))
  {
    return held->itemBytes;
  }
  if (const auto size = m_fetching.SizeOf({Sync::NeededKind::Chunk, _item.second}))
  {
    return *size;
  }
  const auto known = m_chunkBytes.find(_item.second);
  return known == m_chunkBytes.end() ? 0 : known->second;
}

void ContentKeeping::Look() noexcept
{
  const StoreIndex& index = m_storage.Index();
  if (m_rewriteCount != m_storage.RewriteCount())
  {
    // Every item is in a store that was written and not read (ADR-114). What a record said of whom a key is for stays true.
    m_rewriteCount = m_storage.RewriteCount();
    m_readBack.clear();
  }
  m_isDirty = false;
  m_awaitsDurable = false;
  m_lookedReceipt = m_storage.Receipt();
  m_lookedGrantCount = m_storage.OpenedGrantCount();
  m_pinned.clear();
  m_toReadBack.clear();
  std::map<Crypto::Hash256, std::uint32_t> sizes; // of the chunks that are needed, here or not
  std::set<ItemFetching::ItemKey> behind;
  std::vector<NeededItem> toFetch;
  std::uint64_t pinnedBytes = 0;
  for (Task& task : m_tasks)
  {
    const Needs needs = NeedsOf(task.pinned);
    Encoding::OfflineStateRead read{.state = OfflineState::Ready, .neededCount = needs.items.size(), .readyCount = 0, .missingKeys = {}};
    std::uint64_t taskBytes = 0;
    for (const auto& [item, needed] : needs.items)
    {
      const std::uint64_t bytes = BytesOf(item);
      taskBytes += m_pinned.contains(item) ? 0 : bytes;
      const HeldItem* held = index.FindItem(item.first, item.second);
      if (held != nullptr && WasReadBack(item, *held))
      {
        ++read.readyCount;
      }
      if (bytes != 0)
      {
        // It is remembered while it is needed. Otherwise a task that did not fit would seem to once its chunks were dropped,
        // and be fetched again.
        sizes.emplace(item.second, static_cast<std::uint32_t>(bytes));
      }
    }
    for (const auto& [epoch, object] : needs.epochs)
    {
      const HeldItem* record = index.FindItem(ItemKind::EpochRecord, epoch);
      const bool isRead = record != nullptr && WasReadBack({ItemKind::EpochRecord, epoch}, *record);
      if (isRead && !HasKeyTo(epoch) && read.missingKeys.size() != Encoding::MISSING_KEYS_MAX)
      {
        read.missingKeys.push_back({.object = object, .epoch = epoch});
      }
    }
    const bool fits = !index.IsCacheStore() || taskBytes <= m_pinnedBytesMax - std::min(m_pinnedBytesMax, pinnedBytes);
    if (fits)
    {
      pinnedBytes += taskBytes;
      for (const auto& [item, needed] : needs.items)
      {
        m_pinned.insert(item);
        const HeldItem* held = index.FindItem(item.first, item.second);
        if (held == nullptr)
        {
          behind.emplace(needed.kind, needed.name);
          toFetch.push_back(needed);
        }
        else if (!WasReadBack(item, *held))
        {
          const bool isDurable = m_storage.IsRecordDurable(LastRecordOf(*held));
          m_awaitsDurable = m_awaitsDurable || !isDurable;
          if (isDurable)
          {
            m_toReadBack.insert(item);
          }
        }
      }
    }
    if (needs.isUnknown)
    {
      read.state = OfflineState::Unknown;
    }
    else if (!fits)
    {
      read.state = OfflineState::OverBudget;
    }
    else if (read.readyCount != read.neededCount)
    {
      read.state = OfflineState::Arriving;
    }
    else if (!read.missingKeys.empty())
    {
      read.state = OfflineState::KeyMissing;
    }
    if ((read.state == OfflineState::Ready) != (task.read.state == OfflineState::Ready))
    {
      m_changedTasks.insert(task.pinned.task);
    }
    task.read = std::move(read);
  }
  m_chunkBytes = std::move(sizes);
  m_pinnedHeldBytes = 0;
  for (const StoredItem& item : m_pinned)
  {
    const HeldItem* held = item.first == ItemKind::Chunk ? index.FindItem(item.first, item.second) : nullptr;
    m_pinnedHeldBytes += held == nullptr ? 0 : held->itemBytes;
  }
  LookForContent(behind, toFetch);
  for (const Crypto::Hash256& version : std::exchange(m_headsToReadBack, {}))
  {
    Needs needs;
    AddVersion(version, needs);
    for (const auto& [item, needed] : needs.items)
    {
      const HeldItem* held = index.FindItem(item.first, item.second);
      if (held == nullptr || WasReadBack(item, *held))
      {
        continue;
      }
      const bool isDurable = m_storage.IsRecordDurable(LastRecordOf(*held));
      m_awaitsDurable = m_awaitsDurable || !isDurable;
      if (isDurable)
      {
        m_toReadBack.insert(item);
      }
    }
  }
  m_fetching.KeepOnly(behind);
  for (std::size_t place = 0; place != std::min(toFetch.size(), KEEPING_FETCH_MAX); ++place)
  {
    static_cast<void>(m_fetching.Want(toFetch[place], FetchUrgency::Behind)); // where there is no room, at a later look
  }
}

std::optional<Encoding::OfflineStateRead> ContentKeeping::StateOf(const Crypto::Hash256& _task) noexcept
{
  if (IsStale())
  {
    Look();
    m_isDirty = m_storage.Index().IsCacheStore(); // nothing was made to give way
  }
  const auto found = std::ranges::find(m_tasks, _task, [](const Task& _one) { return _one.pinned.task; });
  return found == m_tasks.end() ? std::nullopt : std::optional(found->read);
}

std::set<Crypto::Hash256> ContentKeeping::TakeChangedTasks() noexcept
{
  return std::exchange(m_changedTasks, {});
}

// ── Reading back ──

std::optional<ContentKeeping::StoredItem> ContentKeeping::NextToReadBack() const noexcept
{
  return m_toReadBack.empty() ? std::nullopt : std::optional(*m_toReadBack.begin());
}

bool ContentKeeping::IsReadBackWhole(const Crypto::Hash256& _version) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  const HeldChange* change = index.FindChange(_version);
  const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
  if (manifest == nullptr || m_rewriteCount != m_storage.RewriteCount())
  {
    return false;
  }
  const auto isReadBack = [&](ItemKind _kind, const Crypto::Hash256& _name)
  {
    const HeldItem* held = index.FindItem(_kind, _name);
    return held != nullptr && m_storage.IsRecordDurable(LastRecordOf(*held)) && WasReadBack({_kind, _name}, *held);
  };
  return isReadBack(ItemKind::Manifest, change->manifest.value_or(Crypto::Hash256{})) &&
         std::ranges::all_of(manifest->chunks, [&](const Crypto::Hash256& _chunk) { return isReadBack(ItemKind::Chunk, _chunk); });
}

void ContentKeeping::WantReadBack(const Crypto::Hash256& _version) noexcept
{
  m_headsToReadBack.insert(_version);
  m_isDirty = true;
}

bool ContentKeeping::WasUsedLately(const Crypto::Hash256& _object, std::uint64_t _nowNanoseconds) const noexcept
{
  const auto used = m_usedNanoseconds.find(_object);
  return used != m_usedNanoseconds.end() && used->second != 0 && _nowNanoseconds - used->second < KEEPING_USED_NANOSECONDS;
}

void ContentKeeping::LookForContent(std::set<ItemFetching::ItemKey>& _behind, std::vector<NeededItem>& _toFetch) noexcept
{
  const StoreIndex& index = m_storage.Index();
  if (index.IsCacheStore())
  {
    return; // it keeps the chunks of no old version, and takes them when somebody reads
  }
  m_hasMoreContent = false;
  Encoding::VersionNotesEntry here{.notes = {}, .chunks = {}, .identityTurn = {}};
  for (const auto& [version, noted] : index.VersionNotes())
  {
    const HeldChange* change = noted.content == VersionContent::WithoutContent ? index.FindChange(version) : nullptr;
    const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
    if (manifest == nullptr)
    {
      continue;
    }
    bool isWhole = true;
    for (const Crypto::Hash256& chunk : manifest->chunks)
    {
      if (index.FindItem(ItemKind::Chunk, chunk) != nullptr)
      {
        continue;
      }
      isWhole = false;
      // As many as are fetched at once, in the order of the versions' names, which is the same at every look. One that
      // no device that can be reached could give makes way, so that the rest has its turn as these come or turn out to
      // be nowhere. While one of them has yet to answer it stays: the device that gave it up answers first.
      const ItemFetching::ItemKey key{Sync::NeededKind::Chunk, chunk};
      const bool isTried =
        m_contentTried.contains(chunk) || (m_fetching.HasComeToNothing(key) && !m_fetching.MayStillCome(key, m_reachable) &&
                                           m_contentTried.size() < CONTENT_TRIED_MAX && m_contentTried.insert(chunk).second);
      if (isTried || _behind.contains(key))
      {
        continue;
      }
      if (_toFetch.size() >= KEEPING_FETCH_MAX)
      {
        m_hasMoreContent = true;
        continue;
      }
      if (_behind.insert(key).second)
      {
        _toFetch.push_back({.kind = Sync::NeededKind::Chunk, .name = chunk, .change = version, .object = change->object});
      }
    }
    if (isWhole && here.notes.size() != Encoding::VERSION_NOTES_MAX)
    {
      here.notes.push_back({.version = version, .kind = Encoding::VersionNoteKind::ContentIsHere, .day = 0, .device = {}});
    }
  }
  if (here.notes.empty())
  {
    return;
  }
  Encoding::StoreCommit commit;
  commit.entries.emplace_back(std::move(here));
  // As this store's own, so that the judge holds it against the chunks once more. Without room now, it is said at a
  // later look. Until then the state is worked out from the chunks, as it is for good if the judge refuses the note.
  const auto committed = m_storage.Commit(commit, {}, CommitOrigin::Own);
  m_isDirty = m_isDirty || (!committed && committed.error().fault == StoreFault::TooMuchWaiting);
}

void ContentKeeping::NoteReadBack(const StoredItem& _item, std::span<const std::uint8_t> _bytes) noexcept
{
  if (Encoding::NameOfItem(_item.first, _bytes) != _item.second)
  {
    m_storage.FailForItem();
    return;
  }
  m_toReadBack.erase(_item);
  m_readBack.insert(_item);
  m_isDirty = m_isDirty || m_toReadBack.empty();
  if (_item.first != ItemKind::EpochRecord || !m_unwrappingGroup)
  {
    return;
  }
  const auto record = Encoding::ReadEpochRecord(_bytes);
  if (record && std::ranges::contains(record->readers, *m_unwrappingGroup, &Encoding::WrappedKey::keyGroup))
  {
    m_epochsForThis.insert(_item.second);
  }
}

// ── Making room ──

void ContentKeeping::MakeRoom(std::uint64_t _nowNanoseconds, const ShownNumbers& _shown) noexcept
{
  const StoreIndex& index = m_storage.Index();
  // Down to a little less than it may be, so that not every chunk that comes makes another give way.
  const std::uint64_t target = m_pinnedHeldBytes + m_recentBytesMax - (m_recentBytesMax / 8);
  std::uint64_t left = index.ChunkBytes();

  // When each object was used, or else when its last version came: the store does not remember a use through a restart.
  struct Candidate
  {
    std::uint64_t usedNanoseconds = 0;
    std::uint64_t lastRecord = 0;
    const HeldObject* object = nullptr;
  };
  std::vector<Candidate> candidates;
  std::set<Crypto::Hash256> inUse; // the chunks of those that were used a moment ago. Another object may name them too
  const auto addInUse = [&index, &inUse](const HeldObject& _object)
  {
    for (const Crypto::Hash256& write : _object.writes)
    {
      const HeldChange* change = index.FindChange(write);
      const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
      if (manifest != nullptr)
      {
        inUse.insert(manifest->chunks.begin(), manifest->chunks.end());
      }
    }
  };
  bool isAnyInUse = false;
  for (const auto& [name, object] : index.Objects())
  {
    const auto used = m_usedNanoseconds.find(name);
    const std::uint64_t usedNanoseconds = used == m_usedNanoseconds.end() ? 0 : used->second;
    const bool isInUse = usedNanoseconds != 0 && _nowNanoseconds - usedNanoseconds < KEEPING_USED_NANOSECONDS;
    if (isInUse)
    {
      isAnyInUse = true;
      addInUse(object);
    }
    if (object.writes.empty() || isInUse)
    {
      continue;
    }
    const HeldChange* last = index.FindChange(object.writes.back());
    const HeldItem* manifest = last == nullptr || !last->manifest ? nullptr : index.FindItem(ItemKind::Manifest, *last->manifest);
    candidates.push_back(
      {.usedNanoseconds = usedNanoseconds, .lastRecord = manifest == nullptr ? 0 : manifest->firstRecord, .object = &object});
  }
  std::ranges::sort(candidates, {}, [](const Candidate& _one) { return std::pair(_one.usedNanoseconds, _one.lastRecord); });

  const auto isShown = [&index, &_shown](const Crypto::Hash256& _write, const HeldChange& _change)
  {
    const auto shown = _shown.find(_change.device);
    const HeldChain* chain = index.FindChain(_change.device);
    // On a chain that forks, only the change on the line is the one that was shown.
    const auto vouches = [&_change](const ShownChain& _home)
    {
      return _change.number <= _home.number &&
             std::ranges::none_of(_home.withoutContent, [&_change](const Sync::NumberSpan& _span)
                                  { return _span.first <= _change.number && _change.number <= _span.last; });
    };
    return shown != _shown.end() && chain != nullptr && _change.number != 0 && std::ranges::any_of(shown->second, vouches) &&
           _change.number <= chain->line.size() && chain->line[static_cast<std::size_t>(_change.number - 1)].item == _write;
  };
  std::set<Crypto::Hash256> dropped;
  for (const Candidate& candidate : candidates)
  {
    for (const Crypto::Hash256& write : candidate.object->writes)
    {
      const HeldChange* change = index.FindChange(write);
      const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
      if (manifest == nullptr || !isShown(write, *change))
      {
        continue;
      }
      for (const Crypto::Hash256& chunk : manifest->chunks)
      {
        const HeldItem* held = index.FindItem(ItemKind::Chunk, chunk);
        if (left > target && held != nullptr && !m_pinned.contains({ItemKind::Chunk, chunk}) && !inUse.contains(chunk) &&
            dropped.insert(chunk).second)
        {
          left -= held->itemBytes;
        }
      }
    }
    if (left <= target)
    {
      break;
    }
  }
  m_isDirty = m_isDirty || (left > target && isAnyInUse); // it may give way later
  for (auto next = dropped.begin(); next != dropped.end();)
  {
    Encoding::DropChunksEntry drop;
    for (; next != dropped.end() && drop.names.size() != Encoding::DROPPED_CHUNKS_MAX; ++next)
    {
      drop.names.push_back(*next);
    }
    const std::vector<Crypto::Hash256> names = drop.names;
    Encoding::StoreCommit commit;
    commit.entries.emplace_back(std::move(drop));
    for (const Crypto::Hash256& name : names)
    {
      m_readBack.erase({ItemKind::Chunk, name}); // if it comes again it is stored anew
    }
    if (!m_storage.Commit(commit, {}, CommitOrigin::Settled))
    {
      m_isDirty = true; // there is room for it later
      return;
    }
  }
}

} // namespace Neuron::ObjectStoreCore
