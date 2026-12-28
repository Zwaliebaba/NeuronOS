// ObjectStoreCore/StoreIndex.cpp
#include "pch.h"
#include "ObjectStoreCore/StoreIndex.h"

#include "ObjectStoreCore/Choice.h"
#include "ObjectStoreCore/CommitJudge.h"

#include <algorithm>
#include <ranges>
#include <utility>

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

Crypto::Hash256 LinkOf(const Crypto::Hash256& _device, const Encoding::ChainEntry& _entry) noexcept
{
  return Encoding::LinkOf(_device, {.number = _entry.number, .previous = _entry.previous}, _entry.kind, _entry.item);
}

std::optional<Crypto::Hash256> OnlyWriterOf(const Encoding::ConsistencyMode& _mode) noexcept
{
  if (const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&_mode))
  {
    return decided->device;
  }
  if (const auto* single = std::get_if<Encoding::SingleWriter>(&_mode))
  {
    return single->device;
  }
  return std::nullopt;
}

std::uint64_t RoomForItem(Encoding::ItemKind _kind) noexcept
{
  switch (_kind)
  {
  case Encoding::ItemKind::Manifest:
    return ITEM_ENTRY_BYTES + MANIFEST_ENTRY_BYTES;
  case Encoding::ItemKind::EpochRecord:
  case Encoding::ItemKind::KeyGrant:
    return ITEM_ENTRY_BYTES + LINK_BYTES;
  case Encoding::ItemKind::Chunk:
  case Encoding::ItemKind::Component:
    break;
  }
  return ITEM_ENTRY_BYTES;
}

HeldManifest ManifestAsHeld(const Encoding::Manifest& _manifest) noexcept
{
  std::set<Crypto::Hash256> chunks;
  std::set<Crypto::Hash256> epochs;
  for (const Encoding::ManifestChunk& chunk : _manifest.chunks)
  {
    chunks.insert(chunk.address);
    epochs.insert(chunk.epoch);
  }
  return {.object = _manifest.object,
          .device = _manifest.device,
          .number = _manifest.number,
          .objectType = _manifest.objectType,
          .chunks = {chunks.begin(), chunks.end()},
          .epochs = {epochs.begin(), epochs.end()}};
}

StoreIndex::StoreIndex(std::uint64_t _heldBytesMax) noexcept
  : m_heldBytesMax(_heldBytesMax)
{
}

std::expected<void, StoreFault> StoreIndex::TakeRecord(std::span<const std::uint8_t> _record) noexcept
{
  ++m_readCount;
  const auto record = Encoding::ReadStoreRecord(_record);
  if (!record)
  {
    return std::unexpected(record.error() == Encoding::EncodingFault::UnsupportedVersion ? StoreFault::UnsupportedVersion
                                                                                         : StoreFault::Unreadable);
  }
  const auto* commit = std::get_if<Encoding::StoreCommit>(&*record);
  const auto* piece = std::get_if<Encoding::ItemPiece>(&*record);
  if (commit != nullptr)
  {
    if (const auto mark = TakeCopyMark(*commit))
    {
      m_unfinished.reset();
      return *mark;
    }
  }
  // What only takes away needs no room.
  if (!HasRoomToReadAgain(piece != nullptr ? RoomForItem(piece->kind) : _record.size()) && (commit == nullptr || !IsDrop(*commit)))
  {
    return std::unexpected(StoreFault::NoRoom);
  }
  if (piece != nullptr)
  {
    return TakePiece(*piece);
  }
  // A crash cut the item off, and what came after the restart follows it.
  m_unfinished.reset();
  if (commit != nullptr)
  {
    // What was written before stands: its notes are not judged again, so no period is held against them.
    auto judged = JudgeCommit(*this, *commit, CommitOrigin::Settled, {}, {}, 0, {});
    if (!judged)
    {
      return std::unexpected(judged.error().fault);
    }
    TakeCommit(std::move(*judged));
  }
  return {};
}

