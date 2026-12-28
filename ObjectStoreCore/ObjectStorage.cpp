// ObjectStoreCore/ObjectStorage.cpp
#include "pch.h"
#include "ObjectStoreCore/ObjectStorage.h"

#include "ObjectStoreCore/Choice.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <utility>

namespace Neuron::ObjectStoreCore
{

static_assert(Encoding::STORE_RECORD_SIZE_MAX == Platform::STORE_RECORD_BYTES_MAX);

ObjectStorage::ObjectStorage(Platform::Port& _port, std::uint64_t _heldBytesMax, const RewriteRule& _rule, const DayCountRule& _days,
                             const HistoryRule& _history) noexcept
  : m_port(_port),
    m_heldBytesMax(_heldBytesMax),
    m_rule(_rule),
    m_index(_heldBytesMax),
    m_daysRule(_days),
    m_periodDays(_history.periodDays)
{
}

void ObjectStorage::NoteSelf(const std::optional<Crypto::Hash256>& _self) noexcept
{
  m_self = _self;
}

const std::optional<Crypto::Hash256>& ObjectStorage::Self() const noexcept
{
  return m_self;
}

void ObjectStorage::CountDays(std::uint64_t _steadyNanoseconds, std::int64_t _wallNanoseconds) noexcept
{
  if (m_failure || !m_isOpen)
  {
    return;
  }
  if (!m_days)
  {
    std::optional<DayCountState> kept;
    if (const auto& entry = m_index.DayCountKept())
    {
      kept = DayCountState{.dayCount = entry->dayCount,
                           .partNanoseconds = entry->partNanoseconds,
                           .wallAtDayNanoseconds = entry->wallAtDayNanoseconds,
                           .wallHighestNanoseconds = entry->wallHighestNanoseconds};
    }
    m_days.emplace(m_daysRule, kept, _steadyNanoseconds, _wallNanoseconds);
  }
  DayCount& days = *m_days;
  days.Advance(_steadyNanoseconds, _wallNanoseconds);
  const auto state = days.StateToKeep();
  if (!state || IsQuiet())
  {
    return;
  }
  const Encoding::StoreCommit commit{.entries = {Encoding::DayCountEntry{.dayCount = state->dayCount,
                                                                         .partNanoseconds = state->partNanoseconds,
                                                                         .wallAtDayNanoseconds = state->wallAtDayNanoseconds,
                                                                         .wallHighestNanoseconds = state->wallHighestNanoseconds}}};
  if (Commit(commit, {}, CommitOrigin::Own))
  {
    days.OnKept(*state);
  }
}

std::uint64_t ObjectStorage::Days() const noexcept
{
  return m_days ? m_days->Days() : 0;
}

std::uint64_t ObjectStorage::DaysWakeNanoseconds() const noexcept
{
  // While nothing is taken, what ends that wakes the store.
  return m_days && !IsQuiet() && !m_failure ? m_days->NextDueNanoseconds() : std::numeric_limits<std::uint64_t>::max();
}

ObjectStorage::~ObjectStorage() = default;

void ObjectStorage::Open() noexcept
{
  m_opening = std::make_unique<std::array<OpeningSide, 2>>(std::array<OpeningSide, 2>{
    OpeningSide{.name = Encoding::OBJECT_STORE_NAME, .store = {}, .index = StoreIndex(m_heldBytesMax), .places = {}, .recordCount = {}},
    OpeningSide{
      .name = Encoding::OBJECT_STORE_OTHER_NAME, .store = {}, .index = StoreIndex(m_heldBytesMax), .places = {}, .recordCount = {}}});
  for (OpeningSide& side : *m_opening)
  {
    const auto store = m_port.OpenStore(side.name);
    if (!store)
    {
      Fail(store.error());
      return;
    }
    side.store = *store;
  }
}

void ObjectStorage::HandleOpening(const Platform::Event& _event) noexcept
{
  const auto sideOf = [this](Platform::StoreId _store) -> OpeningSide*
  {
    for (OpeningSide& side : *m_opening)
    {
      if (side.store == _store)
      {
        return &side;
      }
    }
    return nullptr;
  };
  if (const auto* read = std::get_if<Platform::RecordRead>(&_event))
  {
    if (OpeningSide* side = sideOf(read->store))
    {
      side->places.push_back(read->place);
      side->bytes += read->bytes.size();
      // Whichever of the two it is: what this build can't take is in no store that it goes on with.
      if (const auto taken = side->index.TakeRecord(read->bytes); !taken)
      {
        Fail(taken.error());
      }
    }
  }
  else if (const auto* opened = std::get_if<Platform::StoreOpened>(&_event))
  {
    if (OpeningSide* side = sideOf(opened->store))
    {
      side->recordCount = opened->recordCount;
    }
  }
  else if (const auto* failed = std::get_if<Platform::StoreFailed>(&_event))
  {
    OpeningSide* side = sideOf(failed->store);
    if (side != nullptr && failed->fault == Platform::PortFault::Damaged)
    {
      side->isDamaged = true;
    }
    else if (side != nullptr)
    {
      Fail(failed->fault);
    }
  }
  if (!m_failure && std::ranges::all_of(*m_opening, [](const OpeningSide& _side) { return _side.isDamaged || _side.recordCount; }))
  {
    Choose();
  }
}

void ObjectStorage::Choose() noexcept
{
  std::array<OpeningSide, 2>& sides = *m_opening;
  const auto isWhole = [](const OpeningSide& _side) { return !_side.isDamaged && _side.recordCount != 0 && !_side.index.IsHalfCopied(); };
  for (std::size_t one = 0; one != sides.size(); ++one)
  {
    if (sides[one].isDamaged)
    {
      // Whatever the other holds (ADR-112). A person is told which of the two it is, and what the other is.
      m_damagedName = sides[one].name;
      m_isOtherWhole = isWhole(sides[1 - one]);
      Fail(Platform::PortFault::Damaged);
      return;
    }
  }
  std::optional<std::size_t> chosen;
  if (sides[0].recordCount == 0 && sides[1].recordCount == 0)
  {
    chosen = 0;
  }
  else if (isWhole(sides[0]) && isWhole(sides[1]))
  {
    // One was written from the other, and the other was not removed yet. They hold the same.
    const std::uint64_t first = sides[0].index.Generation();
    const std::uint64_t second = sides[1].index.Generation();
    if (first == second + 1 || second == first + 1)
    {
      chosen = first > second ? 0 : 1;
    }
  }
  else if (isWhole(sides[0]) || isWhole(sides[1]))
  {
    // Beside the store there is nothing, or a copy of it that was begun and not ended.
    const std::size_t whole = isWhole(sides[0]) ? 0 : 1;
    const OpeningSide& other = sides[1 - whole];
    if (other.recordCount == 0 || other.index.Generation() == sides[whole].index.Generation() + 1)
    {
      chosen = whole;
    }
  }
  if (!chosen)
  {
    // Half a copy with nothing whole beside it, or two that were never made from each other: something outside this
    // program took a store away or put one there. Nothing is guessed.
    Fail(StoreFault::CopyOutOfPlace);
    return;
  }
  OpeningSide& store = sides[*chosen];
  const OpeningSide& other = sides[1 - *chosen];
  m_store = store.store;
  m_name = store.name;
  m_otherName = other.name;
  m_index = std::move(store.index);
  m_places = std::move(store.places);
  m_storeBytes = store.bytes;
  m_openedCount = m_takenCount = m_writtenCount = m_durableCount = m_lifeAfter = store.recordCount.value_or(0);
  m_rewriteFromBytes = 0;
  if (other.store)
  {
    m_port.CloseStore(*other.store);
  }
  const bool isOtherEmpty = other.recordCount == 0;
  m_opening.reset();
  if (isOtherEmpty)
  {
    m_isOpen = true;
    return;
  }
  // It goes before the store takes a record: so two whole stores never differ.
  const auto removal = m_port.RemoveStore(m_otherName);
  if (!removal)
  {
    Fail(removal.error());
    return;
  }
  m_removal = *removal;
}

void ObjectStorage::Handle(const Platform::Event& _event) noexcept
{
  if (m_failure)
  {
    return;
  }
  if (m_opening)
  {
    HandleOpening(_event);
    return;
  }
  const auto isOf = [&_event](const std::optional<Platform::StoreId>& _store)
  {
    return _store && WithChoice(_event,
                                [&_store](const auto& _about)
                                {
                                  if constexpr (requires { _about.store; })
                                  {
                                    return _about.store == *_store;
                                  }
                                  else
                                  {
                                    return false;
                                  }
                                });
  };
  if (isOf(m_removal))
  {
    if (std::holds_alternative<Platform::StoreRemoved>(_event))
    {
      m_removal.reset();
      if (m_rewriting == Rewriting::No)
      {
        m_isOpen = true; // what lost at opening is gone
      }
      else
      {
        EndRewrite(m_rewriting == Rewriting::Removing ? RewriteReport::Outcome::Done : m_givenUpFor);
      }
    }
    else if (const auto* failed = std::get_if<Platform::StoreFailed>(&_event))
    {
      m_removal.reset();
      if (m_rewriting == Rewriting::GivingUp)
      {
        // Half a copy stays there. It is no store, and the next start removes it; until then the name is not free.
        m_isSpareFree = false;
        EndRewrite(RewriteReport::Outcome::SpareInUse);
      }
      else
      {
        Fail(failed->fault);
      }
    }
    return;
  }
  if (m_copy && isOf(m_copy->store))
  {
    HandleCopy(_event);
    return;
  }
  if (!isOf(m_store))
  {
    return; // of a store that was closed, or of nothing here
  }
  if (const auto* read = std::get_if<Platform::RecordRead>(&_event))
  {
    if (!m_askedRecords.empty())
    {
      const auto [record, isForCopy] = m_askedRecords.front();
      m_askedRecords.pop_front();
      TakeReadRecord(record, isForCopy, read->bytes);
    }
  }
  else if (const auto* refused = std::get_if<Platform::RecordRefused>(&_event))
  {
    // One record harms no other, but a damaged store won't open again (ADR-112), and nobody is told what it lacks.
    m_damagedName = m_name;
    Fail(refused->fault);
  }
  else if (const auto* durable = std::get_if<Platform::StoreDurable>(&_event))
  {
    m_durableCount = durable->recordCount;
    m_isFlushing = false;
  }
  else if (std::holds_alternative<Platform::StoreWritable>(_event))
  {
    m_isFull = false;
  }
  else if (const auto* failed = std::get_if<Platform::StoreFailed>(&_event))
  {
    m_damagedName = m_name;
    Fail(failed->fault);
  }
}

void ObjectStorage::WriteWaiting() noexcept
{
  if (m_failure || !m_isOpen || !m_store)
  {
    return;
  }
  while (!m_waiting.empty() && !m_isFull)
  {
    const auto written = m_port.Append(*m_store, m_waiting.front());
    if (written)
    {
      ++m_writtenCount;
      m_places.push_back(*written);
      m_waitingBytes -= m_waiting.front().size();
      m_waiting.pop_front();
    }
    else if (written.error() == Platform::PortFault::Full)
    {
      m_isFull = true;
    }
    else
    {
      Fail(written.error());
      return;
    }
  }
  if (!m_isFlushing && m_durableCount < m_writtenCount)
  {
    if (const auto asked = m_port.Flush(*m_store); !asked)
    {
      Fail(asked.error());
      return;
    }
    m_isFlushing = true;
  }
}

bool ObjectStorage::IsOpen() const noexcept
{
  return m_isOpen;
}

const std::optional<StorageFailure>& ObjectStorage::Failure() const noexcept
{
  return m_failure;
}

std::string_view ObjectStorage::DamagedName() const noexcept
{
  return m_damagedName;
}

bool ObjectStorage::IsOtherWhole() const noexcept
{
  return m_isOtherWhole;
}

std::expected<Crypto::Hash256, Refusal> ObjectStorage::KeepItem(Encoding::ItemKind _kind, std::vector<std::uint8_t> _item) noexcept
{
  const Crypto::Hash256 name = Encoding::NameOfItem(_kind, _item);
  if (m_index.FindItem(_kind, name) != nullptr)
  {
    // Whoever stores a chunk again may be about to name it. So it stays, though no change names it yet (ADR-114).
    if (_kind == Encoding::ItemKind::Chunk)
    {
      m_index.MarkWanted(name, WANTED_FOR_LIFE);
    }
    return name;
  }
  // The store can't tell ciphertext from anything else, but it keeps nothing that does not have the form of what it is
  // said to be: so no chunk of the first stage's null scheme, which a reader of chunks refuses (ADR-073).
  if (!Encoding::IsItemWellFormed(_kind, _item))
  {
    return std::unexpected(Refusal{.fault = StoreFault::Unreadable, .present = {}});
  }
  auto records = Encoding::WriteItem(_kind, _item);
  if (!records)
  {
    return std::unexpected(Refusal{.fault = StoreFault::TooLarge, .present = {}});
  }
  if (const auto room = CheckRoom(*records, RoomForItem(_kind)); !room)
  {
    return std::unexpected(Refusal{.fault = room.error(), .present = {}});
  }
  m_index.TakeItem(_kind, name, _item, m_takenCount + 1);
  Queue(std::move(*records));
  return name;
}

std::expected<void, Refusal> ObjectStorage::Commit(const Encoding::StoreCommit& _commit, std::vector<std::vector<std::uint8_t>> _manifests,
                                                   CommitOrigin _origin, std::vector<KeyRecord> _keyRecords,
                                                   const InheritedHeads& _inheritedHeads) noexcept
{
  ManifestsByName manifests;
  for (std::vector<std::uint8_t>& manifest : _manifests)
  {
    const Crypto::Hash256 name = Encoding::NameOfItem(Encoding::ItemKind::Manifest, manifest);
    if (m_index.FindItem(Encoding::ItemKind::Manifest, name) == nullptr)
    {
      manifests.try_emplace(name, std::move(manifest));
    }
  }
  auto judged = JudgeCommit(m_index, _commit, _origin, manifests, _inheritedHeads, m_periodDays, m_self);
  if (!judged)
  {
    return std::unexpected(std::move(judged.error()));
  }
  if (judged->parts.empty())
  {
    return {};
  }

  Records records;
  std::uint64_t heldBytes = 0;
  std::vector<std::uint64_t> firstRecords; // of the key records and then of the manifests
  std::erase_if(_keyRecords, [this](const KeyRecord& _record)
                { return m_index.FindItem(_record.first, Encoding::NameOfItem(_record.first, _record.second)) != nullptr; });
  for (const auto& [kind, keyRecord] : _keyRecords)
  {
    firstRecords.push_back(m_takenCount + records.size() + 1);
    heldBytes += RoomForItem(kind);
    auto pieces = Encoding::WriteItem(kind, keyRecord);
    if (!pieces)
    {
      return std::unexpected(Refusal{.fault = StoreFault::TooLarge, .present = {}});
    }
    records.insert(records.end(), std::make_move_iterator(pieces->begin()), std::make_move_iterator(pieces->end()));
  }
  for (const auto& [name, manifest] : manifests)
  {
    firstRecords.push_back(m_takenCount + records.size() + 1);
    heldBytes += RoomForItem(Encoding::ItemKind::Manifest) + manifest.size(); // more than the hashes it is held with
    auto pieces = Encoding::WriteItem(Encoding::ItemKind::Manifest, manifest);
    if (!pieces)
    {
      return std::unexpected(Refusal{.fault = StoreFault::TooLarge, .present = {}});
    }
    records.insert(records.end(), std::make_move_iterator(pieces->begin()), std::make_move_iterator(pieces->end()));
  }
  // Every entry was read just now, so a record is only refused for its size.
  auto record = Encoding::WriteStoreRecord(_commit);
  if (!record)
  {
    return std::unexpected(Refusal{.fault = StoreFault::TooLarge, .present = {}});
  }
  // A record is larger than what it brings, but for links, which count for more (HasRoomToReadAgain). What only takes away
  // needs no room.
  heldBytes = IsDrop(_commit) ? 0 : heldBytes + record->size();
  records.push_back(std::move(*record));
  if (const auto room = CheckRoom(records, heldBytes); !room)
  {
    return std::unexpected(Refusal{.fault = room.error(), .present = {}});
  }

  Queue(std::move(records));
  auto firstRecord = firstRecords.begin();
  for (const auto& [kind, keyRecord] : _keyRecords)
  {
    m_index.TakeItem(kind, Encoding::NameOfItem(kind, keyRecord), keyRecord, *firstRecord++);
  }
  for (const auto& [name, manifest] : manifests)
  {
    m_index.TakeItem(Encoding::ItemKind::Manifest, name, manifest, *firstRecord++);
  }
  m_index.TakeCommit(std::move(*judged));
  for (const auto& [name, head] : _inheritedHeads)
  {
    // The heir's write is where its order ends now, whatever else is held of the object or comes later.
    if (const HeldChange* change = m_index.FindChange(name))
    {
      StateOrderHead(change->object, name);
    }
  }
  return {};
}

void ObjectStorage::StateOrderHead(const Crypto::Hash256& _object, const Crypto::Hash256& _head) noexcept
{
  if (m_statedHeads.size() >= STATED_HEADS_MAX && !m_statedHeads.contains(_object))
  {
    m_statedHeads.clear(); // each is stated again when it is needed
  }
  m_statedHeads[_object] = _head;
}

void ObjectStorage::StateHeirs(const std::vector<Encoding::DeviceHeir>& _heirs) noexcept
{
  m_index.StateHeirs(_heirs);
}

std::vector<Crypto::Hash256> ObjectStorage::HeadsFor(const Crypto::Hash256& _object) const noexcept
{
  const HeldObject* object = m_index.FindObject(_object);
  if (object == nullptr)
  {
    return {};
  }
  if (const auto stated = m_statedHeads.find(_object); stated != m_statedHeads.end())
  {
    const HeldChange* change = m_index.FindChange(stated->second);
    if (change != nullptr && change->object == _object)
    {
      return {stated->second};
    }
  }
  return {object->heads.begin(), object->heads.end()};
}

void ObjectStorage::ReadFor(ItemReading& _reading) noexcept
{
  m_reading = &_reading;
  AskFor(_reading, false, Platform::STORE_READ_COUNT_MAX);
}

void ObjectStorage::AskFor(ItemReading& _reading, bool _isForCopy, std::size_t _askCountMax) noexcept
{
  while (!m_failure && m_isOpen && m_store)
  {
    const auto record = _reading.NextRecord();
    if (!record)
    {
      return;
    }
    if (*record > m_writtenCount)
    {
      // The port has not been handed it, so it is still here.
      const auto waiting = static_cast<std::size_t>(*record - m_writtenCount - 1);
      if (waiting >= m_waiting.size())
      {
        Fail(StoreFault::Unreadable); // the index names no record that was not taken
        return;
      }
      _reading.NoteAsked();
      if (const auto taken = _reading.Take(*record, m_waiting[waiting]); !taken)
      {
        Fail(taken.error());
      }
      continue;
    }
    if (m_askedRecords.size() >= _askCountMax)
    {
      return; // the next that arrives makes room
    }
    if (const auto asked = m_port.ReadRecord(*m_store, m_places[static_cast<std::size_t>(*record - 1)]); !asked)
    {
      if (asked.error() != Platform::PortFault::Full)
      {
        Fail(asked.error());
      }
      return;
    }
    _reading.NoteAsked();
    m_askedRecords.emplace_back(*record, _isForCopy);
  }
}

void ObjectStorage::StopReading() noexcept
{
  m_reading = nullptr;
}

void ObjectStorage::TakeReadRecord(std::uint64_t _record, bool _isForCopy, std::span<const std::uint8_t> _bytes) noexcept
{
  ItemReading* reading = _isForCopy ? (m_copy ? &m_copy->reading : nullptr) : m_reading;
  if (reading == nullptr)
  {
    return; // whoever wanted it wants it no longer
  }
  if (const auto taken = reading->Take(_record, _bytes); !taken)
  {
    Fail(taken.error());
  }
}

const StoreIndex& ObjectStorage::Index() const noexcept
{
  return m_index;
}

std::uint64_t ObjectStorage::Receipt() const noexcept
{
  return m_receiptBase + m_takenCount;
}

bool ObjectStorage::IsDurable(std::uint64_t _receipt) const noexcept
{
  return _receipt <= m_receiptBase + m_durableCount;
}

bool ObjectStorage::IsRecordDurable(std::uint64_t _record) const noexcept
{
  return _record <= m_durableCount;
}

void ObjectStorage::NoteOpenedGrant(const Crypto::Hash256& _grant, const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup) noexcept
{
  m_openedGrants.insert_or_assign(std::pair(_epoch, _keyGroup), _grant);
}

std::size_t ObjectStorage::OpenedGrantCount() const noexcept
{
  return m_openedGrants.size();
}

const Crypto::Hash256* ObjectStorage::FindGrantThatOpens(const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup,
                                                         const Crypto::Hash256& _self) const noexcept
{
  if (const Crypto::Hash256* own = m_index.FindGrantBy(_epoch, _keyGroup, _self))
  {
    return own;
  }
  const auto opened = m_openedGrants.find(std::pair(_epoch, _keyGroup));
  return opened == m_openedGrants.end() ? nullptr : &opened->second;
}

std::uint64_t ObjectStorage::StoreBytes() const noexcept
{
  return m_storeBytes;
}

std::uint64_t ObjectStorage::OpenedCount() const noexcept
{
  return m_openedCount;
}

void ObjectStorage::FailForItem() noexcept
{
  Fail(StoreFault::Unreadable);
}

void ObjectStorage::Fail(const StorageFailure& _failure) noexcept
{
  m_failure = _failure;
}

std::expected<void, StoreFault> ObjectStorage::CheckRoom(const Records& _records, std::uint64_t _heldBytes) const noexcept
{
  std::uint64_t bytes = 0;
  for (const std::vector<std::uint8_t>& record : _records)
  {
    bytes += record.size();
  }
  // While the last of a new store is written nothing is taken, not even what only takes away: it is tried again.
  if (IsQuiet())
  {
    return std::unexpected(StoreFault::TooMuchWaiting);
  }
  if (_heldBytes != 0 && !m_index.HasRoomFor(_heldBytes))
  {
    return std::unexpected(StoreFault::NoRoom);
  }
  if (bytes > WAITING_BYTES_MAX - m_waitingBytes)
  {
    return std::unexpected(StoreFault::TooMuchWaiting);
  }
  return {};
}

void ObjectStorage::Queue(Records _records) noexcept
{
  for (std::vector<std::uint8_t>& record : _records)
  {
    m_waitingBytes += record.size();
    m_storeBytes += record.size();
    ++m_takenCount;
    m_waiting.push_back(std::move(record));
  }
}

} // namespace Neuron::ObjectStoreCore
