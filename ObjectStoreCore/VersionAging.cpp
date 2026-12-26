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
  const bool isNoted = NoteHeads();
  m_isMoreToNote = !StopCounts() || !isNoted;
  PickQuestions();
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
  return Write(std::move(entry)) && isAllNoted;
}

bool VersionAging::Write(Encoding::VersionNotesEntry _entry) noexcept
{
  std::ranges::sort(_entry.notes, {}, [](const Encoding::VersionNote& _note) { return std::pair(_note.version, _note.kind); });
  Encoding::StoreCommit commit;
  commit.entries.emplace_back(std::move(_entry));
  // As this store's own, so that the judge holds each note against the day and the object.
  return m_storage.Commit(commit, {}, CommitOrigin::Own).has_value();
}

// ── The count of a version that was replaced ──

bool VersionAging::MayGrowOld(const HeldObject& _object, const Crypto::Hash256& _version) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  if (_object.heads.contains(_version))
  {
    return false;
  }
  const HeldVersionNotes* noted = index.FindVersionNotes(_version);
  if (noted != nullptr && (noted->content != VersionContent::Here || noted->hasStoodLong || !noted->stoodLongBy.empty()))
  {
    return false;
  }
  const HeldChange* change = index.FindChange(_version);
  return change != nullptr && change->manifest && index.FindManifest(*change->manifest) != nullptr;
}

bool VersionAging::IsSettled(const Crypto::Hash256& _name, const HeldObject& _object) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  if (!_object.creation.isEachVersionWhole || _object.heads.size() != 1 || *_object.heads.begin() == _name)
  {
    return false;
  }
  const HeldChange* head = index.FindChange(*_object.heads.begin());
  const HeldManifest* manifest = head == nullptr || !head->manifest ? nullptr : index.FindManifest(*head->manifest);
  return manifest != nullptr && std::ranges::all_of(manifest->chunks, [&index](const Crypto::Hash256& _chunk)
                                                    { return index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
}

std::optional<Crypto::Hash256> VersionAging::OldestThatMayGo(const HeldObject& _object) const noexcept
{
  const auto found = std::ranges::find_if(_object.writes, [&](const Crypto::Hash256& _write) { return MayGrowOld(_object, _write); });
  return found == _object.writes.end() ? std::nullopt : std::optional(*found);
}

bool VersionAging::StopCounts() noexcept
{
  const StoreIndex& index = m_storage.Index();
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  bool isAll = true;
  for (const auto& [name, object] : index.Objects())
  {
    if (!object.creation.isEachVersionWhole || IsSettled(name, object))
    {
      continue;
    }
    for (const Crypto::Hash256& write : object.writes)
    {
      const HeldVersionNotes* noted = index.FindVersionNotes(write);
      if (noted == nullptr || !noted->countBeganDay)
      {
        continue;
      }
      if (entry.notes.size() == Encoding::VERSION_NOTES_MAX)
      {
        isAll = false;
        break;
      }
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::CountStopped, .day = 0, .device = {}});
    }
  }
  return entry.notes.empty() || (Write(std::move(entry)) && isAll);
}

void VersionAging::PickQuestions() noexcept
{
  const auto& objects = m_storage.Index().Objects();
  m_toAsk.clear();
  // From behind the object whose turn was last, around once.
  auto next = objects.upper_bound(m_askedLast);
  for (std::size_t seen = 0; seen != objects.size() && m_toAsk.size() != AGING_ASKS_MAX; ++seen, ++next)
  {
    if (next == objects.end())
    {
      next = objects.begin();
    }
    const HeldObject& object = next->second;
    const bool isOneUncounted = IsSettled(next->first, object) &&
                                std::ranges::any_of(object.writes,
                                                    [&](const Crypto::Hash256& _write)
                                                    {
                                                      const HeldVersionNotes* noted = m_storage.Index().FindVersionNotes(_write);
                                                      return MayGrowOld(object, _write) && (noted == nullptr || !noted->countBeganDay);
                                                    });
    if (isOneUncounted)
    {
      m_toAsk.push_back(next->first);
    }
  }
  if (!m_toAsk.empty())
  {
    m_askedLast = m_toAsk.back();
    m_isMoreToNote = true; // the answers bring notes, and the objects behind these have their turn at the next look
  }
}

std::optional<Encoding::JudgeVersions> VersionAging::NextQuestion() noexcept
{
  const StoreIndex& index = m_storage.Index();
  while (!m_asked && !m_toAsk.empty())
  {
    const Crypto::Hash256 name = m_toAsk.front();
    m_toAsk.pop_front();
    const HeldObject* object = index.FindObject(name);
    const std::optional<Crypto::Hash256> oldest = object != nullptr && IsSettled(name, *object) ? OldestThatMayGo(*object) : std::nullopt;
    if (oldest)
    {
      m_asked = Asked{.question = {.object = name, .version = *oldest, .head = *object->heads.begin()}, .receipt = m_storage.Receipt()};
      return m_asked->question;
    }
  }
  return std::nullopt;
}

void VersionAging::TakeAnswer(const Encoding::VersionsJudged* _judged) noexcept
{
  const std::optional<Asked> asked = std::exchange(m_asked, std::nullopt);
  const StoreIndex& index = m_storage.Index();
  // What the store wrote since it asked may be what the broker would judge by: the answer is of no use (ADR-130).
  if (!asked || _judged == nullptr || asked->receipt != m_storage.Receipt() || !index.DayCountKept())
  {
    return;
  }
  const HeldObject* object = index.FindObject(asked->question.object);
  if (object == nullptr || _judged->verdict == Encoding::VersionsVerdict::NotYet)
  {
    return;
  }
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  const bool isTurnKept = _judged->identityTurn == index.IdentityTurn();
  if (!isTurnKept && _judged->identityTurn)
  {
    entry.identityTurn = _judged->identityTurn; // every count in the store begins again, before the notes beside it
  }
  // A turn that was noted and is named no more: nothing is known of what became of it, so nothing begins.
  const bool isYes = _judged->verdict == Encoding::VersionsVerdict::Admitted && (isTurnKept || _judged->identityTurn.has_value());
  const std::uint64_t today = index.DayCountKept()->dayCount;
  bool isFromAsked = false;
  for (const Crypto::Hash256& write : object->writes)
  {
    isFromAsked = isFromAsked || write == asked->question.version;
    if (entry.notes.size() == Encoding::VERSION_NOTES_MAX)
    {
      break; // the rest at a later look
    }
    const HeldVersionNotes* noted = index.FindVersionNotes(write);
    const bool isCounted = noted != nullptr && noted->countBeganDay && !entry.identityTurn;
    if (isYes && isFromAsked && !isCounted && MayGrowOld(*object, write))
    {
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::CountBegan, .day = today, .device = {}});
    }
    else if (!isYes && isCounted)
    {
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::CountStopped, .day = 0, .device = {}});
    }
  }
  if (!entry.notes.empty() || entry.identityTurn)
  {
    static_cast<void>(Write(std::move(entry))); // without room now, the question is asked again
  }
}

} // namespace Neuron::ObjectStoreCore
