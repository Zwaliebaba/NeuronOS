// ObjectStoreCore/ObjectStorage.cpp
#include "pch.h"
#include "ObjectStoreCore/ObjectStorage.h"

#include <iterator>
#include <utility>

namespace Neuron::ObjectStoreCore
{

static_assert(Encoding::STORE_RECORD_SIZE_MAX == Platform::STORE_RECORD_BYTES_MAX);

ObjectStorage::ObjectStorage(Platform::Port& _port) noexcept
  : m_port(_port)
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
    if (const auto taken = m_index.TakeRecord(read->bytes); !taken)
    {
      Fail(taken.error());
    }
  }
  else if (const auto* opened = std::get_if<Platform::StoreOpened>(&_event))
  {
    m_isOpen = true;
    m_takenCount = m_writtenCount = m_durableCount = opened->recordCount;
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
  if (const auto room = CheckRoom(*records, false); !room)
  {
    return std::unexpected(Refusal{.fault = room.error(), .present = {}});
  }
  Queue(std::move(*records));
  m_index.TakeItem(_kind, name, std::move(_item));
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
  std::erase_if(_keyRecords, [this](const KeyRecord& _record)
                { return m_index.FindItem(_record.first, Encoding::NameOfItem(_record.first, _record.second)) != nullptr; });
  for (const auto& [kind, keyRecord] : _keyRecords)
  {
    auto pieces = Encoding::WriteItem(kind, keyRecord);
    if (!pieces)
    {
      return std::unexpected(Refusal{.fault = StoreFault::TooLarge, .present = {}});
    }
    records.insert(records.end(), std::make_move_iterator(pieces->begin()), std::make_move_iterator(pieces->end()));
  }
  for (const auto& [name, manifest] : manifests)
  {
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
  records.push_back(std::move(*record));
  if (const auto room = CheckRoom(records, IsDrop(_commit)); !room)
  {
    return std::unexpected(Refusal{.fault = room.error(), .present = {}});
  }

  Queue(std::move(records));
  for (auto& [kind, keyRecord] : _keyRecords)
  {
    const Crypto::Hash256 name = Encoding::NameOfItem(kind, keyRecord);
    m_index.TakeItem(kind, name, std::move(keyRecord));
  }
  for (auto& [name, manifest] : manifests)
  {
    m_index.TakeItem(Encoding::ItemKind::Manifest, name, std::move(manifest));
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

void ObjectStorage::Fail(const StorageFailure& _failure) noexcept
{
  m_failure = _failure;
}

std::expected<void, StoreFault> ObjectStorage::CheckRoom(const Records& _records, bool _isDrop) const noexcept
{
  std::uint64_t bytes = 0;
  for (const std::vector<std::uint8_t>& record : _records)
  {
    bytes += record.size();
  }
  // The records are larger than what they bring, so whatever is let in here is let in again when it is read.
  if (!_isDrop && !m_index.HasRoomFor(bytes))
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
