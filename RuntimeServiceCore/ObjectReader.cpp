// RuntimeServiceCore/ObjectReader.cpp
#include "pch.h"
#include "RuntimeServiceCore/ObjectReader.h"

#include "Crypto/HashKind.h"
#include "Encoding/ServiceAnswer.h"
#include "Ipc/Frame.h"
#include "PCode/Outcome.h"
#include "RuntimeServiceCore/TaskPinning.h"

#include <algorithm>
#include <limits>
#include <span>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

constexpr std::uint64_t RETRY_NANOSECONDS = 5'000'000'000;
constexpr std::size_t JUDGED_AT_ONCE_MAX = 256;
constexpr std::uint32_t CONTENT_VERSION = 1; // of a merge object's content (Merge)

/// The results of one kind in an answer whose effect is done.
template <class Results, class Answer> [[nodiscard]] Results* DoneIn(std::optional<Answer>& _answer) noexcept
{
  return _answer && _answer->outcome == PCode::Outcome::Done && _answer->results ? std::get_if<Results>(&*_answer->results) : nullptr;
}

[[nodiscard]] bool CountsNow(Encoding::ChangeVerdict _verdict) noexcept
{
  return _verdict == Encoding::ChangeVerdict::Admitted || _verdict == Encoding::ChangeVerdict::Held;
}

} // namespace

ObjectReader::ObjectReader(CallBook& _calls, std::function<void(const Crypto::Hash256&)> _onChange) noexcept
  : m_calls(_calls),
    m_onChange(std::move(_onChange))
{
}

ObjectReader::Entry* ObjectReader::Find(const Crypto::Hash256& _object) noexcept
{
  const auto found = m_entries.find(_object);
  return found == m_entries.end() ? nullptr : &found->second;
}

void ObjectReader::Open(const Crypto::Hash256& _object, ReadContent _content) noexcept
{
  Entry& entry = m_entries[_object];
  if (_content == ReadContent::Yes && entry.content == ReadContent::No)
  {
    entry.content = ReadContent::Yes;
    entry.isNew = true;
  }
  Pump(_object);
}

void ObjectReader::KeepOnly(const std::set<Crypto::Hash256>& _objects) noexcept
{
  std::erase_if(m_entries, [&_objects](const auto& _entry) { return !_objects.contains(_entry.first) && _entry.second.writes.empty(); });
}

bool ObjectReader::IsOpen(const Crypto::Hash256& _object) const noexcept
{
  return m_entries.contains(_object);
}

const ReadObjectState* ObjectReader::StateOf(const Crypto::Hash256& _object) const noexcept
{
  const auto found = m_entries.find(_object);
  return found == m_entries.end() ? nullptr : &found->second.state;
}

const WorkspaceCore::MergeDocument* ObjectReader::DocumentOf(const Crypto::Hash256& _object) const noexcept
{
  const auto found = m_entries.find(_object);
  return found == m_entries.end() || !found->second.document ? nullptr : &*found->second.document;
}

void ObjectReader::OnObjectChanged(const Crypto::Hash256& _object) noexcept
{
  Entry* entry = Find(_object);
  if (entry == nullptr)
  {
    return;
  }
  entry->isAtEnd = false;
  entry->retryAtNanoseconds = 0;
  for (HeldChange& change : entry->changes)
  {
    change.isMissing = false;
  }
  Pump(_object);
}

void ObjectReader::OnViewChanged() noexcept
{
  std::vector<Crypto::Hash256> objects;
  for (auto& [object, entry] : m_entries)
  {
    entry.isCreationJudged = false;
    entry.judged = 0;
    objects.push_back(object);
  }
  for (const Crypto::Hash256& object : objects)
  {
    Pump(object);
  }
}

bool ObjectReader::AskAgainForKeys(Entry& _entry) noexcept
{
  _entry.keysAtNanoseconds = 0;
  bool hadNone = false;
  for (HeldChange& change : _entry.changes)
  {
    if (std::exchange(change.hasNoKey, false))
    {
      change.isUnreadable = false;
      hadNone = true;
    }
  }
  _entry.isNew = _entry.isNew || hadNone;
  return hadNone;
}

