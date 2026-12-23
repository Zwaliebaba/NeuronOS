// ObjectStoreCore/ObjectStorage.cpp
#include "pch.h"
#include "ObjectStoreCore/ObjectStorage.h"

#include <iterator>
#include <utility>

namespace Neuron::ObjectStoreCore
{

static_assert(Encoding::STORE_RECORD_SIZE_MAX == Platform::STORE_RECORD_BYTES_MAX);

ObjectStorage::ObjectStorage(Platform::Port& _port, std::uint64_t _heldBytesMax) noexcept
  : m_port(_port),
    m_index(_heldBytesMax)
{
}

void ObjectStorage::Open() noexcept
{
  const auto store = m_port.OpenStore(Encoding::OBJECT_STORE_NAME);
  if (!store)
  {
    Fail(store.error());
    return;
  }
  m_store = *store;
}

void ObjectStorage::Handle(const Platform::Event& _event) noexcept
{
  // The one store this process has open is the only one it hears of.
  if (m_failure)
  {
    return;
  }
  if (const auto* read = std::get_if<Platform::RecordRead>(&_event))
  {
    if (!m_isOpen)
    {
      m_places.push_back(read->place);
      if (const auto taken = m_index.TakeRecord(read->bytes); !taken)
      {
        Fail(taken.error());
      }
    }
    else if (!m_askedRecords.empty())
    {
      const std::uint64_t record = m_askedRecords.front();
      m_askedRecords.pop_front();
      TakeReadRecord(record, read->bytes);
    }
  }
  else if (const auto* refused = std::get_if<Platform::RecordRefused>(&_event))
  {
    // One record harms no other, but a damaged store won't open again (ADR-112), and nobody is told what it lacks.
    Fail(refused->fault);
  }
  else if (const auto* opened = std::get_if<Platform::StoreOpened>(&_event))
  {
    m_isOpen = true;
    m_openedCount = m_takenCount = m_writtenCount = m_durableCount = opened->recordCount;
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

std::expected<Crypto::Hash256, Refusal> ObjectStorage::KeepItem(Encoding::ItemKind _kind, std::vector<std::uint8_t> _item) noexcept
{
  const Crypto::Hash256 name = Encoding::NameOfItem(_kind, _item);
  if (m_index.FindItem(_kind, name) != nullptr)
  {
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
  auto judged = JudgeCommit(m_index, _commit, _origin, manifests, _inheritedHeads);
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
      TakeReadRecord(*record, m_waiting[waiting]);
      continue;
    }
    if (m_askedRecords.size() == Platform::STORE_READ_COUNT_MAX)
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
    m_askedRecords.push_back(*record);
  }
}

void ObjectStorage::StopReading() noexcept
{
  m_reading = nullptr;
}

void ObjectStorage::TakeReadRecord(std::uint64_t _record, std::span<const std::uint8_t> _bytes) noexcept
{
  if (m_reading == nullptr)
  {
    return; // whoever wanted it wants it no longer
  }
  if (const auto taken = m_reading->Take(_record, _bytes); !taken)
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
  return m_takenCount;
}

bool ObjectStorage::IsDurable(std::uint64_t _receipt) const noexcept
{
  return _receipt <= m_durableCount;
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
    ++m_takenCount;
    m_waiting.push_back(std::move(record));
  }
}

} // namespace Neuron::ObjectStoreCore