std::optional<std::expected<void, StoreFault>> StoreIndex::TakeCopyMark(const Encoding::StoreCommit& _commit) noexcept
{
  // Each is alone in its commit, by the reader.
  if (const auto* begun = std::get_if<Encoding::CopyBegunEntry>(&_commit.entries.front()))
  {
    if (m_readCount != 1)
    {
      return std::unexpected(StoreFault::CopyOutOfPlace);
    }
    m_generation = begun->generation;
    m_isHalfCopied = true;
    return std::expected<void, StoreFault>{};
  }
  if (const auto* whole = std::get_if<Encoding::CopyWholeEntry>(&_commit.entries.front()))
  {
    if (!m_isHalfCopied || whole->generation != m_generation || whole->recordCount != m_readCount - 1)
    {
      return std::unexpected(StoreFault::CopyOutOfPlace);
    }
    m_isHalfCopied = false;
    return std::expected<void, StoreFault>{};
  }
  return std::nullopt;
}

std::uint64_t StoreIndex::Generation() const noexcept
{
  return m_generation;
}

bool StoreIndex::IsHalfCopied() const noexcept
{
  return m_isHalfCopied;
}

std::uint64_t StoreIndex::ReadCount() const noexcept
{
  return m_readCount;
}

void StoreIndex::TakeCopiedItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name, std::span<const std::uint8_t> _item,
                                std::uint64_t _recordCount) noexcept
{
  m_unfinished.reset();
  TakeItem(_kind, _name, _item, m_readCount + 1);
  m_readCount += _recordCount;
}

std::expected<void, StoreFault> StoreIndex::TakePiece(const Encoding::ItemPiece& _piece) noexcept
{
  if (_piece.offsetBytes == 0)
  {
    m_unfinished = UnfinishedItem{.kind = _piece.kind, .itemBytes = _piece.itemBytes, .firstRecord = m_readCount, .bytes = {}};
  }
  else if (!m_unfinished || m_unfinished->kind != _piece.kind || m_unfinished->itemBytes != _piece.itemBytes ||
           m_unfinished->bytes.size() != _piece.offsetBytes)
  {
    return std::unexpected(StoreFault::PieceOutOfPlace);
  }
  m_unfinished->bytes.insert(m_unfinished->bytes.end(), _piece.bytes.begin(), _piece.bytes.end());
  if (m_unfinished->bytes.size() == m_unfinished->itemBytes)
  {
    // Nothing is kept that its own reader refuses (ObjectStorage::KeepItem), so this is a store another build wrote: the
    // first stage's, whose chunks were not encrypted (ADR-073).
    if (!Encoding::IsItemWellFormed(_piece.kind, m_unfinished->bytes))
    {
      return std::unexpected(StoreFault::Unreadable);
    }
    const Crypto::Hash256 name = Encoding::NameOfItem(_piece.kind, m_unfinished->bytes);
    TakeItem(_piece.kind, name, m_unfinished->bytes, m_unfinished->firstRecord);
    m_unfinished.reset();
  }
  return {};
}

void StoreIndex::TakeItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name, std::span<const std::uint8_t> _item,
                          std::uint64_t _firstRecord) noexcept
{
  const HeldItem item{.firstRecord = _firstRecord, .itemBytes = static_cast<std::uint32_t>(_item.size())};
  if (!m_items.try_emplace(std::pair(_kind, _name), item).second)
  {
    return;
  }
  Hold(RoomForItem(_kind));
  m_chunkBytes += _kind == Encoding::ItemKind::Chunk ? item.itemBytes : 0;
  m_itemBytes += item.itemBytes;
  if (_kind == Encoding::ItemKind::Manifest)
  {
    if (const auto manifest = Encoding::ReadManifest(_item))
    {
      const HeldManifest& held = m_manifests.try_emplace(_name, ManifestAsHeld(*manifest)).first->second;
      Hold((held.chunks.size() + held.epochs.size()) * Crypto::HASH256_BYTES);
    }
  }
  else if (_kind == Encoding::ItemKind::EpochRecord)
  {
    if (const auto record = Encoding::ReadEpochRecord(_item))
    {
      m_epochObjects.try_emplace(_name, record->head.object);
      m_epochs[record->head.object].push_back(_name);
    }
  }
  else if (_kind == Encoding::ItemKind::KeyGrant)
  {
    if (const auto grant = Encoding::ReadKeyGrant(_item))
    {
      m_grants.insert_or_assign(std::pair(grant->head.epoch, grant->reader.keyGroup), _name);
      m_grantsBy.insert_or_assign(std::tuple(grant->head.epoch, grant->reader.keyGroup, grant->head.signer.device), _name);
    }
  }
}

