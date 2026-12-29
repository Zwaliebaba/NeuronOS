// ObjectStoreCore/VersionAging.cpp
#include "pch.h"
#include "ObjectStoreCore/VersionAging.h"

#include "Encoding/StoreRecord.h"
#include "Ipc/Frame.h"
#include "ObjectStoreCore/DeciderDays.h"
#include "ObjectStoreCore/StoreIndex.h"

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

namespace Neuron::ObjectStoreCore
{

using Encoding::VersionNoteKind;

VersionAging::VersionAging(ObjectStorage& _storage, ContentKeeping& _keeping, const HistoryRule& _rule) noexcept
  : m_storage(_storage),
    m_keeping(_keeping),
    m_rule(_rule)
{
}

std::uint64_t VersionAging::NextLookNanoseconds() const noexcept
{
  const StoreIndex& index = m_storage.Index();
  // A home device notes its heads' days and takes words whether its own dropping is on or off: its neighbours go by
  // what it says (ADR-130).
  if (index.IsCacheStore() || !index.DayCountKept())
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
  if (IsOfAnotherRole())
  {
    m_isMoreToNote = false;
    m_lookedReceipt = m_storage.Receipt();
    return;
  }
  NoteWrittenWaiting();
  const bool isNoted = NoteHeads();
  const bool isHeard = NoteWords();
  m_isMoreToNote = !isNoted || !isHeard;
  // A store that does not know its device, or lacks the event that added it, looks again once it has them: both come
  // before or with something it stores.
  if (m_rule.isDroppingOn && Role() == Encoding::DeviceRole::Home)
  {
    m_isMoreToNote = !StopCounts() || m_isMoreToNote;
    m_isMoreToNote = !NoteOwnWord() || m_isMoreToNote;
    PickQuestions();
    PickDeciderQuestions();
  }
  m_lookedReceipt = m_storage.Receipt(); // after what the look wrote itself
}

std::optional<Encoding::DeviceRole> VersionAging::Role() noexcept
{
  const std::optional<Crypto::Hash256>& self = m_storage.Self();
  if (!self)
  {
    return std::nullopt;
  }
  if (!m_role || m_role->first != *self)
  {
    const std::optional<Encoding::DeviceRole> role = m_storage.Index().RoleOf(*self);
    if (!role)
    {
      return std::nullopt;
    }
    m_role.emplace(*self, *role); // the event that added a device never changes
  }
  return m_role->second;
}

bool VersionAging::IsOfAnotherRole() noexcept
{
  const std::optional<Encoding::DeviceRole> role = Role();
  return m_storage.Index().IsCacheStore() || (role && *role != Encoding::DeviceRole::Home);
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
    // From the last write down, with the earliest day on which a later one became the head: one pass.
    std::optional<std::uint64_t> replaced;
    for (std::size_t place = object.writes.size(); place != 0; --place)
    {
      const Crypto::Hash256& write = object.writes[place - 1];
      const HeldVersionNotes* noted = index.FindVersionNotes(write);
      if (noted == nullptr || !noted->headSinceDay)
      {
        continue;
      }
      isKnown = true;
      // One that was the head and is none any more: it stays for good if it stood for the period.
      if (!noted->hasStoodLong && !object.heads.contains(write) && replaced && *replaced >= *noted->headSinceDay &&
          *replaced - *noted->headSinceDay >= m_rule.periodDays)
      {
        note(write, VersionNoteKind::StoodLong, 0);
      }
      replaced = std::min(replaced.value_or(*noted->headSinceDay), *noted->headSinceDay);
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

void VersionAging::NoteWritten(const std::vector<Crypto::Hash256>& _changes) noexcept
{
  const StoreIndex& index = m_storage.Index();
  if (IsOfAnotherRole() || !m_storage.Self())
  {
    return;
  }
  NoteWrittenWaiting();
  std::deque<Crypto::Hash256> written;
  for (const Crypto::Hash256& name : _changes)
  {
    const HeldChange* change = index.FindChange(name);
    const HeldObject* object = change == nullptr || change->device != m_storage.Self() ? nullptr : index.FindObject(change->object);
    if (object != nullptr && object->creation.isEachVersionWhole && object->heads.size() == 1 && object->heads.contains(name))
    {
      written.push_back(name);
    }
  }
  if (index.DayCountKept())
  {
    NoteDayWritten(written);
    return;
  }
  for (const Crypto::Hash256& name : written)
  {
    if (m_writtenWaiting.size() == Encoding::VERSION_NOTES_MAX)
    {
      m_writtenWaiting.pop_front(); // it has no day, and nothing is said of it
    }
    m_writtenWaiting.push_back(name);
  }
}

void VersionAging::NoteWrittenWaiting() noexcept
{
  const std::optional<Encoding::DayCountEntry>& kept = m_storage.Index().DayCountKept();
  if (!kept)
  {
    return;
  }
  const std::deque<Crypto::Hash256> waited = std::exchange(m_writtenWaiting, {});
  // Where a store kept its first count later than on its first day, how long they waited is not known, and a day that is
  // noted late makes a version look as if it stood shorter than it did.
  if (kept->dayCount <= AGING_FIRST_KEPT_DAY_MAX)
  {
    NoteDayWritten(waited);
  }
}

void VersionAging::NoteDayWritten(const std::deque<Crypto::Hash256>& _written) noexcept
{
  const StoreIndex& index = m_storage.Index();
  const std::optional<Encoding::DayCountEntry>& kept = index.DayCountKept();
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  for (const Crypto::Hash256& name : _written)
  {
    const HeldVersionNotes* noted = index.FindVersionNotes(name);
    if (kept && index.FindChange(name) != nullptr && (noted == nullptr || !noted->headSinceDay))
    {
      entry.notes.push_back({.version = name, .kind = VersionNoteKind::WrittenHere, .day = kept->dayCount, .device = {}});
    }
  }
  // Tried once. A store that has no room now does not note it on a later day, for the same reason: without a day
  // nothing is said of the version, and it stays.
  if (!entry.notes.empty())
  {
    static_cast<void>(Write(std::move(entry)));
  }
}

bool VersionAging::Write(Encoding::VersionNotesEntry _entry) noexcept
{
  std::ranges::sort(_entry.notes, {},
                    [](const Encoding::VersionNote& _note) { return std::tuple(_note.version, _note.kind, _note.device); });
  Encoding::StoreCommit commit;
  commit.entries.emplace_back(std::move(_entry));
  // As this store's own, so that the judge holds each note against the day and the object.
  return m_storage.Commit(commit, {}, CommitOrigin::Own).has_value();
}

// ── What other devices say stood long ──

void VersionAging::TakeWords(const Crypto::Hash256& _device, const std::vector<Crypto::Hash256>& _versions) noexcept
{
  if (_versions.empty() || IsOfAnotherRole())
  {
    return; // only a home device keeps versions for good
  }
  std::deque<Crypto::Hash256>& waiting = m_wordsWaiting[_device];
  for (const Crypto::Hash256& version : _versions)
  {
    if (std::ranges::contains(waiting, version))
    {
      continue;
    }
    if (waiting.size() == AGING_WORDS_WAITING_MAX)
    {
      waiting.pop_front();
    }
    waiting.push_back(version);
  }
  m_isMoreToNote = !NoteWords() || m_isMoreToNote;
}

bool VersionAging::NoteWords() noexcept
{
  const StoreIndex& index = m_storage.Index();
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  bool isAll = true;
  // What the entry settles: these leave the wait when it is written.
  std::vector<std::pair<Crypto::Hash256, Crypto::Hash256>> settled; // device, version
  for (const auto& [device, waiting] : m_wordsWaiting)
  {
    // By object, the versions of it that this device newly speaks of.
    std::map<Crypto::Hash256, std::set<Crypto::Hash256>> spoken;
    for (const Crypto::Hash256& version : waiting)
    {
      const HeldChange* change = index.FindChange(version);
      if (change == nullptr)
      {
        continue; // its change may still come
      }
      const HeldObject* object = index.FindObject(change->object);
      const HeldVersionNotes* noted = index.FindVersionNotes(version);
      const bool isOfInterest = object != nullptr && object->creation.isEachVersionWhole &&
                                std::ranges::contains(object->writes, version) &&
                                (noted == nullptr || (noted->content != VersionContent::GivenUp && !noted->stoodLongBy.contains(device)));
      if (isOfInterest)
      {
        spoken[change->object].insert(version);
      }
      else
      {
        settled.emplace_back(device, version);
      }
    }
    for (const auto& [name, versions] : spoken)
    {
      const HeldObject* object = index.FindObject(name);
      if (object == nullptr)
      {
        continue;
      }
      // Of this device's words for the object, those that stand and the new ones, the latest stand from now on.
      std::vector<Crypto::Hash256> words;
      for (const Crypto::Hash256& write : object->writes)
      {
        const HeldVersionNotes* noted = index.FindVersionNotes(write);
        if (versions.contains(write) || (noted != nullptr && noted->stoodLongBy.contains(device)))
        {
          words.push_back(write);
        }
      }
      const std::size_t putOutCount = words.size() > AGING_WORDS_MAX ? words.size() - AGING_WORDS_MAX : 0;
      if (entry.notes.size() + words.size() > Encoding::VERSION_NOTES_MAX)
      {
        isAll = false;
        continue;
      }
      for (std::size_t place = 0; place != words.size(); ++place)
      {
        const bool isNew = versions.contains(words[place]);
        if (isNew)
        {
          settled.emplace_back(device, words[place]);
        }
        if (isNew && place >= putOutCount)
        {
          entry.notes.push_back({.version = words[place], .kind = VersionNoteKind::StoodLongByWord, .day = 0, .device = device});
        }
        else if (!isNew && place < putOutCount)
        {
          entry.notes.push_back({.version = words[place], .kind = VersionNoteKind::WordPutOut, .day = 0, .device = device});
        }
      }
    }
  }
  if (!entry.notes.empty() && !Write(std::move(entry)))
  {
    return false; // without room now: they wait
  }
  for (const auto& [device, version] : settled)
  {
    const auto waiting = m_wordsWaiting.find(device);
    if (waiting != m_wordsWaiting.end())
    {
      std::erase(waiting->second, version);
      if (waiting->second.empty())
      {
        m_wordsWaiting.erase(waiting);
      }
    }
  }
  return isAll;
}

// ── The count of a version that was replaced ──

std::set<Crypto::Hash256> VersionAging::WordsWaiting() const
{
  std::set<Crypto::Hash256> words;
  for (const auto& [device, waiting] : m_wordsWaiting)
  {
    words.insert(waiting.begin(), waiting.end());
  }
  return words;
}

std::vector<bool> VersionAging::StayingForGood(const HeldObject& _object, const std::set<Crypto::Hash256>& _wordsWaiting) const
{
  const StoreIndex& index = m_storage.Index();
  const std::vector<std::optional<std::uint64_t>> laterDays = index.LaterHeadDays(_object);
  std::vector<bool> staying(_object.writes.size());
  for (std::size_t place = 0; place != _object.writes.size(); ++place)
  {
    const HeldVersionNotes* noted = index.FindVersionNotes(_object.writes[place]);
    // A version that was a head and whose successor has no day yet: how long it stood shows at the next look.
    const std::optional<std::uint64_t> since = noted == nullptr ? std::nullopt : noted->headSinceDay;
    const std::optional<std::uint64_t>& later = laterDays[place];
    const bool isStoodHere = since && (!later || (*later >= *since && *later - *since >= m_rule.periodDays));
    staying[place] = _wordsWaiting.contains(_object.writes[place]) ||
                     (noted != nullptr && (noted->hasStoodLong || !noted->stoodLongBy.empty() || isStoodHere));
  }
  return staying;
}

bool VersionAging::MayGrowOld(const HeldObject& _object, std::size_t _place, const std::vector<bool>& _staying) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  const Crypto::Hash256& version = _object.writes[_place];
  if (_staying[_place] || _object.heads.contains(version))
  {
    return false;
  }
  const HeldVersionNotes* noted = index.FindVersionNotes(version);
  if (noted != nullptr && noted->content != VersionContent::Here)
  {
    return false;
  }
  // One that names more chunks than a record gives up at once stays (ADR-130, Limits).
  const HeldChange* change = index.FindChange(version);
  const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
  return manifest != nullptr && manifest->chunks.size() <= Encoding::DROPPED_CHUNKS_MAX;
}

// ── What the device that decides an object says ──

std::optional<Crypto::Hash256> VersionAging::DeciderToAsk(const HeldObject& _object) const noexcept
{
  const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&_object.creation.mode);
  return decided == nullptr || m_storage.Self() == decided->device ? std::nullopt : std::optional(decided->device);
}

bool VersionAging::HasDeciderLetGo(const HeldObject& _object, const Crypto::Hash256& _version) const noexcept
{
  const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&_object.creation.mode);
  const HeldVersionNotes* noted = m_storage.Index().FindVersionNotes(_version);
  return decided != nullptr && noted != nullptr && noted->notLongBy == decided->device;
}

