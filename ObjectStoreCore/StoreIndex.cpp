// ObjectStoreCore/StoreIndex.cpp
#include "pch.h"
#include "ObjectStoreCore/StoreIndex.h"

#include "ObjectStoreCore/CommitJudge.h"

#include <algorithm>
#include <ranges>

namespace Neuron::ObjectStoreCore
{
namespace
{

template <class Map> [[nodiscard]] auto* Find(Map& _map, const typename std::remove_const_t<Map>::key_type& _key) noexcept
{
  const auto found = _map.find(_key);
  return found == _map.end() ? nullptr : &found->second;
}

} // namespace

Crypto::Hash256 LinkHash(const Encoding::ChainEntry& _entry) noexcept
{
  return _entry.item;
}

std::expected<void, StoreFault> StoreIndex::TakeRecord(std::span<const std::uint8_t> _record) noexcept
{
  const auto record = Encoding::ReadStoreRecord(_record);
  if (!record)
  {
    return std::unexpected(record.error() == Encoding::EncodingFault::UnsupportedVersion ? StoreFault::UnsupportedVersion
                                                                                         : StoreFault::Unreadable);
  }
  if (!HasRoomFor(_record.size()))
  {
    return std::unexpected(StoreFault::NoRoom);
  }
  if (const auto* piece = std::get_if<Encoding::ItemPiece>(&*record))
  {
    return TakePiece(*piece);
  }
  // A crash cut the item off, and what came after the restart follows it.
  m_unfinished.reset();
  if (const auto* commit = std::get_if<Encoding::StoreCommit>(&*record))
  {
    auto judged = JudgeCommit(*this, *commit, CommitOrigin::Settled, {});
    if (!judged)
    {
      return std::unexpected(judged.error().fault);
    }
    TakeCommit(std::move(*judged));
  }
  return {};
}

std::expected<void, StoreFault> StoreIndex::TakePiece(const Encoding::ItemPiece& _piece) noexcept
{
  if (_piece.offsetBytes == 0)
  {
    m_unfinished = UnfinishedItem{.kind = _piece.kind, .itemBytes = _piece.itemBytes, .bytes = {}};
  }
  else if (!m_unfinished || m_unfinished->kind != _piece.kind || m_unfinished->itemBytes != _piece.itemBytes ||
           m_unfinished->bytes.size() != _piece.offsetBytes)
  {
    return std::unexpected(StoreFault::PieceOutOfPlace);
  }
  m_unfinished->bytes.insert(m_unfinished->bytes.end(), _piece.bytes.begin(), _piece.bytes.end());
  if (m_unfinished->bytes.size() == m_unfinished->itemBytes)
  {
    const Crypto::Hash256 name = Encoding::NameOfItem(_piece.kind, m_unfinished->bytes);
    TakeItem(_piece.kind, name, std::move(m_unfinished->bytes));
    m_unfinished.reset();
  }
  return {};
}

void StoreIndex::TakeItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name, std::vector<std::uint8_t> _item) noexcept
{
  const std::uint64_t itemBytes = _item.size();
  if (m_items.try_emplace({_kind, _name}, std::move(_item)).second)
  {
    Hold(itemBytes);
  }
}

void StoreIndex::TakeCommit(JudgedCommit _commit) noexcept
{
  for (CommitPart& part : _commit.parts)
  {
    std::visit([this](auto& _part) { TakePart(_part); }, part);
  }
}

void StoreIndex::TakePart(NewChange& _part) noexcept
{
  const Encoding::Change& change = _part.change;
  HeldChange held{.object = _part.name,
                  .device = change.signer.device,
                  .number = change.place.number,
                  .intent = change.intent,
                  .manifest = {},
                  .bytes = std::move(_part.bytes)};
  if (const auto* write = std::get_if<Encoding::WriteObject>(&change.body))
  {
    held.object = write->object;
    held.manifest = write->manifest;
    HeldObject& object = m_objects[write->object];
    for (const Crypto::Hash256& followed : write->follows)
    {
      object.heads.erase(followed);
    }
    object.heads.insert(_part.name);
    object.writes.push_back(_part.name);
  }
  else if (const auto* creation = std::get_if<Encoding::CreateObject>(&change.body))
  {
    m_objects.try_emplace(_part.name, HeldObject{.creation = *creation, .writes = {}, .heads = {_part.name}});
  }
  Hold(held.bytes.size());
  m_changes.try_emplace(_part.name, std::move(held));
  TakeLink(change.signer.device, {.number = change.place.number, .item = _part.name, .previous = change.place.previous});
}

void StoreIndex::TakePart(NewKeyEvent& _part) noexcept
{
  Hold(_part.event.bytes.size());
  m_names.insert(_part.event.name);
  if (_part.link)
  {
    TakeLink(_part.link->device, _part.link->link);
  }
  m_keyEvents.push_back(std::move(_part.event));
}

void StoreIndex::TakePart(HeldCredential& _part) noexcept
{
  Hold(_part.bytes.size());
  m_names.insert(_part.name);
  m_credentials.push_back(std::move(_part));
}