const HeldManifest* StoreIndex::FindManifest(const Crypto::Hash256& _name) const noexcept
{
  return Find(m_manifests, _name);
}

const Crypto::Hash256* StoreIndex::FindEpochObject(const Crypto::Hash256& _epoch) const noexcept
{
  return Find(m_epochObjects, _epoch);
}

const std::vector<Crypto::Hash256>* StoreIndex::EpochsOf(const Crypto::Hash256& _object) const noexcept
{
  return Find(m_epochs, _object);
}

const Crypto::Hash256* StoreIndex::FindGrant(const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup) const noexcept
{
  return Find(m_grants, std::pair(_epoch, _keyGroup));
}

const Crypto::Hash256* StoreIndex::FindGrantBy(const Crypto::Hash256& _epoch, const Crypto::Hash256& _keyGroup,
                                               const Crypto::Hash256& _signer) const noexcept
{
  return Find(m_grantsBy, std::tuple(_epoch, _keyGroup, _signer));
}

void StoreIndex::TakeCommit(JudgedCommit _commit) noexcept
{
  for (CommitPart& part : _commit.parts)
  {
    WithChoice(part, [this](auto& _part) { TakePart(_part); });
  }
}

void StoreIndex::StateHeirs(const std::vector<Encoding::DeviceHeir>& _heirs) noexcept
{
  std::map<Crypto::Hash256, Encoding::DeviceHeir> heirs;
  for (const Encoding::DeviceHeir& heir : _heirs)
  {
    heirs.try_emplace(heir.device, heir);
  }
  if (heirs == m_heirs)
  {
    return;
  }
  m_heirs.swap(heirs);
  for (auto& [name, object] : m_objects)
  {
    const auto writer = OnlyWriterOf(object.creation.mode);
    if (!writer || (!m_heirs.contains(*writer) && !heirs.contains(*writer)))
    {
      continue;
    }
    object.heads = {name};
    for (const Crypto::Hash256& written : object.writes)
    {
      const HeldChange* held = FindChange(written);
      if (held == nullptr)
      {
        continue; // a write is held for as long as its object names it
      }
      const auto change = Encoding::ReadChange(held->bytes);
      if (const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr)
      {
        MoveHeads(object, written, *change, *write);
      }
    }
  }
}

bool StoreIndex::CountsForTheOrder(const Encoding::CreateObject& _creation, const Crypto::Hash256& _device,
                                   std::uint64_t _number) const noexcept
{
  auto decider = OnlyWriterOf(_creation.mode);
  if (!decider)
  {
    return true;
  }
  // Each device is removed once, so the line from heir to heir has no more steps than there are heirs.
  for (std::size_t step = 0; step <= m_heirs.size(); ++step)
  {
    const auto next = m_heirs.find(*decider);
    if (*decider == _device)
    {
      return next == m_heirs.end() || _number <= next->second.start;
    }
    if (next == m_heirs.end())
    {
      return false;
    }
    decider = next->second.heir;
  }
  return false;
}

void StoreIndex::MoveHeads(HeldObject& _object, const Crypto::Hash256& _name, const Encoding::Change& _change,
                           const Encoding::WriteObject& _write) const noexcept
{
  if (!CountsForTheOrder(_object.creation, _change.signer.device, _change.place.number))
  {
    return;
  }
  for (const Crypto::Hash256& followed : _write.follows)
  {
    _object.heads.erase(followed);
  }
  _object.heads.insert(_name);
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
    MoveHeads(object, _part.name, change, *write);
    object.writes.push_back(_part.name);
  }
  else if (const auto* creation = std::get_if<Encoding::CreateObject>(&change.body))
  {
    m_objects.try_emplace(_part.name, HeldObject{.creation = *creation, .writes = {}, .heads = {_part.name}});
  }
  Hold(held.bytes.size());
  const HeldChange& taken = m_changes.try_emplace(_part.name, std::move(held)).first->second;
  if (m_marking != 0)
  {
    MarkChunksOf(taken);
  }
  TakeLink(change.signer.device,
           {.number = change.place.number, .kind = Encoding::LinkKind::Change, .item = _part.name, .previous = change.place.previous});
}