bool VersionAging::NoteOwnWord() noexcept
{
  const StoreIndex& index = m_storage.Index();
  const std::optional<Crypto::Hash256>& self = m_storage.Self();
  const std::set<Crypto::Hash256> wordsWaiting = WordsWaiting();
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  bool isAll = true;
  for (const auto& [name, object] : index.Objects())
  {
    const auto* decided = std::get_if<Encoding::DecidedByOneDevice>(&object.creation.mode);
    if (!self || decided == nullptr || decided->device != *self || !IsSettled(name, object))
    {
      continue;
    }
    // As of the versions that another device asks its decider about: those whose count has begun.
    const std::vector<bool> staying = StayingForGood(object, wordsWaiting);
    std::vector<Sync::Stood> stood; // worked out for the first one that it matters for
    for (std::size_t place = 0; place != object.writes.size(); ++place)
    {
      const Crypto::Hash256& write = object.writes[place];
      const HeldVersionNotes* noted = index.FindVersionNotes(write);
      if (noted == nullptr || !noted->countBeganDay || !MayGrowOld(object, place, staying) || HasDeciderLetGo(object, write))
      {
        continue;
      }
      if (stood.empty())
      {
        stood = StoodOnDecider(index, object, *self, m_rule.periodDays);
      }
      if (stood[place] != Sync::Stood::NotLong)
      {
        continue;
      }
      if (entry.notes.size() == Encoding::VERSION_NOTES_MAX)
      {
        isAll = false;
        break;
      }
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::NotLongByWord, .day = 0, .device = self});
    }
  }
  return entry.notes.empty() || (Write(std::move(entry)) && isAll);
}

