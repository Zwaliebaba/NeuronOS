// ObjectStoreCore/BackupReading.cpp
#include "pch.h"
#include "ObjectStoreCore/BackupReading.h"
#include "ObjectStoreCore/StoreAnswers.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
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

[[nodiscard]] Crypto::Hash256 NameOfRecord(const Encoding::BackupRecord& _record) noexcept
{
  const auto bytes = Encoding::WriteBackupRecord(_record);
  return bytes ? Encoding::NameOfNodeItem(Encoding::NodeItemKind::Record, *bytes) : Crypto::Hash256{};
}

/// A credential as a backup holds it, if a restore could take it.
[[nodiscard]] std::optional<Encoding::BackedCredential> BackedOf(const StoreIndex& _index, const HeldCredential& _credential) noexcept
{
  const std::vector<std::uint8_t>* signatures = _index.FindSignatures(_credential.name);
  if (signatures == nullptr || signatures->empty())
  {
    return std::nullopt;
  }
  return Encoding::BackedCredential{{.kind = _credential.kind, .item = _credential.bytes, .signatures = *signatures}};
}

/// The lists that say where each credential is, in the order the store holds them.
[[nodiscard]] std::vector<Encoding::BackedCredentialList> ListsOfCredentials(const StoreIndex& _index) noexcept
{
  std::vector<Encoding::BackedCredentialList> lists;
  for (const HeldCredential& credential : _index.CredentialsHeld())
  {
    const auto backed = BackedOf(_index, credential);
    if (!backed)
    {
      continue;
    }
    if (lists.empty() || lists.back().credentials.size() == Encoding::BACKUP_LISTED_CREDENTIALS_MAX)
    {
      lists.emplace_back();
    }
    lists.back().credentials.push_back({.credential = credential.name, .record = NameOfRecord(*backed)});
  }
  return lists;
}

/// The credentials from the cursor on, and after the last of them the lists. Whether the section ended.
[[nodiscard]] bool AddCredentials(const StoreIndex& _index, BackupCursor& _cursor, Filling& _filling) noexcept
{
  const std::vector<HeldCredential>& held = _index.CredentialsHeld();
  for (; _cursor.index < held.size(); ++_cursor.index)
  {
    const auto backed = BackedOf(_index, held[static_cast<std::size_t>(_cursor.index)]);
    if (backed && !_filling.Add(*backed))
    {
      return false;
    }
  }
  // An index past the credentials counts the lists that were in a part before.
  const std::vector<Encoding::BackedCredentialList> lists = ListsOfCredentials(_index);
  for (; _cursor.index - held.size() < lists.size(); ++_cursor.index)
  {
    if (!_filling.Add(lists[static_cast<std::size_t>(_cursor.index - held.size())]))
    {
      return false;
    }
  }
  return true;
}

/// Whether every chunk and epoch record that a manifest names is here.
[[nodiscard]] bool HoldsWhatItNames(const StoreIndex& _index, const HeldManifest& _manifest) noexcept
{
  return std::ranges::all_of(_manifest.chunks, [&_index](const Crypto::Hash256& _chunk)
                             { return _index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; }) &&
         std::ranges::all_of(_manifest.epochs, [&_index](const Crypto::Hash256& _epoch)
                             { return _index.FindItem(Encoding::ItemKind::EpochRecord, _epoch) != nullptr; });
}

/// Whether a version whose chunks are not all here is complete all the same: its content was given up here, or it was
/// taken without content, and every head of its object is here whole (ADR-130). It is neither missing nor whole, and
/// nothing more of it will come from this store.
[[nodiscard]] bool IsCompleteWithoutContent(const StoreIndex& _index, const Crypto::Hash256& _change,
                                            const HeldManifest& _manifest) noexcept
{
  const HeldVersionNotes* noted = _index.FindVersionNotes(_change);
  const HeldObject* object = noted == nullptr || noted->content == VersionContent::Here ? nullptr : _index.FindObject(_manifest.object);
  return object != nullptr && !object->heads.contains(_change) &&
         std::ranges::all_of(object->heads,
                             [&_index](const Crypto::Hash256& _head)
                             {
                               const HeldChange* head = _index.FindChange(_head);
                               const HeldManifest* manifest =
                                 head == nullptr || !head->manifest ? nullptr : _index.FindManifest(*head->manifest);
                               return manifest != nullptr && HoldsWhatItNames(_index, *manifest);
                             });
}

/// How a change is here, with everything it leads to, as sync says what a change leads to (ObjectStoreCore/SyncAnswers.cpp).
enum class HeldAs : std::uint8_t
{
  Missing,
  Whole,
  WithoutContent // for good, and it is complete all the same
};