void StoreIndex::TakePart(CacheStarted& /*_part*/) noexcept
{
  m_isCacheStore = true;
}

void StoreIndex::TakePart(DroppedChunks& _part) noexcept
{
  for (const Crypto::Hash256& name : _part.names)
  {
    DropChunk(name);
  }
}

void StoreIndex::DropChunk(const Crypto::Hash256& _name) noexcept
{
  const auto found = m_items.find(std::pair(Encoding::ItemKind::Chunk, _name));
  m_chunkBytes -= found->second.itemBytes;
  m_itemBytes -= found->second.itemBytes;
  m_items.erase(found);
  LetGo(RoomForItem(Encoding::ItemKind::Chunk));
}

void StoreIndex::TakePart(NotedVersions& _part) noexcept
{
  const auto forget = [this](const auto& _noted)
  {
    const bool isEmpty = _noted.second == HeldVersionNotes{};
    if (isEmpty)
    {
      LetGo(VERSION_NOTES_BYTES);
    }
    return isEmpty;
  };
  // Another turn of the identity than the one noted: no count from before it stands. The notes beside it come after it.
  if (_part.identityTurn && _part.identityTurn != m_identityTurn)
  {
    m_identityTurn = _part.identityTurn;
    for (auto& [version, noted] : m_versionNotes)
    {
      noted.countBeganDay.reset();
      noted.notLongBy.reset(); // whoever said so may be suspended or removed by now
    }
    std::erase_if(m_versionNotes, forget);
  }
  for (const Encoding::VersionNote& note : _part.notes)
  {
    const auto [found, isNew] = m_versionNotes.try_emplace(note.version);
    if (isNew)
    {
      Hold(VERSION_NOTES_BYTES);
    }
    HeldVersionNotes& noted = found->second;
    switch (note.kind)
    {
    case Encoding::VersionNoteKind::BecameHead:
      // The first day stands: a version that becomes the head again was the head before.
      noted.headSinceDay = noted.headSinceDay.value_or(note.day);
      break;
    case Encoding::VersionNoteKind::CountBegan:
      noted.countBeganDay = note.day;
      break;
    case Encoding::VersionNoteKind::CountStopped:
      noted.countBeganDay.reset();
      break;
    case Encoding::VersionNoteKind::StoodLong:
      noted.hasStoodLong = true;
      break;
    case Encoding::VersionNoteKind::StoodLongByWord:
      noted.stoodLongBy.insert(note.device.value_or(Crypto::Hash256{}));
      break;
    case Encoding::VersionNoteKind::WithoutContent:
      noted.content = VersionContent::WithoutContent;
      break;
    case Encoding::VersionNoteKind::GivenUp:
      noted.content = VersionContent::GivenUp;
      break;
    case Encoding::VersionNoteKind::WordPutOut:
      noted.stoodLongBy.erase(note.device.value_or(Crypto::Hash256{}));
      break;
    case Encoding::VersionNoteKind::ContentIsHere:
      noted.content = VersionContent::Here;
      break;
    case Encoding::VersionNoteKind::NotLongByWord:
      noted.notLongBy = note.device;
      break;
    case Encoding::VersionNoteKind::WrittenHere:
      // It was the head from that day, too. The first day stands for both.
      noted.writtenDay = noted.writtenDay.value_or(note.day);
      noted.headSinceDay = noted.headSinceDay.value_or(note.day);
      break;
    }
    if (forget(*found))
    {
      m_versionNotes.erase(found);
    }
  }
  for (const Crypto::Hash256& name : _part.chunks)
  {
    DropChunk(name);
  }
}