void StoreIndex::TakePart(NewSignatures& _part) noexcept
{
  if (const auto* place = Find(m_places, _part.subject))
  {
    HeldChain& chain = m_chains[place->first];
    for (const Crypto::Hash256& group : _part.keyGroups)
    {
      auto& latest = chain.latestSigned[group];
      if (latest.first < place->second)
      {
        latest = {place->second, _part.subject};
      }
    }
  }
  std::vector<std::uint8_t>& held = m_signatures[_part.subject];
  LetGo(held.size());
  Hold(_part.bytes.size());
  held = std::move(_part.bytes);
}

void StoreIndex::TakePart(Encoding::ChainLinkEntry& _part) noexcept
{
  TakeLink(_part.device, _part.link);
}

void StoreIndex::TakePart(Encoding::ServedIntent& _part) noexcept
{
  Encoding::ServedIntent& held = m_intents[_part.intent];
  LetGo(held.reply.size());
  Hold(_part.reply.size());
  held = std::move(_part);
}

void StoreIndex::TakePart(Encoding::KeptValueEntry& _part) noexcept
{
  auto& values = _part.service == Encoding::KeepingService::Broker ? m_brokerValues : m_runtimeValues;
  if (const auto* held = Find(values, _part.name))
  {
    LetGo(held->size());
  }
  if (_part.value)
  {
    Hold(_part.value->size());
    values.insert_or_assign(_part.name, std::move(*_part.value));
  }
  else
  {
    values.erase(_part.name);
  }
}

void StoreIndex::TakeLink(const Crypto::Hash256& _device, const Encoding::ChainEntry& _entry) noexcept
{
  HeldChain& chain = m_chains[_device];
  std::vector<Encoding::ChainEntry>& sameNumber = chain.entries[_entry.number];
  if (std::ranges::contains(sameNumber, _entry))
  {
    return;
  }
  sameNumber.push_back(_entry);
  m_places.try_emplace(_entry.item, _device, _entry.number);

  for (;;)
  {
    const std::uint64_t number = chain.end ? chain.end->number + 1 : 1;
    const Crypto::Hash256 previous = chain.end ? LinkHash(*chain.end) : Crypto::Hash256{};
    const auto* next = Find(chain.entries, number);
    if (next == nullptr)
    {
      return;
    }
    const auto follower = std::ranges::find(*next, previous, &Encoding::ChainEntry::previous);
    if (follower == next->end())
    {
      return;
    }
    chain.end = *follower;
  }
}

void StoreIndex::ForgetIntentsEndedBefore(std::uint64_t _nanoseconds) noexcept
{
  std::erase_if(m_intents,
                [this, _nanoseconds](const auto& _held)
                {
                  const bool isOver = _held.second.endsAtNanoseconds < _nanoseconds;
                  if (isOver)
                  {
                    LetGo(_held.second.reply.size());
                  }
                  return isOver;
                });
}

const std::vector<std::uint8_t>* StoreIndex::FindItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name) const noexcept
{
  return Find(m_items, {_kind, _name});
}

const HeldObject* StoreIndex::FindObject(const Crypto::Hash256& _object) const noexcept
{
  return Find(m_objects, _object);
}

const HeldChange* StoreIndex::FindChange(const Crypto::Hash256& _change) const noexcept
{
  return Find(m_changes, _change);
}

const HeldChain* StoreIndex::FindChain(const Crypto::Hash256& _device) const noexcept
{
  return Find(m_chains, _device);
}

const std::vector<std::uint8_t>* StoreIndex::FindSignatures(const Crypto::Hash256& _subject) const noexcept
{
  return Find(m_signatures, _subject);
}

const Encoding::ServedIntent* StoreIndex::FindIntent(const Crypto::Hash256& _intent) const noexcept
{
  return Find(m_intents, _intent);
}

const std::vector<std::uint8_t>* StoreIndex::FindKeptValue(Encoding::KeepingService _service, const Crypto::Hash256& _name) const noexcept
{
  return Find(KeptValues(_service), _name);
}

const std::vector<HeldKeyEvent>& StoreIndex::KeyEvents() const noexcept
{
  return m_keyEvents;
}

const std::vector<HeldCredential>& StoreIndex::CredentialsHeld() const noexcept
{
  return m_credentials;
}

const std::map<Crypto::Hash256, std::vector<std::uint8_t>>& StoreIndex::KeptValues(Encoding::KeepingService _service) const noexcept
{
  return _service == Encoding::KeepingService::Broker ? m_brokerValues : m_runtimeValues;
}

bool StoreIndex::HoldsRecord(const Crypto::Hash256& _name) const noexcept
{
  return m_names.contains(_name);
}

bool StoreIndex::HoldsPlaceOf(const Crypto::Hash256& _item) const noexcept
{
  return m_places.contains(_item);
}

const std::map<Crypto::Hash256, HeldObject>& StoreIndex::Objects() const noexcept
{
  return m_objects;
}

bool StoreIndex::HasRoomFor(std::uint64_t _bytes) const noexcept
{
  return _bytes <= HELD_BYTES_MAX && m_heldBytes <= HELD_BYTES_MAX - _bytes;
}

// What is counted is the bytes a record brought. What the maps need beside them is not, and is in proportion to it,
// since each part of a commit has bytes of its own.
void StoreIndex::Hold(std::uint64_t _bytes) noexcept
{
  m_heldBytes += _bytes;
}

void StoreIndex::LetGo(std::uint64_t _bytes) noexcept
{
  m_heldBytes -= std::min(m_heldBytes, _bytes);
}

} // namespace Neuron::ObjectStoreCore