std::vector<Crypto::Hash256> VersionAging::VersionsForDecider(const Crypto::Hash256& _name, const HeldObject& _object) const
{
  std::vector<Crypto::Hash256> versions;
  if (!DeciderToAsk(_object) || !IsSettled(_name, _object))
  {
    return versions;
  }
  const std::optional<Encoding::DayCountEntry>& kept = m_storage.Index().DayCountKept();
  const std::uint64_t today = kept ? kept->dayCount : 0;
  const auto asked = m_deciderAsked.find(_name);
  const std::vector<bool> staying = StayingForGood(_object, WordsWaiting());
  // From behind the last one it answered for. Where none is left there, from the first again once the days passed.
  const auto through = asked == m_deciderAsked.end() ? _object.writes.end() : std::ranges::find(_object.writes, asked->second.through);
  const bool isAgain =
    asked == m_deciderAsked.end() || today < asked->second.beganDay || today - asked->second.beganDay >= AGING_DECIDER_AGAIN_DAYS;
  for (const bool isBehind : {true, false})
  {
    const std::size_t from =
      isBehind && through != _object.writes.end() ? static_cast<std::size_t>(through - _object.writes.begin()) + 1 : 0;
    if (!isBehind && (!isAgain || !versions.empty()))
    {
      break;
    }
    for (std::size_t place = from; place < _object.writes.size() && versions.size() != Sync::ASKED_VERSIONS_MAX; ++place)
    {
      // One whose count has begun: before the broker's first yes nothing of it goes, whatever the decider says.
      const HeldVersionNotes* noted = m_storage.Index().FindVersionNotes(_object.writes[place]);
      if (noted != nullptr && noted->countBeganDay && MayGrowOld(_object, place, staying) &&
          !HasDeciderLetGo(_object, _object.writes[place]))
      {
        versions.push_back(_object.writes[place]);
      }
    }
    if (through == _object.writes.end())
    {
      break; // it was the whole object already
    }
  }
  return versions;
}