void StoreIndex::TakePart(KeptChainSignatures& _part) noexcept
{
  for (const Crypto::Hash256& subject : _part.subjects)
  {
    // As a drop of the key event leaves it (TakePart(DroppedKeyEvents&)).
    if (IsLatestSigned(subject))
    {
      m_signedForTheChain.insert(subject);
    }
    else
    {
      DropSignatures(subject);
    }
  }
}

void StoreIndex::TakePart(Encoding::DayCountEntry& _part) noexcept
{
  m_dayCount = _part;
}

void StoreIndex::TakePart(ForgottenIntents& _part) noexcept
{
  m_forgottenThroughSeconds = std::max(m_forgottenThroughSeconds, _part.forgottenThroughSeconds);
  for (const Crypto::Hash256& intent : _part.intents)
  {
    if (const auto found = m_intents.find(intent); found != m_intents.end())
    {
      LetGo(found->second.reply.size());
      m_intents.erase(found);
    }
  }
  for (const Crypto::Hash256& name : _part.values)
  {
    if (const auto found = m_runtimeValues.find(name); found != m_runtimeValues.end())
    {
      LetGo(found->second.size());
      m_runtimeValues.erase(found);
    }
  }
}

void StoreIndex::MarkChunksOf(const HeldChange& _change) noexcept
{
  const HeldManifest* manifest = _change.manifest ? FindManifest(*_change.manifest) : nullptr;
  if (manifest != nullptr)
  {
    for (const Crypto::Hash256& chunk : manifest->chunks)
    {
      MarkWanted(chunk, m_marking);
    }
  }
}

void StoreIndex::MarkWanted(const Crypto::Hash256& _chunk, std::uint32_t _mark) noexcept
{
  HeldItem* item = Find(m_items, {Encoding::ItemKind::Chunk, _chunk});
  if (item != nullptr && item->wantedMark != WANTED_FOR_LIFE)
  {
    item->wantedMark = _mark;
  }
}

std::optional<Crypto::Hash256> StoreIndex::MarkNamedChunks(std::uint32_t _mark, const std::optional<Crypto::Hash256>& _after,
                                                           std::size_t _nameCountMax) noexcept
{
  m_marking = _mark;
  std::size_t nameCount = 0;
  for (auto change = _after ? m_changes.upper_bound(*_after) : m_changes.begin(); change != m_changes.end(); ++change)
  {
    MarkChunksOf(change->second);
    const HeldManifest* manifest = change->second.manifest ? FindManifest(*change->second.manifest) : nullptr;
    nameCount += 1 + (manifest == nullptr ? 0 : manifest->chunks.size());
    if (nameCount >= _nameCountMax)
    {
      return change->first;
    }
  }
  return std::nullopt;
}

void StoreIndex::CarryOver(const StoreIndex& _other) noexcept
{
  m_keyEventDropCount = _other.m_keyEventDropCount;
  m_marking = _other.m_marking;
}

namespace
{

/// The same as ==, which may throw for a variant that holds nothing: none here can come to that, and nothing throws.
[[nodiscard]] bool IsSameObject(const HeldObject& _one, const HeldObject& _two) noexcept
{
  const Encoding::CreateObject& one = _one.creation;
  const Encoding::CreateObject& two = _two.creation;
  const bool isSameMode =
    one.mode.index() == two.mode.index() && WithChoice(one.mode,
                                                       [&two](const auto& _mode)
                                                       {
                                                         const auto* other = std::get_if<std::remove_cvref_t<decltype(_mode)>>(&two.mode);
                                                         return other != nullptr && _mode == *other;
                                                       });
  return isSameMode && one.objectType == two.objectType && one.owningTask == two.owningTask && one.binding == two.binding &&
         _one.writes == _two.writes && _one.heads == _two.heads;
}

} // namespace

bool StoreIndex::HoldsTheSameAs(const StoreIndex& _other) const noexcept
{
  const auto sameItems = std::ranges::equal(m_items, _other.m_items, [](const auto& _one, const auto& _two)
                                            { return _one.first == _two.first && _one.second.itemBytes == _two.second.itemBytes; });
  return sameItems && HoldsTheSameBesideChunksAs(_other);
}