[[nodiscard]] HeldAs HowHeld(const StoreIndex& _index, const Crypto::Hash256& _change) noexcept
{
  const HeldChange* change = _index.FindChange(_change);
  if (change == nullptr)
  {
    return HeldAs::Missing;
  }
  if (!change->manifest)
  {
    // A creation is whole by itself. The component it is bound to is not asked for: a store need not hold it as an item
    // of its own, since an app's version carries its components as content (ADR-096), and that is a write.
    return HeldAs::Whole;
  }
  const HeldManifest* manifest = _index.FindManifest(*change->manifest);
  if (manifest == nullptr || _index.FindItem(Encoding::ItemKind::Manifest, *change->manifest) == nullptr)
  {
    return HeldAs::Missing;
  }
  if (HoldsWhatItNames(_index, *manifest))
  {
    return HeldAs::Whole;
  }
  return IsCompleteWithoutContent(_index, _change, *manifest) ? HeldAs::WithoutContent : HeldAs::Missing;
}

/// What a backup says of an item of a chain. That a version has no content is said by the store's own note alone: where
/// a chunk is merely not here, the change is held, and a restore finds that something is missing.
[[nodiscard]] Encoding::BackedAs BackedAsOf(const StoreIndex& _index, const Encoding::ChainEntry& _entry) noexcept
{
  if (_entry.kind != Encoding::LinkKind::Change)
  {
    return _index.HoldsRecord(_entry.item) ? Encoding::BackedAs::Held : Encoding::BackedAs::NotHeld;
  }
  if (_index.FindChange(_entry.item) == nullptr)
  {
    return Encoding::BackedAs::NotHeld;
  }
  const HeldVersionNotes* noted = _index.FindVersionNotes(_entry.item);
  const bool mayBeWithout = noted != nullptr && noted->content != VersionContent::Here;
  return mayBeWithout && HowHeld(_index, _entry.item) == HeldAs::WithoutContent ? Encoding::BackedAs::HeldWithoutContent
                                                                                : Encoding::BackedAs::Held;
}

/// The stretch of a line that begins after `_first` items: as far as a stretch goes, and back from there to a link
/// whose signature is here, as one store hands a stretch to another (ObjectStoreCore/SyncAnswers.cpp). None where no
/// signature is in reach: what stands there is nobody's yet, and waits for the next backup.
[[nodiscard]] std::optional<Encoding::BackedChain> StretchFrom(const StoreIndex& _index, const Crypto::Hash256& _device,
                                                               const std::vector<Encoding::ChainEntry>& _line, std::size_t _first) noexcept
{
  std::size_t end = std::min(_line.size(), _first + Encoding::BACKUP_CHAIN_ITEMS);
  const std::vector<std::uint8_t>* signatures = nullptr;
  for (; end > _first; --end)
  {
    signatures = _index.FindSignatures(LinkOf(_device, _line[end - 1]));
    if (signatures != nullptr && !signatures->empty())
    {
      break;
    }
  }
  if (end == _first || signatures == nullptr)
  {
    return std::nullopt;
  }
  Encoding::BackedChain stretch{.device = _device, .start = {}, .items = {}, .signatures = *signatures};
  if (_first != 0)
  {
    stretch.start = {.number = _line[_first - 1].number, .hash = LinkOf(_device, _line[_first - 1])};
  }
  for (std::size_t place = _first; place != end; ++place)
  {
    const Encoding::ChainEntry& entry = _line[place];
    stretch.items.push_back({.name = entry.item, .kind = entry.kind, .held = BackedAsOf(_index, entry)});
  }
  return stretch;
}

/// One device's chain from the cursor on, in stretches, and after the last its end with the names of them all.
[[nodiscard]] bool AddChain(const StoreIndex& _index, const Crypto::Hash256& _device, const HeldChain& _chain, BackupCursor& _cursor,
                            Filling& _filling) noexcept
{
  const std::vector<Encoding::ChainEntry>& line = _chain.line;
  if (line.empty() || line.front().number != 1)
  {
    return true; // nothing of it is held from its beginning
  }
  while (const auto stretch = StretchFrom(_index, _device, line, static_cast<std::size_t>(_cursor.index)))
  {
    if (!_filling.Add(*stretch))
    {
      return false;
    }
    _cursor.index += stretch->items.size();
  }
  if (_cursor.index == 0)
  {
    return true;
  }
  // The end says which records make the chain, so they are named once more here. They are the same records: a stretch
  // is a function of the line, of the signatures held and of what is held of its items. Where one of these changed since
  // an earlier part, the broker finds a name here that it was not given a record for, and begins the backup again.
  const Encoding::ChainEntry& last = line[static_cast<std::size_t>(_cursor.index) - 1];
  Encoding::BackedChainEnd end{.device = _device, .end = {.number = last.number, .hash = LinkOf(_device, last)}, .stretches = {}};
  for (std::size_t first = 0; first < _cursor.index;)
  {
    const auto stretch = StretchFrom(_index, _device, line, first);
    if (!stretch || end.stretches.size() == Encoding::BACKUP_STRETCHES_MAX)
    {
      return true; // a chain longer than a manifest names is in none
    }
    end.stretches.push_back(NameOfRecord(*stretch));
    first += stretch->items.size();
  }
  _filling.part.chains.push_back(std::move(end));
  return true;
}