void VersionAging::PickDeciderQuestions() noexcept
{
  const auto& objects = m_storage.Index().Objects();
  m_deciderToAsk.clear();
  std::erase_if(m_deciderAsked, [&objects](const auto& _asked) noexcept { return !objects.contains(_asked.first); });
  auto next = objects.upper_bound(m_deciderPickedLast);
  for (std::size_t seen = 0; seen != objects.size() && m_deciderToAsk.size() != AGING_ASKS_MAX; ++seen, ++next)
  {
    if (next == objects.end())
    {
      next = objects.begin();
    }
    if (next->second.creation.isEachVersionWhole && !VersionsForDecider(next->first, next->second).empty())
    {
      m_deciderToAsk.push_back(next->first);
    }
  }
  if (!m_deciderToAsk.empty())
  {
    m_deciderPickedLast = m_deciderToAsk.back();
  }
}

std::optional<DeciderQuestion> VersionAging::NextDeciderQuestion(const Crypto::Hash256& _device) noexcept
{
  const StoreIndex& index = m_storage.Index();
  for (auto name = m_deciderToAsk.begin(); name != m_deciderToAsk.end(); ++name)
  {
    const HeldObject* object = index.FindObject(*name);
    if (object == nullptr || DeciderToAsk(*object) != _device)
    {
      continue;
    }
    DeciderQuestion question{.device = _device, .request = {.object = *name, .versions = VersionsForDecider(*name, *object)}};
    m_deciderToAsk.erase(name);
    if (question.request.versions.empty())
    {
      return std::nullopt;
    }
    std::ranges::sort(question.request.versions);
    return question;
  }
  return std::nullopt;
}