void ObjectReader::OnKeysFound() noexcept
{
  std::vector<Crypto::Hash256> objects;
  for (auto& [object, entry] : m_entries)
  {
    entry.keysWaitedNanoseconds = 0;
    if (AskAgainForKeys(entry))
    {
      objects.push_back(object);
    }
  }
  for (const Crypto::Hash256& object : objects)
  {
    Pump(object);
  }
}

void ObjectReader::OnDeviceHeard() noexcept
{
  for (auto& [object, entry] : m_entries)
  {
    if (entry.keysAtNanoseconds != 0)
    {
      entry.keysAtNanoseconds = entry.keysAtNanoseconds - entry.keysWaitedNanoseconds + KEY_ASK_NANOSECONDS_MIN;
      entry.keysWaitedNanoseconds = KEY_ASK_NANOSECONDS_MIN;
    }
  }
}

void ObjectReader::GiveUpEpoch(Entry& _entry, const Crypto::Hash256& _epoch) noexcept
{
  for (HeldChange& change : _entry.changes)
  {
    if (!change.isUnreadable && change.readChunks < change.chunks.size() && change.chunks[change.readChunks].epoch == _epoch)
    {
      change.isUnreadable = true;
      change.hasNoKey = true;
    }
  }
  _entry.isNew = true;
  WaitForKeys(_entry);
}

void ObjectReader::WaitForKeys(Entry& _entry) noexcept
{
  if (_entry.keysAtNanoseconds == 0 && _entry.epochsToAsk.empty())
  {
    _entry.keysWaitedNanoseconds = std::clamp(2 * _entry.keysWaitedNanoseconds, KEY_ASK_NANOSECONDS_MIN, KEY_ASK_NANOSECONDS_MAX);
    _entry.keysAtNanoseconds = m_calls.Now().monotonicNanoseconds + _entry.keysWaitedNanoseconds;
  }
}

