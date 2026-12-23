// ObjectStoreCore/BackupReading.cpp
#include "pch.h"
#include "ObjectStoreCore/BackupReading.h"
#include "ObjectStoreCore/StoreAnswers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <set>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{
namespace
{

using Encoding::BackupCursor;
using Encoding::BackupSection;

/// In a cursor: everything of the device or the object it names was in a part before.
constexpr std::uint64_t ALL_OF_IT = std::numeric_limits<std::uint64_t>::max();

/// Fills one part, up to what an answer has room for.
class Filling
{
public:
  explicit Filling(std::size_t _bytesMax) noexcept
    : m_bytesMax(_bytesMax)
  {
  }
  /// Whether a name of an item still goes in.
  [[nodiscard]] bool HasRoomForName() noexcept
  {
    constexpr std::size_t NAME_BYTES = 33;
    if (!part.items.empty() && (part.items.size() == Encoding::BACKUP_PART_ITEMS_MAX || m_bytes + NAME_BYTES > m_bytesMax))
    {
      return false;
    }
    m_bytes += NAME_BYTES;
    return true;
  }
  /// Whether the record went in. One always does.
  [[nodiscard]] bool Add(const Encoding::BackupRecord& _record) noexcept
  {
    auto bytes = Encoding::WriteBackupRecord(_record);
    if (!bytes)
    {
      return true; // what does not write as a record of a backup is in none: a restore then says what is missing
    }
    if (!part.records.empty() && (part.records.size() == Encoding::BACKUP_PART_RECORDS_MAX || m_bytes + bytes->size() > m_bytesMax))
    {
      return false;
    }
    m_bytes += bytes->size();
    part.records.push_back(std::move(*bytes));
    return true;
  }

