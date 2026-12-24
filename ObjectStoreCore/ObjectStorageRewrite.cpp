// ObjectStoreCore/ObjectStorageRewrite.cpp
//
// Writing the store anew under its other name (ADR-114). The steps, and what a crash leaves after each:
//
//   1. The chunks that changes name are marked. Nothing is written.
//   2. The other name is opened, and has to be empty. Its first record says that a copy begins: from here on it is half a
//      copy, which no start takes for a store.
//   3. Every item the index holds is read from the store, held against its name and written. Commits go on meanwhile,
//      into the store as ever.
//   4. Nothing is taken any more. The items that came meanwhile are written, then what the index holds beside items, as
//      commits that another index takes to hold the same. The index of the copy is made as it is written, and has to hold
//      what the store's index holds, or the copy is given up.
//   5. Once everything is durable in the old store, the last record says that the copy is whole. Once that is durable
//      too there are two whole stores that hold the same, and the copy is the store.
//   6. The old store is removed, and only then is anything taken again.
//
// Until step 5 a copy can be given up: it is removed, and the store goes on. After it there is no way back but a start.
#include "pch.h"
#include "ObjectStoreCore/ObjectStorage.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Neuron::ObjectStoreCore
{
namespace
{

/// The mark of a chunk that a change names. Changes stay, so it is never taken back.
constexpr std::uint32_t NAMED_MARK = 1;
/// How many names are looked at in a turn while chunks are marked.
constexpr std::size_t MARK_NAME_COUNT = 65536;
/// How many records the copy has asked of the port at once. The rest is for calls.
constexpr std::size_t COPY_ASK_COUNT_MAX = Platform::STORE_READ_COUNT_MAX / 4;
/// After this many passes over the items the rest is written while nothing is taken, however much it is.
constexpr std::uint32_t ITEM_PASS_COUNT_MAX = 3;
/// A pass that wrote no more than this leaves little for the next.
constexpr std::uint64_t LAST_PASS_ITEM_COUNT = 64;

} // namespace

bool ObjectStorage::IsQuiet() const noexcept
{
  return m_rewriting == Rewriting::LastItems || m_rewriting == Rewriting::Index || m_rewriting == Rewriting::Closing ||
         m_rewriting == Rewriting::Removing;
}

bool ObjectStorage::IsRewriting() const noexcept
{
  return m_rewriting != Rewriting::No;
}

std::uint64_t ObjectStorage::RewriteCount() const noexcept
{
  return m_rewriteCount;
}

std::optional<RewriteReport> ObjectStorage::TakeRewriteReport() noexcept
{
  return std::exchange(m_report, std::nullopt);
}

bool ObjectStorage::IsRewriteDue() const noexcept
{
  if (!m_isSpareFree || m_removal || m_storeBytes < std::max(m_rule.storeBytesMin, m_rewriteFromBytes))
  {
    return false;
  }
  // What the index holds is of use. It counts for a little more than its records are, so this errs towards waiting.
  const std::uint64_t liveBytes = std::min(m_storeBytes, m_index.ItemBytes() + m_index.HeldBytes());
  return m_storeBytes - liveBytes >= m_storeBytes / 100 * m_rule.deadPercentMin;
}

std::uint64_t ObjectStorage::RewriteWakeNanoseconds() const noexcept
{
  const auto after = [](std::uint64_t _from, std::uint64_t _span)
  { return _span > std::numeric_limits<std::uint64_t>::max() - _from ? std::numeric_limits<std::uint64_t>::max() : _from + _span; };
  switch (m_rewriting)
  {
  case Rewriting::Opening:
  case Rewriting::Items:
    return after(m_progressNanoseconds, m_rule.stallNanosecondsMax);
  case Rewriting::LastItems:
  case Rewriting::Index:
    return after(m_quietSinceNanoseconds, m_rule.quietNanosecondsMax);
  case Rewriting::Closing:
  case Rewriting::Removing:
    return after(after(m_quietSinceNanoseconds, m_rule.quietNanosecondsMax), m_rule.stallNanosecondsMax);
  case Rewriting::No:
  case Rewriting::Marking:
  case Rewriting::GivingUp:
    break;
  }
  return std::numeric_limits<std::uint64_t>::max();
}

bool ObjectStorage::AdvanceRewrite(std::uint64_t _nowNanoseconds) noexcept
{
  m_nowNanoseconds = _nowNanoseconds;
  if (m_failure || !m_isOpen)
  {
    return false;
  }
  if (m_rewriting == Rewriting::No)
  {
    if (!IsRewriteDue())
    {
      return false;
    }
    m_rewriting = Rewriting::Marking;
    m_bytesBefore = m_storeBytes;
  }
  if (m_rewriting == Rewriting::Marking)
  {
    if (!m_isMarked)
    {
      m_markedThrough = m_index.MarkNamedChunks(NAMED_MARK, m_markedThrough, MARK_NAME_COUNT);
      if (m_markedThrough)
      {
        return true;
      }
      m_isMarked = true;
    }
    BeginCopy();
    return false;
  }
  if (_nowNanoseconds >= RewriteWakeNanoseconds())
  {
    if (m_rewriting == Rewriting::Closing || m_rewriting == Rewriting::Removing)
    {
      // Two whole stores may be there, and which is the store is decided at the next start.
      Fail(Platform::PortFault::Failed);
    }
    else
    {
      GiveUp(RewriteReport::Outcome::TooSlow);
    }
    return false;
  }
  if (m_rewriting != Rewriting::Items && m_rewriting != Rewriting::LastItems && m_rewriting != Rewriting::Index &&
      m_rewriting != Rewriting::Closing)
  {
    return false; // an event goes on with it
  }
  if (!WriteCopyWaiting() || m_copy->isFull)
  {
    return false;
  }
  std::uint64_t turnBytes = 0;
  if (m_rewriting == Rewriting::Items || m_rewriting == Rewriting::LastItems)
  {
    switch (CopyItems(turnBytes))
    {
    case Step::Waiting:
      return false;
    case Step::More:
      return true;
    case Step::Done:
      break;
    }
    Copy& copy = *m_copy;
    if (m_rewriting == Rewriting::LastItems)
    {
      m_rewriting = Rewriting::Index; // nothing came since the pass began
    }
    else if (++copy.passCount >= ITEM_PASS_COUNT_MAX || copy.passCopiedCount <= LAST_PASS_ITEM_COUNT)
    {
      m_rewriting = Rewriting::LastItems;
      m_quietSinceNanoseconds = _nowNanoseconds;
    }
    copy.passCopiedCount = 0;
    return true;
  }
  if (m_rewriting == Rewriting::Index)
  {
    switch (CopyIndex(turnBytes))
    {
    case Step::Waiting:
      return false;
    case Step::More:
      return true;
    case Step::Done:
      break;
    }
    m_rewriting = Rewriting::Closing;
    if (!WriteCopyWaiting())
    {
      return false;
    }
  }
  // Closing.
  Copy& copy = *m_copy;
  if (copy.store && copy.waiting.empty() && !copy.isFlushing)
  {
    if (const auto asked = m_port.Flush(*copy.store); !asked)
    {
      Fail(asked.error());
      return false;
    }
    copy.isFlushing = true;
  }
  return false;
}

void ObjectStorage::BeginCopy() noexcept
{
  m_copy = std::make_unique<Copy>(m_heldBytesMax);
  m_progressNanoseconds = m_nowNanoseconds;
  const auto store = m_port.OpenStore(m_otherName);
  if (!store)
  {
    EndRewrite(RewriteReport::Outcome::NoRoom);
    return;
  }
  m_copy->store = *store;
  m_rewriting = Rewriting::Opening;
}

void ObjectStorage::HandleCopy(const Platform::Event& _event) noexcept
{
  Copy& copy = *m_copy;
  if (std::holds_alternative<Platform::RecordRead>(_event))
  {
    copy.isFound = true;
  }
  else if (const auto* opened = std::get_if<Platform::StoreOpened>(&_event))
  {
    if (copy.isFound || opened->recordCount != 0)
    {
      // Somebody put it there since this process started. It is no store of this one's, and goes.
      GiveUp(RewriteReport::Outcome::SpareInUse);
      return;
    }
    m_rewriting = Rewriting::Items;
    m_progressNanoseconds = m_nowNanoseconds;
    static_cast<void>(AddToCopy(Encoding::StoreCommit{.entries = {Encoding::CopyBegunEntry{.generation = m_index.Generation() + 1}}}));
  }
  else if (const auto* durable = std::get_if<Platform::StoreDurable>(&_event))
  {
    copy.isFlushing = false;
    if (m_rewriting == Rewriting::Closing && copy.waiting.empty() && durable->recordCount >= copy.index.ReadCount())
    {
      BecomeTheCopy();
    }
  }
  else if (std::holds_alternative<Platform::StoreWritable>(_event))
  {
    copy.isFull = false;
  }
  else if (const auto* failed = std::get_if<Platform::StoreFailed>(&_event))
  {
    copy.store.reset(); // the port has closed it
    if (m_rewriting == Rewriting::Closing)
    {
      Fail(failed->fault);
    }
    else
    {
      GiveUp(RewriteReport::Outcome::NoRoom);
    }
  }
}

bool ObjectStorage::WriteCopyWaiting() noexcept
{
  Copy& copy = *m_copy;
  while (copy.store && !copy.waiting.empty() && !copy.isFull)
  {
    const auto written = m_port.Append(*copy.store, copy.waiting.front());
    if (written)
    {
      copy.places.push_back(*written);
      copy.bytes += copy.waiting.front().size();
      copy.waitingBytes -= copy.waiting.front().size();
      copy.waiting.pop_front();
      m_progressNanoseconds = m_nowNanoseconds;
    }
    else if (written.error() == Platform::PortFault::Full)
    {
      copy.isFull = true;
    }
    else if (m_rewriting == Rewriting::Closing)
    {
      Fail(written.error());
      return false;
    }
    else
    {
      GiveUp(RewriteReport::Outcome::NoRoom);
      return false;
    }
  }
  return true;
}

bool ObjectStorage::AddToCopy(const Encoding::StoreCommit& _commit) noexcept
{
  auto record = Encoding::WriteStoreRecord(_commit);
  if (!record)
  {
    GiveUp(RewriteReport::Outcome::NotTheSame);
    return false;
  }
  return AddToCopy(std::move(*record));
}

bool ObjectStorage::AddToCopy(std::vector<std::uint8_t> _record) noexcept
{
  Copy& copy = *m_copy;
  if (const auto taken = copy.index.TakeRecord(_record); !taken)
  {
    GiveUp(taken.error() == StoreFault::NoRoom ? RewriteReport::Outcome::NoRoom : RewriteReport::Outcome::NotTheSame);
    return false;
  }
  copy.waitingBytes += _record.size();
  copy.waiting.push_back(std::move(_record));
  return true;
}

bool ObjectStorage::ShouldCopy(Encoding::ItemKind _kind, const HeldItem& _item) const noexcept
{
  // A chunk that no change names is of use to nobody, unless somebody stored it while this process had the store: a
  // program stores its chunks first, and names them in the commit that follows.
  return _kind != Encoding::ItemKind::Chunk || _item.wantedMark != 0 || _item.firstRecord > m_lifeAfter;
}

ObjectStorage::Step ObjectStorage::CopyItems(std::uint64_t& _turnBytes) noexcept
{
  for (;;)
  {
    Copy& copy = *m_copy;
    if (_turnBytes >= m_rule.turnBytesMax)
    {
      return Step::More;
    }
    if (!copy.isPassMade)
    {
      // Everything of use that the copy lacks: what came since the pass before, and chunks that were of no use then.
      copy.isPassMade = true;
      copy.pass.clear();
      copy.passNext = 0;
      for (const auto& [item, held] : m_index.Items())
      {
        if (ShouldCopy(item.first, held) && copy.index.FindItem(item.first, item.second) == nullptr)
        {
          copy.pass.emplace_back(held.firstRecord, item);
        }
      }
      std::ranges::sort(copy.pass);
    }
    if (!copy.item)
    {
      if (copy.passNext >= copy.pass.size())
      {
        copy.isPassMade = false;
        copy.pass.clear();
        return Step::Done;
      }
      copy.reading = {};
      copy.item = copy.pass[copy.passNext++].second;
    }
    const auto [kind, name] = copy.item.value_or(std::pair{Encoding::ItemKind::Chunk, Crypto::Hash256{}});
    const HeldItem* held = m_index.FindItem(kind, name);
    if (held == nullptr || copy.index.FindItem(kind, name) != nullptr)
    {
      // It was dropped while it waited to be read.
      copy.item.reset();
      continue;
    }
    const std::vector<std::uint8_t>* bytes = copy.reading.Find(kind, name, *held);
    if (bytes == nullptr)
    {
      AskFor(copy.reading, true, COPY_ASK_COUNT_MAX);
      bytes = m_failure ? nullptr : copy.reading.Find(kind, name, *held);
      if (bytes == nullptr)
      {
        return Step::Waiting;
      }
    }
    // Nothing goes into the new store that is not what its name says: there it would be taken on trust.
    if (Encoding::NameOfItem(kind, *bytes) != name)
    {
      m_damagedName = m_name;
      Fail(StoreFault::Unreadable);
      return Step::Waiting;
    }
    auto records = Encoding::WriteItem(kind, *bytes);
    if (!records || !copy.index.HasRoomFor(RoomForItem(kind)))
    {
      GiveUp(records ? RewriteReport::Outcome::NoRoom : RewriteReport::Outcome::NotTheSame);
      return Step::Waiting;
    }
    copy.index.TakeCopiedItem(kind, name, *bytes, records->size());
    if (kind == Encoding::ItemKind::Chunk)
    {
      copy.index.MarkWanted(name, held->wantedMark != 0 ? held->wantedMark : WANTED_FOR_LIFE);
    }
    for (std::vector<std::uint8_t>& record : *records)
    {
      _turnBytes += record.size();
      copy.waitingBytes += record.size();
      copy.waiting.push_back(std::move(record));
    }
    ++copy.passCopiedCount;
    copy.item.reset();
    copy.reading = {};
    if (!WriteCopyWaiting() || m_copy->isFull)
    {
      return Step::Waiting;
    }
  }
}

ObjectStorage::Step ObjectStorage::CopyIndex(std::uint64_t& _turnBytes) noexcept
{
  Copy& copy = *m_copy;
  if (!copy.isIndexBegun)
  {
    // What was copied and then dropped. Only a cache device's store drops, and only chunks.
    std::vector<Crypto::Hash256> dropped;
    for (const auto& [item, held] : copy.index.Items())
    {
      if (m_index.FindItem(item.first, item.second) == nullptr)
      {
        if (item.first != Encoding::ItemKind::Chunk || !m_index.IsCacheStore())
        {
          GiveUp(RewriteReport::Outcome::NotTheSame);
          return Step::Waiting;
        }
        dropped.push_back(item.second);
      }
    }
    if (m_index.IsCacheStore() && !AddToCopy(Encoding::StoreCommit{.entries = {Encoding::CacheStoreEntry{}}}))
    {
      return Step::Waiting;
    }
    for (std::size_t from = 0; from < dropped.size(); from += Encoding::DROPPED_CHUNKS_MAX)
    {
      const std::size_t to = std::min(dropped.size(), from + Encoding::DROPPED_CHUNKS_MAX);
      Encoding::DropChunksEntry entry;
      entry.names.assign(dropped.begin() + static_cast<std::ptrdiff_t>(from), dropped.begin() + static_cast<std::ptrdiff_t>(to));
      if (!AddToCopy(Encoding::StoreCommit{.entries = {std::move(entry)}}))
      {
        return Step::Waiting;
      }
    }
    copy.records.emplace(m_index);
    copy.isIndexBegun = true;
  }
  for (;;)
  {
    if (copy.waitingBytes >= m_rule.turnBytesMax)
    {
      if (!WriteCopyWaiting())
      {
        return Step::Waiting;
      }
      if (m_copy->isFull)
      {
        return Step::Waiting; // the port says when it has room
      }
    }
    if (_turnBytes >= m_rule.turnBytesMax)
    {
      return Step::More;
    }
    if (!copy.records)
    {
      GiveUp(RewriteReport::Outcome::NotTheSame);
      return Step::Waiting;
    }
    auto next = copy.records->Next();
    if (!next)
    {
      GiveUp(RewriteReport::Outcome::NotTheSame);
      return Step::Waiting;
    }
    if (!*next)
    {
      break;
    }
    _turnBytes += (*next)->size();
    if (!AddToCopy(std::move(**next)))
    {
      return Step::Waiting;
    }
  }
  // The heads follow from who inherits, which no record says.
  copy.index.StateHeirs(m_index.Heirs());
  // Every chunk of the copy is one of the store's, as was seen above. So the copy has all that are of use if it has as many.
  const auto usefulCount = static_cast<std::size_t>(
    std::ranges::count_if(m_index.Items(), [this](const auto& _item)
                          { return _item.first.first == Encoding::ItemKind::Chunk && ShouldCopy(_item.first.first, _item.second); }));
  const auto copiedCount = static_cast<std::size_t>(
    std::ranges::count_if(copy.index.Items(), [](const auto& _item) { return _item.first.first == Encoding::ItemKind::Chunk; }));
  if (usefulCount != copiedCount || !copy.index.HoldsTheSameBesideChunksAs(m_index))
  {
    GiveUp(RewriteReport::Outcome::NotTheSame);
    return Step::Waiting;
  }
  // The old store has to hold all of it first, and durably: then two whole stores hold the same whenever there are two,
  // and whichever of them is lost, the other lacks nothing. WriteWaiting sees to it, and its event comes back here.
  if (m_durableCount < m_takenCount)
  {
    return Step::Waiting;
  }
  if (!AddToCopy(Encoding::StoreCommit{
        .entries = {Encoding::CopyWholeEntry{.generation = copy.index.Generation(), .recordCount = copy.index.ReadCount()}}}))
  {
    return Step::Waiting;
  }
  return Step::Done;
}

void ObjectStorage::BecomeTheCopy() noexcept
{
  Copy& copy = *m_copy;
  copy.index.StateHeirs(m_index.Heirs());
  copy.index.CarryOver(m_index);
  const std::uint64_t recordCount = copy.index.ReadCount();
  // Everything that was taken is in the new store and durable there, so every receipt given so far is met.
  m_receiptBase += m_takenCount > recordCount ? m_takenCount - recordCount : 0;
  m_index = std::move(copy.index);
  m_places = std::move(copy.places);
  m_storeBytes = copy.bytes;
  const std::optional<Platform::StoreId> old = std::exchange(m_store, copy.store);
  m_takenCount = m_writtenCount = m_durableCount = m_lifeAfter = recordCount;
  m_openedCount = 0;
  m_waiting.clear();
  m_waitingBytes = 0;
  m_isFull = false;
  m_isFlushing = false;
  m_askedRecords.clear();
  m_reading = nullptr;
  std::swap(m_name, m_otherName);
  ++m_rewriteCount;
  m_copy.reset();
  m_rewriting = Rewriting::Removing;

  if (old)
  {
    m_port.CloseStore(*old);
  }
  const auto removal = m_port.RemoveStore(m_otherName);
  if (!removal)
  {
    Fail(removal.error());
    return;
  }
  m_removal = *removal;
}

void ObjectStorage::GiveUp(RewriteReport::Outcome _outcome) noexcept
{
  if (m_copy && m_copy->store)
  {
    m_port.CloseStore(*m_copy->store);
  }
  m_copy.reset();
  m_givenUpFor = _outcome;
  const auto removal = m_port.RemoveStore(m_otherName);
  if (!removal)
  {
    m_isSpareFree = false;
    EndRewrite(RewriteReport::Outcome::SpareInUse);
    return;
  }
  m_removal = *removal;
  m_rewriting = Rewriting::GivingUp;
}

void ObjectStorage::EndRewrite(RewriteReport::Outcome _outcome) noexcept
{
  m_copy.reset();
  m_rewriting = Rewriting::No;
  m_report = RewriteReport{.outcome = _outcome, .bytesBefore = m_bytesBefore, .bytesAfter = m_storeBytes};
  m_rewriteFromBytes = m_storeBytes + (m_storeBytes / 100 * m_rule.growthPercent);
}

} // namespace Neuron::ObjectStoreCore