void VersionAging::TakeDeciderAnswer(const DeciderQuestion& _question, const Sync::StoodAnswered& _answered) noexcept
{
  const StoreIndex& index = m_storage.Index();
  const HeldObject* object = index.FindObject(_question.request.object);
  const std::optional<Encoding::DayCountEntry>& kept = index.DayCountKept();
  // Only the decider's own answer, whole: one for each version asked about.
  if (object == nullptr || !kept || index.IsCacheStore() || DeciderToAsk(*object) != _question.device ||
      _answered.answers.size() != _question.request.versions.size())
  {
    return;
  }
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  std::size_t lastPlace = 0;
  std::size_t firstPlace = object->writes.size();
  for (std::size_t place = 0; place != object->writes.size(); ++place)
  {
    const Crypto::Hash256& write = object->writes[place];
    const auto asked = std::ranges::lower_bound(_question.request.versions, write);
    if (asked == _question.request.versions.end() || *asked != write)
    {
      continue;
    }
    firstPlace = std::min(firstPlace, place);
    lastPlace = place;
    const Sync::Stood answer = _answered.answers[static_cast<std::size_t>(asked - _question.request.versions.begin())];
    if (answer == Sync::Stood::NotLong && !object->heads.contains(write) && !HasDeciderLetGo(*object, write))
    {
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::NotLongByWord, .day = 0, .device = _question.device});
    }
  }
  if (firstPlace == object->writes.size() || (!entry.notes.empty() && !Write(std::move(entry))))
  {
    return; // none of them is here any more, or the store had no room: asked again
  }
  // How far it has answered. A question that began before the last one's end began a new pass over the versions.
  const auto asked = m_deciderAsked.find(_question.request.object);
  const auto through = asked == m_deciderAsked.end() ? object->writes.end() : std::ranges::find(object->writes, asked->second.through);
  const bool isNewPass = through == object->writes.end() || firstPlace <= static_cast<std::size_t>(through - object->writes.begin());
  m_deciderAsked[_question.request.object] = {.through = object->writes[lastPlace],
                                              .beganDay = isNewPass ? kept->dayCount : asked->second.beganDay};
  m_isMoreToNote = true; // what may go now, and the versions behind these, at the next look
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
  const std::vector<bool> staying = StayingForGood(_object, WordsWaiting());
  for (std::size_t place = 0; place != _object.writes.size(); ++place)
  {
    if (MayGrowOld(_object, place, staying))
    {
      return _object.writes[place];
    }
  }
  return std::nullopt;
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
  const std::set<Crypto::Hash256> wordsWaiting = WordsWaiting();
  m_toAsk.clear();
  m_askedAgain.clear();
  // No more days are kept than there are objects.
  std::erase_if(m_answeredDay, [&objects](const auto& _answered) noexcept { return !objects.contains(_answered.first); });
  // From behind the object whose turn was last, around once.
  auto next = objects.upper_bound(m_askedLast);
  for (std::size_t seen = 0; seen != objects.size() && m_toAsk.size() != AGING_ASKS_MAX; ++seen, ++next)
  {
    if (next == objects.end())
    {
      next = objects.begin();
    }
    const HeldObject& object = next->second;
    const std::optional<Encoding::DayCountEntry>& kept = m_storage.Index().DayCountKept();
    const std::uint64_t today = kept ? kept->dayCount : 0;
    // One that has no count yet, or one whose count has run. And one with a count that the broker gave no verdict on
    // for AGING_ASK_AGAIN_DAYS, or in this life: what the broker judges a version by is not only what gives the log
    // another name, so a count is not left alone for its whole length.
    const auto answered = m_answeredDay.find(next->first);
    const bool isAskedAgain =
      answered == m_answeredDay.end() || today < answered->second || today - answered->second >= AGING_ASK_AGAIN_DAYS;
    bool isOneToAskFor = false;
    const std::vector<bool> staying = IsSettled(next->first, object) ? StayingForGood(object, wordsWaiting) : std::vector<bool>{};
    for (std::size_t place = 0; place != staying.size() && !isOneToAskFor; ++place)
    {
      const HeldVersionNotes* noted = m_storage.Index().FindVersionNotes(object.writes[place]);
      isOneToAskFor = MayGrowOld(object, place, staying) &&
                      (noted == nullptr || !noted->countBeganDay || isAskedAgain || IsDue(object, place, staying, today));
    }
    if (isOneToAskFor)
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

bool VersionAging::IsDue(const HeldObject& _object, std::size_t _place, const std::vector<bool>& _staying,
                         std::uint64_t _today) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  const Crypto::Hash256& version = _object.writes[_place];
  const HeldVersionNotes* noted = index.FindVersionNotes(version);
  if (noted == nullptr || !noted->countBeganDay || _today < *noted->countBeganDay || _today - *noted->countBeganDay < m_rule.periodDays ||
      !MayGrowOld(_object, _place, _staying) || !HasDeciderLetGo(_object, version))
  {
    return false;
  }
  // None of its chunks was stored again in this life: somebody may be about to name one. One that the head names does
  // not matter for that, since it stays whatever becomes of this version (GiveUp, and the judge). Large content of one
  // length shares the chunk that says how it is laid out, and each new version stores that one again.
  const HeldChange* head = _object.heads.size() != 1 ? nullptr : index.FindChange(*_object.heads.begin());
  const HeldManifest* kept = head == nullptr || !head->manifest ? nullptr : index.FindManifest(*head->manifest);
  const HeldChange* change = index.FindChange(version);
  const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : index.FindManifest(*change->manifest);
  return manifest != nullptr && std::ranges::none_of(manifest->chunks,
                                                     [&index, kept](const Crypto::Hash256& _chunk)
                                                     {
                                                       const HeldItem* item = index.FindItem(Encoding::ItemKind::Chunk, _chunk);
                                                       return item != nullptr && item->wantedMark == WANTED_FOR_LIFE &&
                                                              (kept == nullptr || !std::ranges::contains(kept->chunks, _chunk));
                                                     });
}