bool StoreIndex::HoldsTheSameBesideChunksAs(const StoreIndex& _other) const noexcept
{
  const auto isNoChunk = [](const auto& _item) { return _item.first.first != Encoding::ItemKind::Chunk; };
  const auto sameItems = std::ranges::equal(m_items | std::views::filter(isNoChunk), _other.m_items | std::views::filter(isNoChunk),
                                            [](const auto& _one, const auto& _two)
                                            { return _one.first == _two.first && _one.second.itemBytes == _two.second.itemBytes; });
  const auto sameObjects = std::ranges::equal(m_objects, _other.m_objects, [](const auto& _one, const auto& _two)
                                              { return _one.first == _two.first && IsSameObject(_one.second, _two.second); });
  return sameItems && m_manifests == _other.m_manifests && m_epochObjects == _other.m_epochObjects && m_epochs == _other.m_epochs &&
         m_grants == _other.m_grants && m_grantsBy == _other.m_grantsBy && sameObjects && m_changes == _other.m_changes &&
         m_chains == _other.m_chains && m_links == _other.m_links && m_signatures == _other.m_signatures &&
         m_keyEvents == _other.m_keyEvents && m_signedForTheChain == _other.m_signedForTheChain && m_credentials == _other.m_credentials &&
         m_names == _other.m_names && m_intents == _other.m_intents && m_brokerValues == _other.m_brokerValues &&
         m_runtimeValues == _other.m_runtimeValues && m_isCacheStore == _other.m_isCacheStore &&
         m_forgottenThroughSeconds == _other.m_forgottenThroughSeconds && m_dayCount == _other.m_dayCount &&
         m_versionNotes == _other.m_versionNotes && m_identityTurn == _other.m_identityTurn;
}

std::uint64_t StoreIndex::ItemBytes() const noexcept
{
  return m_itemBytes;
}

std::uint64_t StoreIndex::HeldBytes() const noexcept
{
  return m_heldBytes;
}

const HeldVersionNotes* StoreIndex::FindVersionNotes(const Crypto::Hash256& _version) const noexcept
{
  const auto found = m_versionNotes.find(_version);
  return found == m_versionNotes.end() ? nullptr : &found->second;
}

const std::map<Crypto::Hash256, HeldVersionNotes>& StoreIndex::VersionNotes() const noexcept
{
  return m_versionNotes;
}

const std::optional<Crypto::Hash256>& StoreIndex::IdentityTurn() const noexcept
{
  return m_identityTurn;
}

const std::map<Crypto::Hash256, HeldManifest>& StoreIndex::Manifests() const noexcept
{
  return m_manifests;
}

const std::optional<Encoding::DayCountEntry>& StoreIndex::DayCountKept() const noexcept
{
  return m_dayCount;
}

std::uint64_t StoreIndex::ForgottenThroughSeconds() const noexcept
{
  return m_forgottenThroughSeconds;
}

const std::map<Crypto::Hash256, HeldChange>& StoreIndex::Changes() const noexcept
{
  return m_changes;
}

const std::map<Crypto::Hash256, std::vector<std::uint8_t>>& StoreIndex::Signatures() const noexcept
{
  return m_signatures;
}

const std::set<Crypto::Hash256>& StoreIndex::SignaturesKeptForChains() const noexcept
{
  return m_signedForTheChain;
}

const std::map<Crypto::Hash256, Encoding::ServedIntent>& StoreIndex::Intents() const noexcept
{
  return m_intents;
}

std::vector<Encoding::DeviceHeir> StoreIndex::Heirs() const noexcept
{
  std::vector<Encoding::DeviceHeir> heirs;
  heirs.reserve(m_heirs.size());
  for (const auto& [device, heir] : m_heirs)
  {
    heirs.push_back(heir);
  }
  return heirs;
}

bool StoreIndex::IsCacheStore() const noexcept
{
  return m_isCacheStore;
}

