// ObjectStoreCore/VersionAging.cpp
#include "pch.h"
#include "ObjectStoreCore/VersionAging.h"

#include "Encoding/StoreRecord.h"
#include "Ipc/Frame.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace Neuron::ObjectStoreCore
{

using Encoding::VersionNoteKind;

VersionAging::VersionAging(ObjectStorage& _storage, const HistoryRule& _rule) noexcept
  : m_storage(_storage),
    m_rule(_rule)
{
}

std::uint64_t VersionAging::NextLookNanoseconds() const noexcept
{
  const StoreIndex& index = m_storage.Index();
  if (!m_rule.isDroppingOn || index.IsCacheStore() || !index.DayCountKept())
  {
    return Ipc::NO_DEADLINE;
  }
  if (!m_isMoreToNote && m_lookedReceipt == m_storage.Receipt())
  {
    return Ipc::NO_DEADLINE;
  }
  return m_lookedReceipt ? m_lookedNanoseconds + AGING_LOOK_NANOSECONDS : 0;
}

void VersionAging::Advance(std::uint64_t _nowNanoseconds) noexcept
{
  if (NextLookNanoseconds() > _nowNanoseconds)
  {
    return;
  }
  m_lookedNanoseconds = _nowNanoseconds;
  m_isMoreToNote = !NoteHeads();
  m_lookedReceipt = m_storage.Receipt(); // after what the look wrote itself
}

std::optional<std::uint64_t> VersionAging::ReplacedOnDay(const HeldObject& _object, const Crypto::Hash256& _version) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  std::optional<std::uint64_t> day;
  bool isLater = false;
  for (const Crypto::Hash256& write : _object.writes)
  {
    if (write == _version)
    {
      isLater = true;
      continue;
    }
    const HeldVersionNotes* noted = isLater ? index.FindVersionNotes(write) : nullptr;
    if (noted != nullptr && noted->headSinceDay)
    {
      day = std::min(day.value_or(*noted->headSinceDay), *noted->headSinceDay);
    }
  }
  return day;
}

bool VersionAging::NoteHeads() noexcept
{
  const StoreIndex& index = m_storage.Index();
  const std::uint64_t today = index.DayCountKept()->dayCount;
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  bool isAllNoted = true;
  const auto note = [&entry, &isAllNoted](const Crypto::Hash256& _version, VersionNoteKind _kind, std::uint64_t _day)
  {
    if (entry.notes.size() == Encoding::VERSION_NOTES_MAX)
    {
      isAllNoted = false;
      return;
    }
    entry.notes.push_back({.version = _version, .kind = _kind, .day = _day, .device = {}});
  };
  for (const auto& [name, object] : index.Objects())
  {
    if (!object.creation.isEachVersionWhole || object.writes.empty())
    {
      continue;
    }
    bool isKnown = false; // whether this store has looked at the object before
    for (const Crypto::Hash256& write : object.writes)
    {
      const HeldVersionNotes* noted = index.FindVersionNotes(write);
      if (noted == nullptr || !noted->headSinceDay)
      {
        continue;
      }
      isKnown = true;
      // One that was the head and is none any more: it stays for good if it stood for the period.
      const std::optional<std::uint64_t> replaced =
        noted->hasStoodLong || object.heads.contains(write) ? std::nullopt : ReplacedOnDay(object, write);
      if (replaced && *replaced >= *noted->headSinceDay && *replaced - *noted->headSinceDay >= m_rule.periodDays)
      {
        note(write, VersionNoteKind::StoodLong, 0);
      }
    }
    const Crypto::Hash256& head = *object.heads.begin();
    const HeldVersionNotes* noted = object.heads.size() == 1 ? index.FindVersionNotes(head) : nullptr;
    if (object.heads.size() != 1 || head == name || (noted != nullptr && noted->headSinceDay))
    {
      continue; // two heads count for neither, and a creation is no version
    }
    note(head, VersionNoteKind::BecameHead, today);
    isAllNoted = isAllNoted && !isKnown; // whether the one it replaced stood long shows at the next look, by this day
    if (!isKnown && (noted == nullptr || !noted->hasStoodLong))
    {
      note(head, VersionNoteKind::StoodLong, 0); // nobody saw here how long it stood before
    }
  }
  if (entry.notes.empty())
  {
    return true;
  }
  std::ranges::sort(entry.notes, {}, [](const Encoding::VersionNote& _note) { return std::pair(_note.version, _note.kind); });
  Encoding::StoreCommit commit;
  commit.entries.emplace_back(std::move(entry));
  // As this store's own, so that the judge holds each note against the day and the object.
  return m_storage.Commit(commit, {}, CommitOrigin::Own).has_value() && isAllNoted;
}

} // namespace Neuron::ObjectStoreCore