void VersionAging::GiveUp(const Crypto::Hash256& _name, const HeldObject& _object, const std::vector<Crypto::Hash256>& _due,
                          std::uint64_t _nowNanoseconds, Encoding::VersionNotesEntry& _entry) noexcept
{
  const StoreIndex& index = m_storage.Index();
  const Crypto::Hash256& head = *_object.heads.begin();
  if (_due.empty() || m_storage.IsRewriting() || m_keeping.WasUsedLately(_name, _nowNanoseconds))
  {
    return; // at a later look, with a new answer
  }
  if (!m_keeping.IsReadBackWhole(head))
  {
    m_keeping.WantReadBack(head);
    return;
  }
  // A chunk goes only if no manifest names it but those of versions that are given up, before or now.
  std::set<Crypto::Hash256> manifestsGivenUp;
  std::set<Crypto::Hash256> chunks;
  const auto manifestOf = [&index](const Crypto::Hash256& _version) -> std::optional<Crypto::Hash256>
  {
    const HeldChange* change = index.FindChange(_version);
    return change == nullptr ? std::nullopt : change->manifest;
  };
  for (const auto& [version, noted] : index.VersionNotes())
  {
    if (const auto manifest = manifestOf(version); manifest && noted.content == VersionContent::GivenUp)
    {
      manifestsGivenUp.insert(*manifest);
    }
  }
  // As many of the due versions, oldest first, as one record has room for the chunks of. Each alone has room, or it
  // would not be due. The rest go at a later look.
  std::size_t goingCount = 0;
  for (const Crypto::Hash256& version : _due)
  {
    const Crypto::Hash256 name = manifestOf(version).value_or(Crypto::Hash256{});
    const HeldManifest* manifest = index.FindManifest(name);
    std::vector<Crypto::Hash256> added;
    for (std::size_t place = 0; manifest != nullptr && place != manifest->chunks.size(); ++place)
    {
      if (index.FindItem(Encoding::ItemKind::Chunk, manifest->chunks[place]) != nullptr && chunks.insert(manifest->chunks[place]).second)
      {
        added.push_back(manifest->chunks[place]);
      }
    }
    if (chunks.size() > Encoding::DROPPED_CHUNKS_MAX)
    {
      for (const Crypto::Hash256& chunk : added)
      {
        chunks.erase(chunk);
      }
      break;
    }
    ++goingCount;
    if (manifest != nullptr)
    {
      manifestsGivenUp.insert(name);
    }
  }
  for (const auto& [name, manifest] : index.Manifests())
  {
    if (manifestsGivenUp.contains(name))
    {
      continue;
    }
    for (const Crypto::Hash256& chunk : manifest.chunks)
    {
      chunks.erase(chunk);
    }
  }
  for (const Crypto::Hash256& version : std::span(_due).first(goingCount))
  {
    _entry.notes.push_back({.version = version, .kind = VersionNoteKind::GivenUp, .day = 0, .device = {}});
  }
  _entry.chunks.assign(chunks.begin(), chunks.end());
}