  Encoding::BackupPart part;

private:
  std::size_t m_bytesMax;
  std::size_t m_bytes = 0;
};

/// The credentials from the cursor on. Whether the section ended.
[[nodiscard]] bool AddCredentials(const StoreIndex& _index, BackupCursor& _cursor, Filling& _filling) noexcept
{
  const std::vector<HeldCredential>& held = _index.CredentialsHeld();
  for (; _cursor.index < held.size(); ++_cursor.index)
  {
    const HeldCredential& credential = held[static_cast<std::size_t>(_cursor.index)];
    const std::vector<std::uint8_t>* signatures = _index.FindSignatures(credential.name);
    if (signatures == nullptr || signatures->empty())
    {
      continue; // nothing would let a restore take it
    }
    if (!_filling.Add(Encoding::BackedCredential{{.kind = credential.kind, .item = credential.bytes, .signatures = *signatures}}))
    {
      return false;
    }
  }
  return true;
}

/// One device's chain from the cursor on: its line in stretches, then what its working keys signed last, then its end.
[[nodiscard]] bool AddChain(const StoreIndex& _index, const Crypto::Hash256& _device, const HeldChain& _chain, BackupCursor& _cursor,
                            Filling& _filling) noexcept
{
  const std::vector<Encoding::ChainEntry>& line = _chain.line;
  while (_cursor.index < line.size())
  {
    const auto first = static_cast<std::size_t>(_cursor.index);
    // A stretch ends where every backup ends it, so that the same items make the same record.
    const std::size_t end = std::min(line.size(), (first / Encoding::BACKUP_CHAIN_ITEMS + 1) * Encoding::BACKUP_CHAIN_ITEMS);
    Encoding::BackedChain stretch{.device = _device, .stretch = {.start = {}, .items = {}}};
    if (first != 0)
    {
      stretch.stretch.start = {.number = line[first - 1].number, .hash = LinkOf(_device, line[first - 1])};
    }
    for (std::size_t place = first; place != end; ++place)
    {
      stretch.stretch.items.push_back(line[place].item);
    }
    if (!_filling.Add(stretch))
    {
      return false;
    }
    _cursor.index = end;
  }
  if (line.empty())
  {
    return true; // nothing of it is held from its beginning
  }
  // The signatures and the end go with the last stretch or after it, and are small. One signed link is enough: the
  // highest, from which the chain leads back to every item below it. What stands above it is nobody's yet.
  for (std::size_t place = line.size(); place != 0; --place)
  {
    const Encoding::ItemLink link{.number = line[place - 1].number, .hash = LinkOf(_device, line[place - 1])};
    const std::vector<std::uint8_t>* signatures = _index.FindSignatures(link.hash);
    if (signatures != nullptr && !signatures->empty())
    {
      if (!_filling.Add(Encoding::BackedSignatures{.device = _device, .link = link, .signatures = *signatures}))
      {
        return false; // the next part begins with it: the cursor stands behind the last stretch
      }
      break;
    }
  }
  _filling.part.chains.push_back({.device = _device, .end = {.number = line.back().number, .hash = LinkOf(_device, line.back())}});
  return true;
}

/// One object's changes from the cursor on, then its heads.
[[nodiscard]] bool AddObject(const StoreIndex& _index, const Crypto::Hash256& _name, const HeldObject& _object, BackupCursor& _cursor,
                             Filling& _filling) noexcept
{
  for (; _cursor.index < _object.writes.size(); ++_cursor.index)
  {
    const HeldChange* change = _index.FindChange(_object.writes[static_cast<std::size_t>(_cursor.index)]);
    if (change != nullptr && !_filling.Add(Encoding::BackedChange{change->bytes}))
    {
      return false;
    }
  }
  if (!_object.heads.empty() && _object.heads.size() <= Encoding::BACKUP_OBJECT_HEADS_MAX)
  {
    _filling.part.objects.push_back({.object = _name, .heads = {_object.heads.begin(), _object.heads.end()}});
  }
  return true;
}

/// The devices or the objects from the cursor on, each with `_add`. Whether the section ended.
template <class Held, class Add>
[[nodiscard]] bool AddEach(const std::map<Crypto::Hash256, Held>& _held, BackupCursor& _cursor, std::size_t _countMax,
                           std::size_t (*_countOf)(const Encoding::BackupPart&), Filling& _filling, Add&& _add) noexcept
{
  auto entry = _cursor.index == ALL_OF_IT ? _held.upper_bound(_cursor.name) : _held.lower_bound(_cursor.name);
  for (; entry != _held.end(); ++entry)
  {
    if (entry->first != _cursor.name || _cursor.index == ALL_OF_IT)
    {
      _cursor.name = entry->first;
      _cursor.index = 0;
    }
    if (_countOf(_filling.part) == _countMax || !_add(entry->first, entry->second))
    {
      return false;
    }
    _cursor.index = ALL_OF_IT;
  }
  return true;
}

/// The names of the items after the cursor's. Whether the section ended.
[[nodiscard]] bool AddItems(const StoreIndex& _index, BackupCursor& _cursor, Filling& _filling) noexcept
{
  const auto& items = _index.Items();
  auto item = _cursor.index == 0 ? items.begin() : items.upper_bound({static_cast<Encoding::ItemKind>(_cursor.index), _cursor.name});
  for (; item != items.end(); ++item)
  {
    if (!_filling.HasRoomForName())
    {
      return false;
    }
    _filling.part.items.push_back({.kind = item->first.first, .name = item->first.second});
    _cursor.index = static_cast<std::uint64_t>(item->first.first);
    _cursor.name = item->first.second;
  }
  return true;
}

/// The key events that none of the others rests on.
[[nodiscard]] std::vector<Crypto::Hash256> FrontierOf(const StoreIndex& _index) noexcept
{
  std::set<Crypto::Hash256> rested;
  for (const HeldKeyEvent& event : _index.KeyEvents())
  {
    rested.insert(event.restsOn.begin(), event.restsOn.end());
  }
  std::vector<Crypto::Hash256> frontier;
  for (const HeldKeyEvent& event : _index.KeyEvents())
  {
    if (!rested.contains(event.name) && frontier.size() < Encoding::BACKUP_FRONTIER_MAX)
    {
      frontier.push_back(event.name);
    }
  }
  std::ranges::sort(frontier);
  return frontier;
}

[[nodiscard]] Encoding::BackupPart PartFrom(const StoreIndex& _index, BackupCursor _cursor, std::size_t _partBytesMax) noexcept
{
  Filling filling(_partBytesMax);
  const auto next = [&_cursor](BackupSection _section) { _cursor = {.section = _section, .name = {}, .index = 0}; };
  if (_cursor.section == BackupSection::Credentials && AddCredentials(_index, _cursor, filling))
  {
    next(BackupSection::Chains);
  }
  if (_cursor.section == BackupSection::Chains &&
      AddEach(
        _index.Chains(), _cursor, Encoding::BACKUP_CHAINS_MAX, [](const Encoding::BackupPart& _part) { return _part.chains.size(); },
        filling,
        [&](const Crypto::Hash256& _device, const HeldChain& _chain) { return AddChain(_index, _device, _chain, _cursor, filling); }))
  {
    next(BackupSection::Objects);
  }
  if (_cursor.section == BackupSection::Objects &&
      AddEach(
        _index.Objects(), _cursor, Encoding::BACKUP_OBJECTS_MAX, [](const Encoding::BackupPart& _part) { return _part.objects.size(); },
        filling,
        [&](const Crypto::Hash256& _name, const HeldObject& _object) { return AddObject(_index, _name, _object, _cursor, filling); }))
  {
    next(BackupSection::Items);
  }
  if (_cursor.section == BackupSection::Items && AddItems(_index, _cursor, filling))
  {
    next(BackupSection::End);
    filling.part.logFrontier = FrontierOf(_index);
    filling.part.isLast = true;
  }
  filling.part.next = _cursor;
  return std::move(filling.part);
}

[[nodiscard]] Encoding::BackupItemPiece PieceOf(const StoreIndex& _index, const Encoding::AskBackupItem& _asked,
                                                ItemReading& _reading) noexcept
{
  const HeldItem* item = _index.FindItem(_asked.kind, _asked.name);
  if (item == nullptr || _asked.offsetBytes >= item->itemBytes)
  {
    return {};
  }
  const auto sizeBytes =
    std::min<std::uint32_t>(item->itemBytes - _asked.offsetBytes, static_cast<std::uint32_t>(Encoding::BACKUP_ITEM_PIECE_BYTES_MAX));
  const std::vector<std::uint8_t>* bytes = _reading.FindPart(_asked.kind, _asked.name, *item, _asked.offsetBytes, sizeBytes);
  // While it has not been read the answer is not sent, and the question comes again.
  return {.itemBytes = item->itemBytes, .bytes = bytes == nullptr ? std::vector<std::uint8_t>(1) : *bytes};
}

} // namespace

Encoding::BackupAnswer AnswerForBackup(const StoreIndex& _index, const Encoding::BackupQuestion& _question, ItemReading& _reading,
                                       std::size_t _partBytesMax) noexcept
{
  if (const auto* part = std::get_if<Encoding::AskBackupPart>(&_question))
  {
    return PartFrom(_index, part->from, _partBytesMax);
  }
  return PieceOf(_index, std::get<Encoding::AskBackupItem>(_question), _reading);
}

} // namespace Neuron::ObjectStoreCore