/// One object's changes from the cursor on, then its heads. The change that created it is the first of them, and has
/// the object's name; the cursor counts it, so that a part that ends inside an object names nothing twice.
[[nodiscard]] bool AddObject(const StoreIndex& _index, const Crypto::Hash256& _name, const HeldObject& _object, BackupCursor& _cursor,
                             Filling& _filling) noexcept
{
  for (; _cursor.index < _object.writes.size() + 1; ++_cursor.index)
  {
    const Crypto::Hash256& change = _cursor.index == 0 ? _name : _object.writes[static_cast<std::size_t>(_cursor.index - 1)];
    if (_index.FindChange(change) == nullptr)
    {
      continue;
    }
    if (!_filling.HasRoomForName())
    {
      return false;
    }
    _filling.part.items.push_back({.kind = Encoding::NodeItemKind::Change, .name = change});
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
  // An item is the same thing on a node as here, under the same name and the same number of its kind.
  for (; item != items.end(); ++item)
  {
    if (!_filling.HasRoomForName())
    {
      return false;
    }
    _filling.part.items.push_back(
      {.kind = static_cast<Encoding::NodeItemKind>(static_cast<std::uint8_t>(item->first.first)), .name = item->first.second});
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
  if (_asked.kind == Encoding::NodeItemKind::Change)
  {
    // A change is in the index whole, and smaller than a piece.
    const HeldChange* change = _index.FindChange(_asked.name);
    if (change == nullptr || _asked.offsetBytes != 0)
    {
      return {};
    }
    return {.itemBytes = static_cast<std::uint32_t>(change->bytes.size()), .bytes = change->bytes};
  }
  if (_asked.kind > Encoding::NodeItemKind::KeyGrant)
  {
    return {}; // a record of a backup is made here and never kept here
  }
  const auto kind = static_cast<Encoding::ItemKind>(static_cast<std::uint8_t>(_asked.kind));
  const HeldItem* item = _index.FindItem(kind, _asked.name);
  if (item == nullptr || _asked.offsetBytes >= item->itemBytes)
  {
    return {};
  }
  const auto sizeBytes =
    std::min<std::uint32_t>(item->itemBytes - _asked.offsetBytes, static_cast<std::uint32_t>(Encoding::BACKUP_ITEM_PIECE_BYTES_MAX));
  const std::vector<std::uint8_t>* bytes = _reading.FindPart(kind, _asked.name, *item, _asked.offsetBytes, sizeBytes);
  // While it has not been read the answer is not sent, and the question comes again.
  return {.itemBytes = item->itemBytes, .bytes = bytes == nullptr ? std::vector<std::uint8_t>(1) : *bytes};
}

[[nodiscard]] Encoding::BackupHeld HeldOf(const StoreIndex& _index, const Encoding::AskBackupHeld& _asked) noexcept
{
  Encoding::BackupHeld held;
  for (const Crypto::Hash256& change : _asked.changes)
  {
    const HeldAs heldAs = HowHeld(_index, change);
    held.missingCount += heldAs == HeldAs::Missing ? 1 : 0;
    if (heldAs == HeldAs::WithoutContent)
    {
      held.withoutContent.push_back(change);
    }
  }
  std::ranges::sort(held.withoutContent); // they are asked for in any order, and perhaps twice
  const auto repeated = std::ranges::unique(held.withoutContent);
  held.withoutContent.erase(repeated.begin(), repeated.end());
  for (const Crypto::Hash256& record : _asked.records)
  {
    held.missingCount += _index.HoldsRecord(record) ? 0 : 1;
  }
  return held;
}

} // namespace

Encoding::BackupAnswer AnswerForBackup(const StoreIndex& _index, const Encoding::BackupQuestion& _question, ItemReading& _reading,
                                       std::size_t _partBytesMax) noexcept
{
  if (const auto* held = std::get_if<Encoding::AskBackupHeld>(&_question))
  {
    return HeldOf(_index, *held);
  }
  if (const auto* part = std::get_if<Encoding::AskBackupPart>(&_question))
  {
    return PartFrom(_index, part->from, _partBytesMax);
  }
  const auto* item = std::get_if<Encoding::AskBackupItem>(&_question);
  return item != nullptr ? PieceOf(_index, *item, _reading) : Encoding::BackupAnswer{};
}

} // namespace Neuron::ObjectStoreCore