void VersionAging::NoteValue(const Crypto::Hash256& _object, const Crypto::Hash256& _value) noexcept
{
  const StoreIndex& index = m_storage.Index();
  const HeldObject* object = index.FindObject(_object);
  if (object == nullptr || !object->creation.isEachVersionWhole)
  {
    return;
  }
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  bool isFromValue = false;
  for (const Crypto::Hash256& write : object->writes)
  {
    isFromValue = isFromValue || write == _value;
    const HeldVersionNotes* noted = isFromValue ? index.FindVersionNotes(write) : nullptr;
    if (noted != nullptr && noted->content == VersionContent::GivenUp && entry.notes.size() != Encoding::VERSION_NOTES_MAX)
    {
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::WithoutContent, .day = 0, .device = {}});
    }
  }
  if (!entry.notes.empty())
  {
    static_cast<void>(Write(std::move(entry))); // without room now, at the next answer that names the value
  }
}

void VersionAging::TakeAnswer(const Encoding::VersionsJudged* _judged, std::uint64_t _nowNanoseconds) noexcept
{
  const std::optional<Asked> asked = std::exchange(m_asked, std::nullopt);
  const StoreIndex& index = m_storage.Index();
  // What the store wrote since it asked may be what the broker would judge by: the answer is of no use (ADR-130).
  if (!asked || _judged == nullptr || !index.DayCountKept())
  {
    return;
  }
  if (asked->receipt != m_storage.Receipt())
  {
    // Asked again at once, a single time. The question itself has the broker keep its time floor where nothing else woke
    // it for a minute, and that is a write before the answer: on a quiet device each look would go the same way.
    if (m_askedAgain.insert(asked->question.object).second)
    {
      m_toAsk.push_front(asked->question.object);
    }
    return;
  }
  const HeldObject* object = index.FindObject(asked->question.object);
  if (object == nullptr)
  {
    return;
  }
  if (_judged->value)
  {
    NoteValue(asked->question.object, *_judged->value);
  }
  if (_judged->verdict == Encoding::VersionsVerdict::NotYet || asked->receipt != m_storage.Receipt())
  {
    return; // also where what was given up is asked for again: the rest waits for the next answer
  }
  Encoding::VersionNotesEntry entry{.notes = {}, .chunks = {}, .identityTurn = {}};
  const bool isTurnKept = _judged->identityTurn == index.IdentityTurn();
  if (!isTurnKept && _judged->identityTurn)
  {
    entry.identityTurn = _judged->identityTurn; // every count in the store begins again, before the notes beside it
  }
  // A yes names the turn it was given in. Without one nothing is known of what the identity went through, so
  // nothing begins and nothing goes.
  const bool isYes = _judged->verdict == Encoding::VersionsVerdict::Admitted && _judged->identityTurn.has_value();
  const std::uint64_t today = index.DayCountKept()->dayCount;
  m_answeredDay[asked->question.object] = today; // a yes or a no, on the store as it is
  bool isFromAsked = false;
  std::vector<Crypto::Hash256> due;
  const std::vector<bool> staying = StayingForGood(*object, WordsWaiting());
  for (std::size_t place = 0; place != object->writes.size(); ++place)
  {
    const Crypto::Hash256& write = object->writes[place];
    isFromAsked = isFromAsked || write == asked->question.version;
    if (entry.notes.size() + due.size() >= Encoding::VERSION_NOTES_MAX)
    {
      break; // the rest at a later look
    }
    if (isYes && isFromAsked && !entry.identityTurn && IsDue(*object, place, staying, today))
    {
      due.push_back(write);
      continue;
    }
    const HeldVersionNotes* noted = index.FindVersionNotes(write);
    const bool isCounted = noted != nullptr && noted->countBeganDay && !entry.identityTurn;
    if (isYes && isFromAsked && !isCounted && MayGrowOld(*object, place, staying))
    {
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::CountBegan, .day = today, .device = {}});
    }
    else if (!isYes && isCounted)
    {
      entry.notes.push_back({.version = write, .kind = VersionNoteKind::CountStopped, .day = 0, .device = {}});
    }
  }
  GiveUp(asked->question.object, *object, due, _nowNanoseconds, entry);
  if (!entry.notes.empty() || entry.identityTurn)
  {
    static_cast<void>(Write(std::move(entry))); // without room now, the question is asked again
  }
}

} // namespace Neuron::ObjectStoreCore
