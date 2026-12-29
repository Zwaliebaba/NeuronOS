// Tools/FixtureCore/VersionList.cpp
#include "pch.h"
#include "Tools/FixtureCore/VersionList.h"
#include "Crypto/HashKind.h"
#include "Encoding/Change.h"
#include "Encoding/StoreRecord.h"
#include "Tools/FixtureCore/HeldInstallation.h"

#include <algorithm>
#include <map>
#include <set>
#include <span>
#include <variant>

namespace Neuron::FixtureCore
{

namespace
{

/// What the records say, whatever order they stand in: a store that was written anew keeps its notes apart from the changes.
struct Seen
{
  std::set<Crypto::Hash256> objects;                                           // each version of which is the whole value
  std::map<Crypto::Hash256, std::pair<Crypto::Hash256, std::uint64_t>> writes; // by name, the object and the place
  std::set<Crypto::Hash256> givenUp;
  std::set<Crypto::Hash256> stoodLong;
  std::set<Crypto::Hash256> droppedChunks;
};

void LookAtNote(const Encoding::VersionNote& _note, Seen& _seen) noexcept
{
  if (_note.kind == Encoding::VersionNoteKind::GivenUp || _note.kind == Encoding::VersionNoteKind::WithoutContent)
  {
    _seen.givenUp.insert(_note.version);
  }
  else if (_note.kind == Encoding::VersionNoteKind::ContentIsHere)
  {
    _seen.givenUp.erase(_note.version);
  }
  else if (_note.kind == Encoding::VersionNoteKind::StoodLong || _note.kind == Encoding::VersionNoteKind::StoodLongByWord)
  {
    _seen.stoodLong.insert(_note.version);
  }
}

void Look(std::span<const std::uint8_t> _record, Seen& _seen) noexcept
{
  const auto record = Encoding::ReadStoreRecord(_record);
  const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
  if (commit == nullptr)
  {
    return;
  }
  for (const Encoding::StoreEntry& entry : commit->entries)
  {
    if (const auto* noted = std::get_if<Encoding::VersionNotesEntry>(&entry))
    {
      for (const Encoding::VersionNote& note : noted->notes)
      {
        LookAtNote(note, _seen);
      }
      _seen.droppedChunks.insert(noted->chunks.begin(), noted->chunks.end());
      continue;
    }
    const auto* held = std::get_if<Encoding::ChangeEntry>(&entry);
    const auto change = held != nullptr ? Encoding::ReadChange(held->change) : std::unexpected(Encoding::EncodingFault{});
    if (!change)
    {
      continue;
    }
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, held->change);
    if (const auto* created = std::get_if<Encoding::CreateObject>(&change->body); created != nullptr && created->isEachVersionWhole)
    {
      _seen.objects.insert(name);
    }
    else if (const auto* write = std::get_if<Encoding::WriteObject>(&change->body))
    {
      _seen.writes.emplace(name, std::pair(write->object, change->place.number));
    }
  }
}

} // namespace

std::expected<VersionList, FixtureFault> ReadVersionList(Platform::Port& _port, std::uint64_t _timeoutNanoseconds) noexcept
{
  Seen seen;
  const auto read = ReadRecords(_port, [&seen](std::span<const std::uint8_t> _record) { Look(_record, seen); }, _timeoutNanoseconds);
  if (!read)
  {
    return std::unexpected(read.error());
  }
  VersionList list{.versions = {}, .droppedChunkCount = seen.droppedChunks.size()};
  for (const auto& [name, write] : seen.writes)
  {
    if (seen.objects.contains(write.first))
    {
      list.versions.push_back(
        {.name = name, .number = write.second, .isGivenUp = seen.givenUp.contains(name), .hasStoodLong = seen.stoodLong.contains(name)});
    }
  }
  std::ranges::sort(list.versions, {}, &ListedVersion::number);
  return list;
}

} // namespace Neuron::FixtureCore