void ObjectReader::AskForEpochs(const Crypto::Hash256& _object) noexcept
{
  m_calls.AskBroker(Encoding::FindEpoch{.object = _object, .epoch = Find(_object)->epochsToAsk.front()},
                    [this, _object](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                    {
                      Entry* entry = Find(_object);
                      if (entry == nullptr || entry->epochsToAsk.empty())
                      {
                        return; // dropped meanwhile
                      }
                      const Crypto::Hash256 epoch = entry->epochsToAsk.front();
                      entry->epochsToAsk.erase(entry->epochsToAsk.begin());
                      const auto* found = DoneIn<Encoding::EpochFound>(_answer);
                      const bool isFound = found != nullptr && found->epoch == epoch;
                      if (isFound)
                      {
                        m_keys.Keep(found->epoch, found->key);
                      }
                      bool isLacking = false;
                      for (HeldChange& change : entry->changes)
                      {
                        if (isFound && change.hasNoKey && change.chunks[change.readChunks].epoch == epoch)
                        {
                          change.hasNoKey = false;
                          change.isUnreadable = false;
                          entry->isNew = true;
                        }
                        isLacking = isLacking || change.hasNoKey;
                      }
                      if (!entry->epochsToAsk.empty())
                      {
                        AskForEpochs(_object);
                      }
                      else if (isLacking)
                      {
                        WaitForKeys(*entry);
                      }
                      Pump(_object);
                    });
}

void ObjectReader::OnTime() noexcept
{
  const std::uint64_t now = m_calls.Now().monotonicNanoseconds;
  std::vector<Crypto::Hash256> due;
  std::vector<Crypto::Hash256> lacking;
  for (auto& [object, entry] : m_entries)
  {
    const bool isRetried = entry.retryAtNanoseconds != 0 && entry.retryAtNanoseconds <= now;
    if (isRetried)
    {
      entry.retryAtNanoseconds = 0;
    }
    if (isRetried)
    {
      due.push_back(object);
    }
    if (entry.keysAtNanoseconds != 0 && entry.keysAtNanoseconds <= now)
    {
      entry.keysAtNanoseconds = 0;
      for (const HeldChange& change : entry.changes)
      {
        if (change.hasNoKey && std::ranges::find(entry.epochsToAsk, change.chunks[change.readChunks].epoch) == entry.epochsToAsk.end())
        {
          entry.epochsToAsk.push_back(change.chunks[change.readChunks].epoch);
        }
      }
      if (!entry.epochsToAsk.empty())
      {
        lacking.push_back(object);
      }
    }
  }
  for (const Crypto::Hash256& object : lacking)
  {
    AskForEpochs(object);
  }
  for (const Crypto::Hash256& object : due)
  {
    Pump(object);
  }
}

std::uint64_t ObjectReader::NextDeadlineNanoseconds() const noexcept
{
  std::uint64_t next = Ipc::NO_DEADLINE;
  for (const auto& [object, entry] : m_entries)
  {
    next = entry.retryAtNanoseconds == 0 ? next : std::min(next, entry.retryAtNanoseconds);
    next = entry.keysAtNanoseconds == 0 ? next : std::min(next, entry.keysAtNanoseconds);
  }
  return next;
}

/// The next thing to do for an object, one at a time.
void ObjectReader::Pump(const Crypto::Hash256& _object) noexcept
{
  Entry* entry = Find(_object);
  if (entry == nullptr || entry->isBusy || entry->retryAtNanoseconds != 0)
  {
    return;
  }
  if (!entry->state.creation)
  {
    ReadCreation(_object);
    return;
  }
  if (!entry->isCreationJudged || entry->judged < entry->changes.size())
  {
    Judge(_object, *entry);
    return;
  }
  if (entry->content == ReadContent::Yes)
  {
    const auto next = std::ranges::find_if(
      entry->changes, [](const HeldChange& _change)
      { return CountsNow(_change.verdict) && !_change.isUnreadable && !_change.isMissing && _change.readChunks < _change.chunks.size(); });
    if (next != entry->changes.end())
    {
      ReadChunk(_object, *entry, static_cast<std::size_t>(next - entry->changes.begin()));
      return;
    }
  }
  if (!entry->isAtEnd)
  {
    ReadMore(_object, *entry);
    return;
  }
  const bool isFirst = !entry->state.isRead;
  if (entry->isNew || isFirst)
  {
    Build(_object, *entry);
    m_onChange(_object);
    // Whoever heard of it may have dropped it, or asked for something to be written.
    entry = Find(_object);
    if (entry == nullptr || entry->isBusy)
    {
      return;
    }
  }
  if (!entry->writes.empty())
  {
    StartWrite(_object, *entry);
  }
}

void ObjectReader::Fail(const Crypto::Hash256& _object) noexcept
{
  if (Entry* entry = Find(_object))
  {
    entry->isBusy = false;
    entry->retryAtNanoseconds = m_calls.Now().monotonicNanoseconds + RETRY_NANOSECONDS;
  }
}

void ObjectReader::ReadCreation(const Crypto::Hash256& _object) noexcept
{
  Find(_object)->isBusy = true;
  m_calls.AskStore(Encoding::ReadObject{.object = _object},
                   [this, _object](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     Entry* entry = Find(_object);
                     if (entry == nullptr)
                     {
                       return;
                     }
                     if (_answer && _answer->outcome == PCode::Outcome::NotAvailableOffline)
                     {
                       // Looked for again once the store says that something of it has come.
                       entry->isBusy = false;
                       entry->state.isRead = true;
                       entry->retryAtNanoseconds = std::numeric_limits<std::uint64_t>::max();
                       m_onChange(_object);
                       return;
                     }
                     const auto* read = DoneIn<Encoding::ObjectRead>(_answer);
                     const auto change = read != nullptr && Crypto::HashOf(Crypto::HashKind::Change, read->creation) == _object
                                           ? Encoding::ReadChange(read->creation)
                                           : std::unexpected(Encoding::EncodingFault{});
                     const auto* creation = change ? std::get_if<Encoding::CreateObject>(&change->body) : nullptr;
                     if (creation == nullptr)
                     {
                       Fail(_object);
                       return;
                     }
                     entry->isBusy = false;
                     entry->state.isRead = false;
                     entry->state.creation = *creation;
                     entry->state.createdBy = change->signer.device;
                     entry->creationBytes = read->creation;
                     Pump(_object);
                   });
}

void ObjectReader::Judge(const Crypto::Hash256& _object, Entry& _entry) noexcept
{
  Encoding::JudgeChanges judge;
  const bool withCreation = !_entry.isCreationJudged;
  if (withCreation)
  {
    judge.changes.push_back(_entry.creationBytes);
  }
  const std::size_t first = _entry.judged;
  const std::size_t end = std::min(_entry.changes.size(), first + JUDGED_AT_ONCE_MAX);
  for (std::size_t index = first; index < end; ++index)
  {
    judge.changes.push_back(_entry.changes[index].bytes);
  }
  _entry.isBusy = true;
  // Set before it is asked: a view that changes meanwhile takes it back.
  _entry.isCreationJudged = true;
  _entry.judged = end;
  m_calls.AskBroker(judge,
                    [this, _object, withCreation, first, end](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                    {
                      Entry* entry = Find(_object);
                      if (entry == nullptr)
                      {
                        return;
                      }
                      const auto* judged = DoneIn<Encoding::ChangesJudged>(_answer);
                      if (judged == nullptr || judged->verdicts.size() != end - first + (withCreation ? 1 : 0))
                      {
                        entry->isCreationJudged = entry->isCreationJudged && !withCreation;
                        entry->judged = std::min(entry->judged, first);
                        Fail(_object);
                        return;
                      }
                      entry->isBusy = false;
                      auto verdict = judged->verdicts.begin();
                      if (withCreation)
                      {
                        entry->isNew = entry->isNew || entry->state.creationVerdict != *verdict;
                        entry->state.creationVerdict = *verdict++;
                      }
                      for (std::size_t index = first; index < end; ++index, ++verdict)
                      {
                        entry->isNew = entry->isNew || entry->changes[index].verdict != *verdict;
                        entry->changes[index].verdict = *verdict;
                      }
                      Pump(_object);
                    });
}

void ObjectReader::ReadMore(const Crypto::Hash256& _object, Entry& _entry) noexcept
{
  _entry.isBusy = true;
  _entry.isAtEnd = true; // unless the store says otherwise, in its answer or meanwhile
  m_calls.AskStore(Encoding::ReadChanges{.object = _object, .start = _entry.changes.size()},
                   [this, _object](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     Entry* entry = Find(_object);
                     if (entry == nullptr)
                     {
                       return;
                     }
                     auto* read = DoneIn<Encoding::ChangesRead>(_answer);
                     if (read == nullptr)
                     {
                       entry->isAtEnd = false;
                       Fail(_object);
                       return;
                     }
                     entry->isBusy = false;
                     entry->isAtEnd = entry->isAtEnd && (read->isLast || read->versions.empty());
                     for (Encoding::StoredVersion& version : read->versions)
                     {
                       HeldChange held;
                       held.name = Crypto::HashOf(Crypto::HashKind::Change, version.change);
                       const auto change = Encoding::ReadChange(version.change);
                       const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
                       const auto manifest = Encoding::ReadManifest(version.manifest);
                       // The place is kept in any case, since the store counts from it. One that is not what was asked for
                       // is judged like any other and has nothing to read.
                       held.isUnreadable = write == nullptr || write->object != _object || !manifest || manifest->object != _object ||
                                           Crypto::HashOf(Crypto::HashKind::Manifest, version.manifest) != write->manifest ||
                                           manifest->contentVersion != CONTENT_VERSION;
                       held.follows = write != nullptr ? write->follows : std::vector<Crypto::Hash256>{};
                       held.chunks = held.isUnreadable ? std::vector<Encoding::ManifestChunk>{} : manifest->chunks;
                       held.bytes = std::move(version.change);
                       entry->changes.push_back(std::move(held));
                       entry->isNew = true;
                     }
                     Pump(_object);
                   });
}

void ObjectReader::ReadChunk(const Crypto::Hash256& _object, Entry& _entry, std::size_t _change) noexcept
{
  const Encoding::ManifestChunk named = _entry.changes[_change].chunks[_entry.changes[_change].readChunks];
  _entry.isBusy = true;
  const auto giveUp = [](Entry& _of, std::size_t _at, bool _isMissing)
  {
    _of.isBusy = false;
    _of.isNew = true;
    (_isMissing ? _of.changes[_at].isMissing : _of.changes[_at].isUnreadable) = true;
  };
  if (m_keys.Find(named.epoch) == nullptr)
  {
    m_calls.AskBroker(Encoding::FindEpoch{.object = _object, .epoch = named.epoch},
                      [this, _object, epoch = named.epoch](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer)
                      {
                        Entry* entry = Find(_object);
                        if (entry == nullptr || !_answer)
                        {
                          Fail(_object);
                          return;
                        }
                        if (auto* found = DoneIn<Encoding::EpochFound>(_answer))
                        {
                          m_keys.Keep(found->epoch, found->key);
                        }
                        else
                        {
                          GiveUpEpoch(*entry, epoch);
                        }
                        entry->isBusy = false;
                        Pump(_object);
                      });
    return;
  }
  m_calls.AskStore(Encoding::ReadItem{.kind = Encoding::StoredItemKind::Chunk, .name = named.address, .object = _object},
                   [this, _object, _change, named, giveUp](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     Entry* entry = Find(_object);
                     if (entry == nullptr || !_answer)
                     {
                       Fail(_object);
                       return;
                     }
                     const auto* read = DoneIn<Encoding::ItemRead>(_answer);
                     if (read == nullptr || Crypto::HashOf(Crypto::HashKind::Chunk, read->bytes) != named.address)
                     {
                       giveUp(*entry, _change, true);
                       Pump(_object);
                       return;
                     }
                     const EpochKey* key = m_keys.Find(named.epoch);
                     if (key == nullptr)
                     {
                       entry->isBusy = false; // dropped for others meanwhile, and asked for again
                       Pump(_object);
                       return;
                     }
                     const auto content = OpenContent(*key, named.epoch, named.writer, read->bytes);
                     if (!content)
                     {
                       giveUp(*entry, _change, false);
                       Pump(_object);
                       return;
                     }
                     HeldChange& change = entry->changes[_change];
                     change.content.insert(change.content.end(), content->begin(), content->end());
                     ++change.readChunks;
                     entry->isNew = true;
                     entry->isBusy = false;
                     Pump(_object);
                   });
}

/// The document from the start, out of what counts now. What no longer counts is then not in it, whatever came after.
void ObjectReader::Build(const Crypto::Hash256& _object, Entry& _entry) noexcept
{
  _entry.isNew = false;
  _entry.state.isRead = true;
  _entry.state.heldCount = 0;
  _entry.state.unreadableCount = 0;
  _entry.state.missingCount = 0;
  const bool isMerge = _entry.state.creation && std::holds_alternative<Encoding::MergeMode>(_entry.state.creation->mode);
  const bool isWanted = _entry.content == ReadContent::Yes && isMerge;
  _entry.document.reset();
  if (isWanted)
  {
    _entry.document.emplace(_object);
  }
  const auto take = [&_entry](const HeldChange& _change, bool _hasContent)
  {
    // One that is taken without its content is passed over, so that what follows it is not lost with it.
    static_cast<void>(
      _entry.document->Take({.change = _change.name,
                             .follows = _change.follows,
                             .content = _hasContent ? std::span<const std::uint8_t>(_change.content) : std::span<const std::uint8_t>{}}));
  };
  for (const HeldChange& change : _entry.changes)
  {
    _entry.state.heldCount += change.verdict == Encoding::ChangeVerdict::Held ? 1 : 0;
    if (!CountsNow(change.verdict))
    {
      continue;
    }
    _entry.state.unreadableCount += _entry.content == ReadContent::Yes && change.isUnreadable ? 1 : 0;
    _entry.state.missingCount += change.isMissing ? 1 : 0;
    if (!isWanted || change.isMissing)
    {
      continue;
    }
    if (change.verdict == Encoding::ChangeVerdict::Held)
    {
      _entry.document->Hold(change.name);
    }
    take(change, !change.isUnreadable);
  }
  if (isWanted && _entry.document->WaitingCount() != 0)
  {
    // One that can't be judged yet may stay so for good. It may have been held once, and a held change is among the heads
    // that your next edit follows, so without this a lifted suspension would hide every edit you made since.
    for (const HeldChange& change : _entry.changes)
    {
      if (!CountsNow(change.verdict))
      {
        take(change, false);
      }
    }
  }
}

// ── Writing ──

void ObjectReader::Write(const Crypto::Hash256& _object, WorkspaceCore::Edit _edit, OnWritten _onWritten) noexcept
{
  Open(_object, ReadContent::Yes);
  Find(_object)->writes.push_back({.edit = std::move(_edit), .onWritten = std::move(_onWritten), .hasSealedAgain = false});
  Pump(_object);
}

void ObjectReader::StartWrite(const Crypto::Hash256& _object, Entry& _entry) noexcept
{
  if (!_entry.document)
  {
    EndWrite(_object, PCode::Outcome::Rejected, 0);
    return;
  }
  auto written = _entry.document->Write(_entry.writes.front().edit);
  if (!written)
  {
    const bool isNothing = written.error() == WorkspaceCore::EditFault::Empty;
    EndWrite(_object, isNothing ? PCode::Outcome::Done : PCode::Outcome::Rejected, 0);
    return;
  }
  written->follows.resize(std::min(written->follows.size(), Encoding::FOLLOWED_CHANGES_MAX));
  _entry.isBusy = true;
  Seal(_object, *std::move(written));
}

void ObjectReader::Seal(const Crypto::Hash256& _object, WorkspaceCore::WrittenEdit _written) noexcept
{
  m_calls.AskBroker(
    Encoding::FindEpoch{.object = _object, .epoch = std::nullopt},
    [this, _object, written = std::move(_written)](std::optional<Encoding::RuntimeToBrokerAnswer>&& _answer) mutable
    {
      Entry* entry = Find(_object);
      const auto* epoch = DoneIn<Encoding::EpochFound>(_answer);
      if (entry == nullptr || epoch == nullptr)
      {
        EndWrite(_object, _answer ? _answer->outcome : PCode::Outcome::TimedOut, _answer ? _answer->detail : 0);
        return;
      }
      m_keys.Keep(epoch->epoch, epoch->key);
      auto chunk = SealContent(*m_keys.Find(epoch->epoch), epoch->epoch, epoch->writer, written.content);
      if (!chunk)
      {
        EndWrite(_object, PCode::Outcome::Rejected, 0);
        return;
      }
      Encoding::CommitVersion commit;
      commit.object = _object;
      commit.follows = std::move(written.follows);
      commit.objectType = entry->state.creation->objectType;
      commit.contentVersion = CONTENT_VERSION;
      commit.chunks = {{.address = Crypto::HashOf(Crypto::HashKind::Chunk, *chunk), .epoch = epoch->epoch, .writer = epoch->writer}};
      m_calls.AskStore(Encoding::KeepChunk{.object = _object, .chunk = *std::move(chunk)},
                       [this, _object, commit = std::move(commit)](std::optional<Encoding::RuntimeToStoreAnswer>&& _kept)
                       {
                         const auto* kept = DoneIn<Encoding::ChunkKept>(_kept);
                         if (kept == nullptr || kept->name != commit.chunks.front().address)
                         {
                           EndWrite(_object, _kept ? _kept->outcome : PCode::Outcome::TimedOut, _kept ? _kept->detail : 0);
                           return;
                         }
                         m_calls.AskBroker(commit,
                                           [this, _object](std::optional<Encoding::RuntimeToBrokerAnswer>&& _committed)
                                           {
                                             Entry* writing = Find(_object);
                                             if (writing != nullptr && _committed && _committed->outcome == PCode::Outcome::Rejected &&
                                                 _committed->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::EpochEnded) &&
                                                 !writing->writes.empty() && !std::exchange(writing->writes.front().hasSealedAgain, true))
                                             {
                                               // The epoch ended between the sealing and the commit. The edit is made once more over what is known now.
                                               writing->isBusy = false;
                                               writing->isAtEnd = false;
                                               Pump(_object);
                                               return;
                                             }
                                             if (writing != nullptr)
                                             {
                                               writing->isAtEnd = false; // and it is read back, as if another device had written it
                                             }
                                             EndWrite(_object, _committed ? _committed->outcome : PCode::Outcome::TimedOut,
                                                      _committed ? _committed->detail : 0);
                                           });
                       });
    });
}

void ObjectReader::EndWrite(const Crypto::Hash256& _object, PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  Entry* entry = Find(_object);
  if (entry == nullptr || entry->writes.empty())
  {
    return;
  }
  const OnWritten onWritten = std::move(entry->writes.front().onWritten);
  entry->writes.pop_front();
  entry->isBusy = false;
  onWritten(_outcome, _detail);
  Pump(_object);
}

} // namespace Neuron::RuntimeServiceCore
