// ObjectStoreCore/ItemFetching.cpp
#include "pch.h"
#include "ObjectStoreCore/ItemFetching.h"

#include "Encoding/Chunk.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/Manifest.h"
#include "ObjectStoreCore/SyncAnswers.h"

#include <algorithm>

namespace Neuron::ObjectStoreCore
{

std::size_t CeilingOf(Sync::NeededKind _kind) noexcept
{
  switch (_kind)
  {
  case Sync::NeededKind::Manifest:
    return Encoding::MANIFEST_BYTES_MAX;
  case Sync::NeededKind::Epoch:
    return Encoding::EPOCH_RECORD_BYTES_MAX;
  case Sync::NeededKind::Chunk:
    return Encoding::CHUNK_BYTES_MAX;
  case Sync::NeededKind::Component:
    break;
  }
  return Encoding::ITEM_BYTES_MAX;
}

ItemFetching::ItemFetching(ObjectStorage& _storage) noexcept
  : m_storage(_storage)
{
}

bool ItemFetching::Want(const NeededItem& _item, FetchUrgency _urgency) noexcept
{
  const ItemKey key{_item.kind, _item.name};
  auto found = m_wanted.find(key);
  if (found == m_wanted.end())
  {
    if (m_wanted.size() >= FETCH_ITEMS_MAX)
    {
      // One that some device could not give makes way for one that somebody waits for now. Otherwise items that are lost
      // everywhere would in the end leave no room for any other.
      const auto idle = _urgency == FetchUrgency::Waited
                          ? std::ranges::find_if(m_wanted, [](const auto& _entry) { return IsIdle(_entry.second); })
                          : m_wanted.end();
      if (idle == m_wanted.end())
      {
        return false;
      }
      m_wanted.erase(idle);
    }
    found = m_wanted.try_emplace(key).first;
    found->second.item = _item;
    found->second.urgency = _urgency;
  }
  else if (_urgency == FetchUrgency::Waited)
  {
    found->second.urgency = _urgency;
    found->second.triedFor.clear();
  }
  return true;
}

bool ItemFetching::MayStillCome(const ItemKey& _key, std::span<const Crypto::Hash256> _devices) const noexcept
{
  const auto found = m_wanted.find(_key);
  if (found == m_wanted.end())
  {
    return false;
  }
  const Wanted& wanted = found->second;
  return wanted.isWhole || wanted.isAsked ||
         std::ranges::any_of(_devices, [&wanted](const Crypto::Hash256& _device)
                             { return !wanted.triedFor.contains(_device) && !wanted.brokenWith.contains(_device); });
}

bool ItemFetching::HasComeToNothing(const ItemKey& _key) const noexcept
{
  const auto found = m_wanted.find(_key);
  return found != m_wanted.end() && IsIdle(found->second) && found->second.bytes.empty();
}

void ItemFetching::KeepOnly(const std::set<ItemKey>& _behind) noexcept
{
  std::erase_if(m_wanted, [&_behind](const auto& _entry)
                { return _entry.second.urgency == FetchUrgency::Behind && !_entry.second.isAsked && !_behind.contains(_entry.first); });
}

std::optional<std::uint32_t> ItemFetching::SizeOf(const ItemKey& _key) const noexcept
{
  const auto found = m_wanted.find(_key);
  return found == m_wanted.end() || found->second.itemBytes == 0 ? std::nullopt : std::optional(found->second.itemBytes);
}

std::uint64_t ItemFetching::BegunBytes() const noexcept
{
  std::uint64_t bytes = 0;
  for (const auto& [key, wanted] : m_wanted)
  {
    bytes += wanted.bytes.empty() ? 0 : wanted.itemBytes;
  }
  return bytes;
}

std::optional<AskPeer> ItemFetching::AskOf(const Crypto::Hash256& _device, bool _isOneObject) noexcept
{
  if (m_questions.contains(_device))
  {
    return std::nullopt;
  }
  if (BegunBytes() >= FETCH_BEGUN_BYTES_MAX)
  {
    // The rest of these is with a device that is away. They would keep every other item from being begun.
    for (auto& [key, wanted] : m_wanted)
    {
      if (IsIdle(wanted))
      {
        StartOver(wanted);
      }
    }
  }
  std::vector<Wanted*> askable;
  const bool mayBegin = BegunBytes() < FETCH_BEGUN_BYTES_MAX;
  for (auto& [key, wanted] : m_wanted)
  {
    const bool isElsewhere = wanted.isFromOne && !wanted.bytes.empty() && !wanted.givers.contains(_device);
    if (!wanted.isWhole && !wanted.isAsked && (mayBegin || !wanted.bytes.empty()) && !wanted.triedFor.contains(_device) &&
        !wanted.brokenWith.contains(_device) && !isElsewhere)
    {
      askable.push_back(&wanted);
    }
  }
  if (askable.empty())
  {
    return std::nullopt;
  }
  // What somebody waits for goes first, and of the rest what is begun.
  std::ranges::stable_sort(askable, {}, [](const Wanted* _one) { return std::pair(_one->urgency, _one->bytes.empty()); });
  std::set<Crypto::Hash256> objects;
  Sync::FetchItems fetch;
  for (Wanted* wanted : askable)
  {
    if (fetch.wanted.size() == Sync::WANTED_PIECES_MAX)
    {
      break;
    }
    if (_isOneObject && !objects.empty() && !objects.contains(wanted->item.object))
    {
      continue;
    }
    wanted->isAsked = true;
    m_questions[_device].emplace(wanted->item.kind, wanted->item.name);
    objects.insert(wanted->item.object);
    fetch.wanted.push_back({.change = wanted->item.change,
                            .kind = wanted->item.kind,
                            .name = wanted->item.name,
                            .offsetBytes = static_cast<std::uint32_t>(wanted->bytes.size())});
  }
  return AskPeer{.objects = {objects.begin(), objects.end()}, .request = std::move(fetch)};
}

std::set<ItemFetching::ItemKey> ItemFetching::EndQuestion(const Crypto::Hash256& _device) noexcept
{
  const auto question = m_questions.extract(_device);
  if (question.empty())
  {
    return {};
  }
  for (const ItemKey& key : question.mapped())
  {
    if (const auto found = m_wanted.find(key); found != m_wanted.end())
    {
      found->second.isAsked = false;
    }
  }
  return question.mapped();
}

void ItemFetching::NoteNotAsked(const Crypto::Hash256& _device) noexcept
{
  static_cast<void>(EndQuestion(_device));
}

void ItemFetching::NoteNotReached(const Crypto::Hash256& _device) noexcept
{
  // A question about one item says it of all: the others need not each find out.
  static_cast<void>(EndQuestion(_device));
  for (auto& [key, wanted] : m_wanted)
  {
    NoteHasNothing(_device, wanted);
  }
}

bool ItemFetching::IsIdle(const Wanted& _wanted) noexcept
{
  return !_wanted.isAsked && !_wanted.isWhole && !_wanted.triedFor.empty();
}

void ItemFetching::NoteHasNothing(const Crypto::Hash256& _device, Wanted& _wanted) noexcept
{
  _wanted.triedFor.insert(_device);
  if (_wanted.isFromOne && _wanted.givers.contains(_device) && !_wanted.isWhole)
  {
    StartOver(_wanted); // no other device may go on with it
  }
}

void ItemFetching::NoteHeard(const Crypto::Hash256& _device) noexcept
{
  for (auto& [key, wanted] : m_wanted)
  {
    wanted.triedFor.erase(_device);
  }
}

std::vector<Crypto::Hash256> ItemFetching::TakeHeardStoodLong() noexcept
{
  return std::exchange(m_heardStoodLong, {});
}

void ItemFetching::TakeAnswer(const Crypto::Hash256& _device, const Sync::ItemsFetched& _fetched) noexcept
{
  std::set<ItemKey> asked = EndQuestion(_device);
  // What it says stood long is among the changes it was asked about (ADR-130).
  m_heardStoodLong.clear();
  const bool isOfAsked =
    std::ranges::all_of(_fetched.stoodLong,
                        [&](const Crypto::Hash256& _version)
                        {
                          return std::ranges::any_of(asked,
                                                     [&](const ItemKey& _key)
                                                     {
                                                       const auto found = m_wanted.find(_key);
                                                       return found != m_wanted.end() && found->second.item.change == _version;
                                                     });
                        });
  if (!isOfAsked)
  {
    NoteNotReached(_device); // a store that keeps the rules answers what it was asked
    return;
  }
  m_heardStoodLong = _fetched.stoodLong;
  if (_fetched.pieces.empty())
  {
    // It has none of these, or not by the changes they were asked for with.
    for (const ItemKey& key : asked)
    {
      if (const auto found = m_wanted.find(key); found != m_wanted.end())
      {
        NoteHasNothing(_device, found->second);
      }
    }
    return;
  }
  // What it left out had no room, or it does not have it. Asked again without what came, it says which.
  for (const Sync::FetchedPiece& piece : _fetched.pieces)
  {
    const ItemKey key{piece.kind, piece.name};
    if (asked.erase(key) == 0)
    {
      NoteNotReached(_device); // a store that keeps the rules answers what it was asked, once
      return;
    }
    // One that came another way, or was given up and is wanted anew, is not this one's any more.
    const auto found = m_wanted.find(key);
    if (found == m_wanted.end())
    {
      continue;
    }
    if (found->second.item.change == piece.change && found->second.bytes.size() == piece.offsetBytes)
    {
      TakePiece(_device, found->second, piece);
    }
    else
    {
      NoteHasNothing(_device, found->second); // not what was asked for, and asking at once again would go on for ever
    }
  }
  KeepWhole();
}

void ItemFetching::StartOver(Wanted& _wanted) noexcept
{
  _wanted.bytes.clear();
  _wanted.givers.clear();
  _wanted.itemBytes = 0;
  _wanted.isWhole = false;
}

void ItemFetching::TakePiece(const Crypto::Hash256& _device, Wanted& _wanted, const Sync::FetchedPiece& _piece) noexcept
{
  const bool isSizeKnown = !_wanted.bytes.empty();
  const auto breakOff = [&_device, &_wanted, this]()
  {
    // Whoever gave all of it gave it wrong. Among several nobody can say who did.
    if (std::ranges::all_of(_wanted.givers, [&_device](const Crypto::Hash256& _giver) { return _giver == _device; }))
    {
      _wanted.brokenWith.insert(_device);
    }
    _wanted.isFromOne = true;
    StartOver(_wanted);
  };
  if (_piece.bytes.empty() || _piece.itemBytes > CeilingOf(_piece.kind) || (isSizeKnown && _piece.itemBytes != _wanted.itemBytes) ||
      _piece.bytes.size() > _piece.itemBytes - _wanted.bytes.size())
  {
    breakOff();
    return;
  }
  _wanted.itemBytes = _piece.itemBytes;
  _wanted.givers.insert(_device);
  _wanted.bytes.insert(_wanted.bytes.end(), _piece.bytes.begin(), _piece.bytes.end());
  if (_wanted.bytes.size() != _wanted.itemBytes)
  {
    return;
  }
  const Encoding::ItemKind kind = ItemKindOf(_piece.kind);
  if (Encoding::NameOfItem(kind, _wanted.bytes) != _piece.name || !Encoding::IsItemWellFormed(kind, _wanted.bytes))
  {
    breakOff();
    return;
  }
  _wanted.isWhole = true;
}

void ItemFetching::KeepWhole() noexcept
{
  for (auto entry = m_wanted.begin(); entry != m_wanted.end();)
  {
    Wanted& wanted = entry->second;
    const Encoding::ItemKind kind = ItemKindOf(wanted.item.kind);
    if (m_storage.Index().FindItem(kind, wanted.item.name) == nullptr)
    {
      if (!wanted.isWhole)
      {
        ++entry;
        continue;
      }
      const auto kept = m_storage.KeepItem(kind, wanted.bytes);
      if (!kept && kept.error().fault == StoreFault::TooMuchWaiting)
      {
        ++entry; // there is room once more of the store is durable
        continue;
      }
    }
    entry = m_wanted.erase(entry); // it is here, or there is no room for it and never will be
  }
}

} // namespace Neuron::ObjectStoreCore