std::uint64_t StoreIndex::ChunkBytes() const noexcept
{
  return m_chunkBytes;
}

void StoreIndex::TakePart(NewKeyEvent& _part) noexcept
{
  Hold(_part.event.bytes.size());
  m_names.insert(_part.event.name);
  m_signedForTheChain.erase(_part.event.subject);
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
  if (const auto* place = Find(m_links, _part.subject))
  {
    HeldChain& chain = m_chains[place->first];
    for (const Crypto::Hash256& group : _part.keyGroups)
    {
      Encoding::ItemLink& latest = chain.latestSigned[group];
      if (latest.number < place->second)
      {
        const Crypto::Hash256 before = std::exchange(latest, {place->second, _part.subject}).hash;
        if (m_signedForTheChain.contains(before) && !IsLatestSigned(before))
        {
          DropSignatures(before);
        }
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

void StoreIndex::TakePart(DroppedKeyEvents& _part) noexcept
{
  for (const HeldKeyEvent& event : m_keyEvents)
  {
    if (!_part.names.contains(event.name))
    {
      continue;
    }
    LetGo(event.bytes.size());
    m_names.erase(event.name);
    if (IsLatestSigned(event.subject))
    {
      m_signedForTheChain.insert(event.subject);
    }
    else
    {
      DropSignatures(event.subject);
    }
  }
  std::erase_if(m_keyEvents, [&_part](const HeldKeyEvent& _event) { return _part.names.contains(_event.name); });
  ++m_keyEventDropCount;
}

bool StoreIndex::IsLatestSigned(const Crypto::Hash256& _link) const noexcept
{
  const auto* place = Find(m_links, _link);
  const HeldChain* chain = place == nullptr ? nullptr : Find(m_chains, place->first);
  return chain != nullptr &&
         std::ranges::any_of(chain->latestSigned, [&_link](const auto& _signed) { return _signed.second.hash == _link; });
}

void StoreIndex::DropSignatures(const Crypto::Hash256& _subject) noexcept
{
  if (const auto held = m_signatures.find(_subject); held != m_signatures.end())
  {
    LetGo(held->second.size());
    m_signatures.erase(held);
  }
  m_signedForTheChain.erase(_subject);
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
  Hold(LINK_BYTES);
  m_links.try_emplace(LinkOf(_device, _entry), _device, _entry.number);

  for (;;)
  {
    const auto* next = Find(chain.entries, chain.end.number + 1);
    if (next == nullptr)
    {
      return;
    }
    const auto follower = std::ranges::find(*next, chain.end.hash, &Encoding::ChainEntry::previous);
    if (follower == next->end())
    {
      return;
    }
    chain.line.push_back(*follower);
    chain.end = {.number = follower->number, .hash = LinkOf(_device, *follower)};
  }
}

const HeldItem* StoreIndex::FindItem(Encoding::ItemKind _kind, const Crypto::Hash256& _name) const noexcept
{
  return Find(m_items, {_kind, _name});
}

std::vector<std::optional<std::uint64_t>> StoreIndex::LaterHeadDays(const HeldObject& _object) const
{
  std::vector<std::optional<std::uint64_t>> days(_object.writes.size());
  std::optional<std::uint64_t> earliest;
  for (std::size_t place = _object.writes.size(); place != 0; --place)
  {
    days[place - 1] = earliest;
    const HeldVersionNotes* noted = FindVersionNotes(_object.writes[place - 1]);
    if (noted != nullptr && noted->headSinceDay)
    {
      earliest = std::min(earliest.value_or(*noted->headSinceDay), *noted->headSinceDay);
    }
  }
  return days;
}

std::set<Crypto::Hash256> StoreIndex::StoodLongHere(const HeldObject& _object, std::uint64_t _periodDays) const
{
  std::set<Crypto::Hash256> stood;
  const std::vector<std::optional<std::uint64_t>> laterDays = LaterHeadDays(_object);
  for (std::size_t place = 0; place != _object.writes.size(); ++place)
  {
    // A later head that has no day yet gets today's at the next look.
    const std::optional<std::uint64_t> replaced = laterDays[place] || !m_dayCount ? laterDays[place] : std::optional(m_dayCount->dayCount);
    const HeldVersionNotes* noted = FindVersionNotes(_object.writes[place]);
    const std::optional<std::uint64_t> since = noted == nullptr ? std::nullopt : noted->headSinceDay;
    if (replaced && since && !_object.heads.contains(_object.writes[place]) && *replaced >= *since && *replaced - *since >= _periodDays)
    {
      stood.insert(_object.writes[place]);
    }
  }
  return stood;
}

bool StoreIndex::LacksContent(const Crypto::Hash256& _version) const noexcept
{
  const HeldVersionNotes* noted = FindVersionNotes(_version);
  if (noted == nullptr || noted->content == VersionContent::Here)
  {
    return false;
  }
  const HeldChange* change = FindChange(_version);
  const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : FindManifest(*change->manifest);
  return manifest == nullptr || !std::ranges::all_of(manifest->chunks, [this](const Crypto::Hash256& _chunk)
                                                     { return FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
}

bool StoreIndex::IsGivenUpChunk(const Crypto::Hash256& _chunk) const noexcept
{
  if (FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr)
  {
    return false;
  }
  return std::ranges::any_of(m_versionNotes,
                             [this, &_chunk](const auto& _noted)
                             {
                               const HeldChange* change =
                                 _noted.second.content == VersionContent::GivenUp ? FindChange(_noted.first) : nullptr;
                               const HeldManifest* manifest =
                                 change == nullptr || !change->manifest ? nullptr : FindManifest(*change->manifest);
                               return manifest != nullptr && std::ranges::binary_search(manifest->chunks, _chunk);
                             });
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

std::optional<Encoding::DeviceRole> StoreIndex::RoleOf(const Crypto::Hash256& _device) const noexcept
{
  const auto held = std::ranges::find(m_keyEvents, _device, &HeldKeyEvent::name);
  const auto event = held == m_keyEvents.end() ? std::unexpected(Encoding::EncodingFault::Truncated) : Encoding::ReadKeyEvent(held->bytes);
  const auto* added = event ? std::get_if<Encoding::AddDevice>(&event->body) : nullptr;
  return added == nullptr ? std::nullopt : std::optional(added->role);
}

const std::vector<HeldKeyEvent>& StoreIndex::KeyEvents() const noexcept
{
  return m_keyEvents;
}

std::uint64_t StoreIndex::KeyEventDropCount() const noexcept
{
  return m_keyEventDropCount;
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

bool StoreIndex::HoldsLink(const Crypto::Hash256& _link) const noexcept
{
  return m_links.contains(_link);
}

const std::pair<Crypto::Hash256, std::uint64_t>* StoreIndex::FindLink(const Crypto::Hash256& _link) const noexcept
{
  return Find(m_links, _link);
}

const std::map<Crypto::Hash256, HeldChain>& StoreIndex::Chains() const noexcept
{
  return m_chains;
}

const std::map<Crypto::Hash256, HeldObject>& StoreIndex::Objects() const noexcept
{
  return m_objects;
}

bool StoreIndex::HasRoomFor(std::uint64_t _bytes) const noexcept
{
  return _bytes <= m_heldBytesMax && m_heldBytes <= m_heldBytesMax - _bytes;
}

bool StoreIndex::HasRoomToReadAgain(std::uint64_t _bytes) const noexcept
{
  const std::uint64_t most = m_heldBytesMax + (m_heldBytesMax / 8);
  return _bytes <= most && m_heldBytes <= most - _bytes;
}

// What is counted is the bytes a commit brought. What the maps need beside them is not, and is in proportion to it,
// since each part of a commit has bytes of its own. Links and items are counted by themselves (LINK_BYTES, RoomForItem).
void StoreIndex::Hold(std::uint64_t _bytes) noexcept
{
  m_heldBytes += _bytes;
}

void StoreIndex::LetGo(std::uint64_t _bytes) noexcept
{
  m_heldBytes -= std::min(m_heldBytes, _bytes);
}

} // namespace Neuron::ObjectStoreCore
