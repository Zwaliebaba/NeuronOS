// ObjectStoreCore/SyncRound.cpp
#include "pch.h"
#include "ObjectStoreCore/SyncRound.h"

#include "Crypto/HashKind.h"
#include "Encoding/Chunk.h"
#include "Encoding/Credentials.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/Keys.h"
#include "Encoding/Manifest.h"
#include "ObjectStoreCore/ChainShape.h"
#include "ObjectStoreCore/ItemFetching.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <iterator>

namespace Neuron::ObjectStoreCore
{
namespace
{

/// How much of credentials is shown to the broker at once, below what one record of them may have.
constexpr std::size_t SHOWN_CREDENTIAL_BYTES_MAX = Encoding::CREDENTIALS_BYTES_MAX - (std::size_t{512} * 1024);

/// A change that the other store gives: the one kind of item a stretch has fetched.
[[nodiscard]] bool IsOffered(const Sync::StretchItem& _item) noexcept
{
  return _item.kind == Encoding::LinkKind::Change && _item.isGiven;
}

[[nodiscard]] bool FitsList(Sync::RecordKind _kind, Sync::RecordList _list) noexcept
{
  return (_kind == Sync::RecordKind::KeyEvent) == (_list == Sync::RecordList::KeyEvents);
}

[[nodiscard]] Encoding::CredentialKind CredentialKindOf(Sync::RecordKind _kind) noexcept
{
  switch (_kind)
  {
  case Sync::RecordKind::Token:
    return Encoding::CredentialKind::Token;
  case Sync::RecordKind::HostingDecision:
    return Encoding::CredentialKind::HostingDecision;
  case Sync::RecordKind::Approval:
    return Encoding::CredentialKind::Approval;
  case Sync::RecordKind::Withdrawal:
    return Encoding::CredentialKind::Withdrawal;
  case Sync::RecordKind::AgentDelegation:
    return Encoding::CredentialKind::AgentDelegation;
  case Sync::RecordKind::TaskRegions:
    return Encoding::CredentialKind::TaskRegions;
  case Sync::RecordKind::KeyEvent:
  case Sync::RecordKind::WorkingKeyCertificate:
    break;
  }
  return Encoding::CredentialKind::WorkingKeyCertificate;
}

/// The name a record has by its own bytes, whatever anyone said it was.
[[nodiscard]] Crypto::Hash256 NameOfRecord(const Sync::FetchedRecord& _record) noexcept
{
  if (_record.kind == Sync::RecordKind::KeyEvent)
  {
    return Crypto::HashOf(Crypto::HashKind::KeyEvent, _record.record);
  }
  return Encoding::NameOf(Encoding::Credential{.kind = CredentialKindOf(_record.kind), .item = _record.record, .signatures = {}});
}

} // namespace

SyncRound::SyncRound(const Crypto::Hash256& _peer, ObjectStorage& _storage, RecordPlaces& _places, PeerCursors& _cursors,
                     const HistoryRule& _history) noexcept
  : m_peer(_peer),
    m_storage(_storage),
    m_places(_places),
    m_cursors(_cursors),
    m_history(_history)
{
  StartList(Sync::RecordList::KeyEvents);
}

std::optional<RoundAsk> SyncRound::Next() noexcept
{
  m_isStalled = false;
  for (;;)
  {
    std::optional<RoundAsk> ask;
    switch (m_phase)
    {
    case Phase::ListRecords:
      m_phase = Phase::AwaitList;
      return AskList();
    case Phase::FetchRecords:
      ask = AskRecords();
      break;
    case Phase::JudgeRecords:
      ask = AskVerdicts();
      break;
    case Phase::ReadScope:
      // Asked anew in every round and after its credentials: a hosting decision may have come, or ended.
      m_phase = Phase::AwaitScope;
      return Encoding::ReadSyncScope{.device = m_peer, .hasReadLog = m_hasReadLog && m_isBelieved};
    case Phase::Compare:
      if (m_compareCount == ROUND_COMPARES_MAX)
      {
        m_phase = Phase::Over;
        break;
      }
      ++m_compareCount;
      m_phase = Phase::AwaitCompare;
      return AskCompare();
    case Phase::NextStretch:
      if (m_stretchNext == m_stretches.size())
      {
        AfterStretches();
        break;
      }
      ask = PrepareStretch(m_stretches[m_stretchNext++]);
      break;
    case Phase::StartBatch:
      ask = StartBatch();
      break;
    case Phase::FetchItems:
      ask = AskItems();
      break;
    case Phase::CommitBatch:
      CommitBatch();
      break;
    case Phase::AwaitList:
    case Phase::AwaitRecords:
    case Phase::AwaitVerdicts:
    case Phase::AwaitScope:
    case Phase::AwaitCompare:
    case Phase::AwaitChain:
    case Phase::AwaitChanges:
    case Phase::AwaitItems:
    case Phase::Over:
      return std::nullopt;
    }
    if (ask || m_isStalled)
    {
      return ask;
    }
  }
}

void SyncRound::TakePeerAnswer(Sync::SyncAnswer _answer) noexcept
{
  // An answer to another question than the one that is out is from a store that does not keep the rules.
  if (auto* listed = std::get_if<Sync::RecordsListed>(&_answer); listed != nullptr && m_phase == Phase::AwaitList)
  {
    TakeListed(*listed);
  }
  else if (auto* records = std::get_if<Sync::RecordsFetched>(&_answer); records != nullptr && m_phase == Phase::AwaitRecords)
  {
    TakeFetched(*records);
  }
  else if (auto* compared = std::get_if<Sync::ChainsCompared>(&_answer); compared != nullptr && m_phase == Phase::AwaitCompare)
  {
    m_stretches = std::move(compared->stretches);
    m_stretchNext = 0;
    m_phase = Phase::NextStretch;
  }
  else if (auto* changes = std::get_if<Sync::ChangesFetched>(&_answer); changes != nullptr && m_phase == Phase::AwaitChanges)
  {
    TakeChanges(*changes);
  }
  else if (auto* items = std::get_if<Sync::ItemsFetched>(&_answer); items != nullptr && m_phase == Phase::AwaitItems)
  {
    TakeItems(*items);
  }
  else
  {
    BreakOff();
  }
}

void SyncRound::TakeBrokerAnswer(const Encoding::StoreToBrokerAnswer& _answer) noexcept
{
  const bool isDone = _answer.outcome == PCode::Outcome::Done && _answer.results.has_value();
  if (m_phase == Phase::AwaitVerdicts)
  {
    std::span<const Encoding::RecordVerdict> verdicts;
    if (isDone && m_list == Sync::RecordList::KeyEvents)
    {
      const auto* taken = std::get_if<Encoding::KeyEventsTaken>(&*_answer.results);
      verdicts = taken == nullptr ? verdicts : std::span<const Encoding::RecordVerdict>(taken->verdicts);
    }
    else if (isDone)
    {
      const auto* taken = std::get_if<Encoding::CredentialsTaken>(&*_answer.results);
      verdicts = taken == nullptr ? verdicts : std::span<const Encoding::RecordVerdict>(taken->verdicts);
    }
    TakeVerdicts(verdicts);
  }
  else if (m_phase == Phase::AwaitChain)
  {
    const auto* taken = isDone ? std::get_if<Encoding::ChainTaken>(&*_answer.results) : nullptr;
    TakeChainVerdict(taken == nullptr ? 0 : taken->signedUpTo);
  }
  else if (m_phase == Phase::AwaitScope)
  {
    // Without the broker's word nothing is shared, and there is nothing to state or to take.
    const auto* read = isDone ? std::get_if<Encoding::SyncScopeRead>(&*_answer.results) : nullptr;
    if (read == nullptr)
    {
      m_phase = Phase::Over;
      return;
    }
    m_shared = SharedObjects(read->scope);
    m_phase = Phase::Compare;
  }
}

bool SyncRound::IsOver() const noexcept
{
  return m_phase == Phase::Over;
}

bool SyncRound::AwaitsAnswer() const noexcept
{
  switch (m_phase)
  {
  case Phase::AwaitList:
  case Phase::AwaitRecords:
  case Phase::AwaitVerdicts:
  case Phase::AwaitScope:
  case Phase::AwaitCompare:
  case Phase::AwaitChain:
  case Phase::AwaitChanges:
  case Phase::AwaitItems:
    return true;
  default:
    return false;
  }
}

bool SyncRound::HasPeerBroken() const noexcept
{
  return m_hasPeerBroken;
}

bool SyncRound::HasMadeProgress() const noexcept
{
  return m_hasMadeProgress;
}

void SyncRound::NoteNotBelieved() noexcept
{
  m_isBelieved = false;
}

bool SyncRound::IsStoreFull() const noexcept
{
  return m_isStoreFull;
}

std::set<Crypto::Hash256> SyncRound::TakeChangedObjects() noexcept
{
  return std::exchange(m_changedObjects, {});
}

// ── The two lists ──

void SyncRound::StartList(Sync::RecordList _list) noexcept
{
  m_list = _list;
  m_listPlace = Cursor();
  m_startOverCount = m_cursors.startOverCount;
  m_isCursorHeld = false;
  m_pageCount = 0;
  m_phase = Phase::ListRecords;
}

ListCursor& SyncRound::Cursor() noexcept
{
  return m_list == Sync::RecordList::KeyEvents ? m_cursors.keyEvents : m_cursors.credentials;
}

RoundAsk SyncRound::AskList() noexcept
{
  return AskPeer{.objects = {}, .request = Sync::ListRecords{.list = m_list, .start = m_listPlace.start, .before = m_listPlace.before}};
}

void SyncRound::TakeListed(Sync::RecordsListed& _listed) noexcept
{
  const bool isFromStart = _listed.start == 0 && m_listPlace.start != 0;
  if ((_listed.start != m_listPlace.start && !isFromStart) || (_listed.names.empty() && !_listed.isLast))
  {
    BreakOff();
    return;
  }
  if (isFromStart)
  {
    // The other store no longer has what this one saw: its list is read again.
    Cursor() = {};
    m_isCursorHeld = false;
  }
  m_pageStart = _listed.start;
  m_isLastPage = _listed.isLast;
  m_page = std::move(_listed.names);
  m_lacking.clear();
  m_lackingNext = 0;
  for (const Crypto::Hash256& name : m_page)
  {
    if (!Index().HoldsRecord(name) && !m_cursors.IsSetAside(name) && !std::ranges::contains(m_lacking, name))
    {
      m_lacking.push_back(name);
    }
  }
  m_lackingGroups.assign(m_lacking.size(), 0);
  m_phase = Phase::FetchRecords;
}

std::optional<RoundAsk> SyncRound::AskRecords() noexcept
{
  if (m_lackingNext == m_lacking.size())
  {
    FinishPage();
    return std::nullopt;
  }
  std::size_t count = std::min(m_lacking.size() - m_lackingNext, Sync::FETCHED_RECORDS_MAX);
  // An event that waited and what it rests on go in one question, where they fit one: the question ends before them.
  if (const std::size_t end = m_lackingNext + count;
      end != m_lacking.size() && m_lackingGroups[end] != 0 && m_lackingGroups[end - 1] == m_lackingGroups[end])
  {
    std::size_t start = end - 1;
    while (start != m_lackingNext && m_lackingGroups[start - 1] == m_lackingGroups[end])
    {
      --start;
    }
    count = start != m_lackingNext ? start - m_lackingNext : count;
  }
  const auto first = m_lacking.begin() + static_cast<std::ptrdiff_t>(m_lackingNext);
  m_asked.assign(first, first + static_cast<std::ptrdiff_t>(count));
  m_phase = Phase::AwaitRecords;
  return AskPeer{.objects = {}, .request = Sync::FetchRecords{.list = m_list, .names = m_asked}};
}

void SyncRound::TakeFetched(Sync::RecordsFetched& _fetched) noexcept
{
  m_fetched.clear();
  std::vector<std::pair<std::size_t, std::pair<Crypto::Hash256, Sync::FetchedRecord>>> placed;
  for (Sync::FetchedRecord& record : _fetched.records)
  {
    const Crypto::Hash256 name = NameOfRecord(record);
    const auto asked = std::ranges::find(m_asked, name);
    const auto place = static_cast<std::size_t>(std::distance(m_asked.begin(), asked));
    const bool isTwice = std::ranges::any_of(placed, [place](const auto& _one) { return _one.first == place; });
    if (!FitsList(record.kind, m_list) || asked == m_asked.end() || isTwice)
    {
      BreakOff();
      return;
    }
    placed.emplace_back(place, std::pair(name, std::move(record)));
  }
  std::ranges::sort(placed, {}, [](const auto& _one) { return _one.first; });
  for (auto& one : placed)
  {
    m_fetched.push_back(std::move(one.second));
  }
  // What was asked for and did not come is asked for again in another round.
  m_hasNotYet = m_hasNotYet || m_fetched.size() != m_asked.size();
  m_lackingNext += m_asked.size();
  m_phase = m_fetched.empty() ? Phase::FetchRecords : Phase::JudgeRecords;
}

std::optional<RoundAsk> SyncRound::AskVerdicts() noexcept
{
  m_shown.clear();
  // A record without signatures is nothing the broker can take. Another store may hold them.
  for (auto& fetched : m_fetched)
  {
    if (!fetched.second.signatures.empty())
    {
      m_shown.push_back(std::move(fetched));
    }
    else
    {
      m_hasNotYet = true;
    }
  }
  m_fetched.clear();
  std::optional<RoundAsk> ask;
  if (m_list == Sync::RecordList::KeyEvents)
  {
    Encoding::TakeKeyEvents take;
    for (const auto& [name, record] : m_shown)
    {
      take.events.push_back({.record = record.record, .signatures = record.signatures});
    }
    if (!take.events.empty())
    {
      ask = std::move(take);
    }
  }
  else
  {
    // A record of credentials has them in the order of their names, and the verdicts come in that order.
    std::ranges::sort(m_shown, {}, [](const auto& _one) { return _one.first; });
    Encoding::Credentials credentials;
    std::size_t bytes = 0;
    std::size_t count = 0;
    for (const auto& [name, record] : m_shown)
    {
      bytes += record.record.size() + record.signatures.size();
      if (count == Encoding::CREDENTIALS_MAX || bytes > SHOWN_CREDENTIAL_BYTES_MAX)
      {
        break;
      }
      credentials.items.push_back({.kind = CredentialKindOf(record.kind), .item = record.record, .signatures = record.signatures});
      ++count;
    }
    m_hasNotYet = m_hasNotYet || count != m_shown.size();
    m_shown.resize(count);
    auto written = Encoding::WriteCredentials(credentials);
    if (written && count != 0)
    {
      ask = Encoding::TakeCredentials{std::move(*written)};
    }
  }
  if (!ask)
  {
    m_hasNotYet = m_hasNotYet || !m_shown.empty();
    m_shown.clear();
    m_phase = Phase::FetchRecords;
    return std::nullopt;
  }
  m_phase = Phase::AwaitVerdicts;
  return ask;
}

void SyncRound::TakeVerdicts(std::span<const Encoding::RecordVerdict> _verdicts) noexcept
{
  if (_verdicts.size() != m_shown.size())
  {
    m_hasNotYet = true; // the broker said nothing of them
  }
  else
  {
    for (std::size_t index = 0; index < m_shown.size(); ++index)
    {
      switch (_verdicts[index])
      {
      case Encoding::RecordVerdict::Taken:
        KeepRecord(m_shown[index].second);
        break;
      case Encoding::RecordVerdict::Refused:
        if (m_cursors.refused.size() == REFUSED_RECORDS_MAX)
        {
          m_cursors.refused.clear();
        }
        m_cursors.refused.insert(m_shown[index].first);
        break;
      case Encoding::RecordVerdict::NotYet:
        m_hasNotYet = true;
        AskForWhatItRestsOn(m_shown[index].second);
        break;
      case Encoding::RecordVerdict::Spent:
        if (m_cursors.spent.size() == REFUSED_RECORDS_MAX)
        {
          m_cursors.spent.clear();
        }
        m_cursors.spent.insert(m_shown[index].first);
        break;
      }
    }
  }
  m_shown.clear();
  m_phase = Phase::FetchRecords;
}

void SyncRound::AskForWhatItRestsOn(const Sync::FetchedRecord& _waiting) noexcept
{
  if (_waiting.kind != Sync::RecordKind::KeyEvent)
  {
    return;
  }
  const auto event = Encoding::ReadKeyEvent(_waiting.record);
  if (!event)
  {
    return;
  }
  // An event that stays keeps what it rests on, void or not, so the broker may want now what it found spent before.
  // It is asked for by name from the store that offered the waiting event. This starts nothing over.
  //
  // The broker keeps such an event only while it holds the one that rests on it: shown alone, it is spent again. So the
  // waiting event is fetched once more, after what it rests on and in one question with it. What it rests on and is
  // still to be fetched in this list is moved there, with what that was to be fetched with.
  const Crypto::Hash256 waiting = NameOfRecord(_waiting);
  const std::vector<Crypto::Hash256> restsOn = Encoding::WhatItRestsOn(*event);
  std::vector<Crypto::Hash256> together;
  // Takes a name out of what is still to be fetched, with everything it was to be fetched with, in the order they had.
  const auto pull = [this, &together](const Crypto::Hash256& _name)
  {
    const auto unasked = m_lacking.begin() + static_cast<std::ptrdiff_t>(m_lackingNext);
    const auto found = std::find(unasked, m_lacking.end(), _name);
    if (found == m_lacking.end())
    {
      return false;
    }
    const auto place = static_cast<std::size_t>(found - m_lacking.begin());
    const std::uint32_t group = m_lackingGroups[place];
    std::size_t kept = m_lackingNext;
    for (std::size_t index = m_lackingNext; index != m_lacking.size(); ++index)
    {
      if (index == place || (group != 0 && m_lackingGroups[index] == group))
      {
        together.push_back(m_lacking[index]);
      }
      else
      {
        m_lacking[kept] = m_lacking[index];
        m_lackingGroups[kept] = m_lackingGroups[index];
        ++kept;
      }
    }
    m_lacking.resize(kept);
    m_lackingGroups.resize(kept);
    return true;
  };
  std::size_t count = 0;
  for (const Crypto::Hash256& name : restsOn)
  {
    if (Index().HoldsRecord(name) || m_cursors.refused.contains(name) || std::ranges::contains(together, name) || pull(name) ||
        count == RESTED_ON_NAMES_MAX || m_restedOnAskedCount == RESTED_ON_ASKS_MAX)
    {
      continue;
    }
    m_cursors.spent.erase(name);
    together.push_back(name);
    ++count;
    ++m_restedOnAskedCount;
  }
  if (together.empty())
  {
    return; // nothing it waits for comes from this store now
  }
  // The waiting event comes after them. It may be among them already, or still to be fetched: with an event that rests
  // on it, which waited too. No name is fetched twice in one question.
  std::size_t& again = m_askedAgain[waiting];
  if (!std::ranges::contains(together, waiting) && !pull(waiting) && again != RESTED_ON_AGAIN_MAX &&
      m_restedOnAskedCount != RESTED_ON_ASKS_MAX)
  {
    together.push_back(waiting);
    ++again;
    ++m_restedOnAskedCount;
  }
  const std::uint32_t group = together.size() > 1 ? ++m_groupCount : 0;
  for (const Crypto::Hash256& name : together)
  {
    m_lacking.push_back(name);
    m_lackingGroups.push_back(group);
  }
}

void SyncRound::KeepRecord(const Sync::FetchedRecord& _record) noexcept
{
  if (Index().HoldsRecord(NameOfRecord(_record)))
  {
    // It came another way while the answer was under way. What is held keeps the signatures it was taken with: a commit
    // would write these over them, and nobody has looked at these.
    return;
  }
  Encoding::StoreCommit commit;
  if (_record.kind == Sync::RecordKind::KeyEvent)
  {
    commit.entries.emplace_back(Encoding::KeyEventEntry{_record.record});
  }
  else
  {
    commit.entries.emplace_back(Encoding::CredentialEntry{.kind = CredentialKindOf(_record.kind), .credential = _record.record});
  }
  commit.entries.emplace_back(Encoding::SignatureEntry{_record.signatures});
  if (m_storage.Commit(commit, {}, CommitOrigin::Settled))
  {
    NoteKept();
  }
  else
  {
    m_hasNotYet = true; // it rests on something that is not here, or there is no room now
  }
}

void SyncRound::FinishPage() noexcept
{
  if (m_startOverCount != m_cursors.startOverCount)
  {
    // The log gained an event while this list was read, and what was passed over counts again: the cursor stays at
    // the beginning, and the list is read once more. That holds for the credentials too, since one whose device the
    // log did not know was set aside, and a withdrawal that is missed leaves its approval counting (ADR-076).
    m_isCursorHeld = true;
    m_hasNotYet = true;
  }
  for (std::size_t place = 0; place < m_page.size() && !m_isCursorHeld; ++place)
  {
    if (Index().HoldsRecord(m_page[place]) || m_cursors.IsSetAside(m_page[place]))
    {
      Cursor() = {.start = m_pageStart + place + 1, .before = m_page[place]};
    }
    else
    {
      m_isCursorHeld = true;
    }
  }
  ++m_pageCount;
  if (!m_isLastPage && !m_page.empty() && m_pageCount != ROUND_LIST_PAGES_MAX)
  {
    m_listPlace = {.start = m_pageStart + m_page.size(), .before = m_page.back()};
    m_phase = Phase::ListRecords;
  }
  else if (m_list == Sync::RecordList::KeyEvents)
  {
    // The list was read to its end, and nothing in it is still lacking here.
    m_hasReadLog = !m_isCursorHeld && (m_isLastPage || m_page.empty());
    StartList(Sync::RecordList::Credentials);
  }
  else
  {
    // A view is fresh only when the credentials were read to their end too: a withdrawal is one of them, and a round
    // that stopped short of it has not heard what the other device knows (ADR-050).
    m_hasReadLog = m_hasReadLog && !m_isCursorHeld && (m_isLastPage || m_page.empty());
    m_phase = Phase::ReadScope;
  }
  m_page.clear();
  m_lacking.clear();
  m_lackingGroups.clear();
  m_lackingNext = 0;
}

// ── The chains ──

RoundAsk SyncRound::AskCompare() noexcept
{
  m_places.CatchUp(Index());
  m_hasProgressSinceCompare = false;
  m_hasExaminedMore = false;
  return AskPeer{.objects = {},
                 .request = Sync::CompareChains{.keyEvents = m_places.KeyEventDigest(),
                                                .credentials = m_places.CredentialDigest(),
                                                .chains = StateChains(Index(), m_examined, m_shared)}};
}

std::optional<RoundAsk> SyncRound::PrepareStretch(const Sync::Stretch& _stretch) noexcept
{
  const StoreIndex& index = Index();
  const auto links = Sync::LinksOf(_stretch);
  // It has to go on from a link of this device's chain that is here, or from the chain's beginning.
  const auto* start = _stretch.start.number == 0 ? nullptr : index.FindLink(_stretch.start.hash);
  const bool followsHere =
    _stretch.start.number == 0 || (start != nullptr && start->first == _stretch.device && start->second == _stretch.start.number);
  const auto signatures = Encoding::ReadSignatureRecord(_stretch.signatures);
  if (!links || links->empty() || !followsHere || !signatures || signatures->subject != links->back().hash)
  {
    return std::nullopt;
  }
  // The entries that are whole here already are passed over.
  std::size_t first = 0;
  for (; first != links->size(); ++first)
  {
    const Sync::StretchItem& item = _stretch.items[first];
    // Of a key event the link is all a chain brings: the event comes with the log, or not at all if it is spent. So
    // it is of a change that the other store does not give.
    const bool isWhole = index.FindLink((*links)[first].hash) != nullptr && (!IsOffered(item) || index.FindChange(item.name) != nullptr);
    if (!isWhole)
    {
      break;
    }
  }
  if (first == links->size())
  {
    if (index.FindSignatures(links->back().hash) != nullptr)
    {
      NoteExamined(_stretch.device, links->back()); // all of it is here: the other store goes on after it
      return std::nullopt;
    }
    --first; // only the signatures are new: the last entry is shown with them
  }
  m_device = _stretch.device;
  m_entries.clear();
  m_isOffered.clear();
  Encoding::TakeChain take{.device = _stretch.device,
                           .stretch = {.start = first == 0 ? _stretch.start : (*links)[first - 1], .items = {}},
                           .signatures = {_stretch.signatures}};
  for (std::size_t place = first; place != links->size(); ++place)
  {
    const Crypto::Hash256& previous = place == 0 ? _stretch.start.hash : (*links)[place - 1].hash;
    const Sync::StretchItem& item = _stretch.items[place];
    m_entries.push_back({.number = (*links)[place].number, .kind = item.kind, .item = item.name, .previous = previous});
    m_isOffered.push_back(IsOffered(item));
    take.stretch.items.push_back({.kind = item.kind, .name = item.name});
  }
  m_signatures = _stretch.signatures;
  m_phase = Phase::AwaitChain;
  return take;
}

void SyncRound::TakeChainVerdict(std::uint64_t _signedUpTo) noexcept
{
  // What the broker's check of the signatures does not reach is not the device's as far as anyone here knows.
  if (m_entries.empty() || _signedUpTo < m_entries.front().number)
  {
    m_hasNotYet = true;
    LeaveStretch();
    return;
  }
  const std::uint64_t vouched = _signedUpTo - m_entries.front().number + 1;
  m_reachesSignature = vouched >= m_entries.size();
  if (!m_reachesSignature)
  {
    m_entries.resize(static_cast<std::size_t>(vouched));
    m_isOffered.resize(static_cast<std::size_t>(vouched));
  }
  m_entryNext = 0;
  m_phase = Phase::StartBatch;
}

std::optional<RoundAsk> SyncRound::StartBatch() noexcept
{
  const StoreIndex& index = Index();
  if (m_entryNext == m_entries.size())
  {
    if (!m_entries.empty() && m_reachesSignature)
    {
      NoteExamined(m_device, {.number = m_entries.back().number, .hash = LinkOf(m_device, m_entries.back())});
    }
    LeaveStretch();
    return std::nullopt;
  }
  m_batchEnd = std::min(m_entries.size(), m_entryNext + ROUND_BATCH_ENTRIES_MAX);
  Sync::FetchChanges fetch;
  for (std::size_t place = m_entryNext; place != m_batchEnd; ++place)
  {
    const Crypto::Hash256& item = m_entries[place].item;
    if (m_isOffered[place] && index.FindChange(item) == nullptr && !m_changes.contains(item) && !IsHeldBack(item))
    {
      fetch.names.push_back(item);
    }
  }
  // A batch that ends before a signed link still commits its links: only the last batch needs anything in it.
  if (m_batchEnd == m_entryNext)
  {
    LeaveStretch();
    return std::nullopt;
  }
  if (fetch.names.empty())
  {
    m_phase = Phase::FetchItems;
    return std::nullopt;
  }
  m_asked = fetch.names;
  m_phase = Phase::AwaitChanges;
  return AskPeer{.objects = {}, .request = std::move(fetch)};
}

std::vector<Crypto::Hash256> SyncRound::TakeHeardStoodLong() noexcept
{
  return std::exchange(m_heardStoodLong, {});
}

void SyncRound::TakeChanges(Sync::ChangesFetched& _fetched) noexcept
{
  // A version it says stood long is one that a change of this answer came after, and no other (ADR-130).
  std::set<Crypto::Hash256> followed;
  for (const std::vector<std::uint8_t>& bytes : _fetched.changes)
  {
    const auto change = Encoding::ReadChange(bytes);
    if (const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr)
    {
      followed.insert(write->follows.begin(), write->follows.end());
    }
  }
  if (!std::ranges::all_of(_fetched.stoodLong, [&followed](const Crypto::Hash256& _version) { return followed.contains(_version); }))
  {
    BreakOff();
    return;
  }
  for (std::vector<std::uint8_t>& bytes : _fetched.changes)
  {
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, bytes);
    if (!std::ranges::contains(m_asked, name) || m_changes.contains(name))
    {
      BreakOff();
      return;
    }
    const auto entry = std::ranges::find(m_entries, name, &Encoding::ChainEntry::item);
    auto change = Encoding::ReadChange(bytes);
    // The change has to say of itself the place the chain gives it: then its link is the one that was vouched for.
    if (!change || entry == m_entries.end() || change->signer.device != m_device || change->place.number != entry->number ||
        change->place.previous != entry->previous)
    {
      continue;
    }
    const auto* write = std::get_if<Encoding::WriteObject>(&change->body);
    BatchChange batched{.change = std::move(*change),
                        .bytes = std::move(bytes),
                        .object = write == nullptr ? name : write->object,
                        .isManifestRead = false,
                        .lackingChunks = {},
                        .lackingEpochs = {},
                        .isUndeliverable = false,
                        .isGivenUp = false};
    m_changes.emplace(name, std::move(batched));
  }
  m_heardStoodLong.insert(m_heardStoodLong.end(), _fetched.stoodLong.begin(), _fetched.stoodLong.end());
  for (std::size_t place = m_entryNext; place != m_batchEnd; ++place)
  {
    const Crypto::Hash256& item = m_entries[place].item;
    if (m_isOffered[place] && Index().FindChange(item) == nullptr && !m_changes.contains(item) && !IsHeldBack(item))
    {
      m_batchEnd = place; // it did not come: the batch ends before it
      break;
    }
  }
  if (m_batchEnd == m_entryNext)
  {
    m_hasNotYet = true;
    LeaveStretch();
  }
  else
  {
    m_phase = Phase::FetchItems;
  }
}

void SyncRound::ReadManifestOf(BatchChange& _change, const HeldManifest& _manifest) noexcept
{
  _change.isManifestRead = true;
  const auto* write = std::get_if<Encoding::WriteObject>(&_change.change.body);
  if (write == nullptr || _manifest.object != write->object || _manifest.device != _change.change.signer.device ||
      _manifest.number != _change.change.place.number)
  {
    _change.isUndeliverable = true; // it is not this change's manifest, whatever its name
    return;
  }
  if (!Index().IsCacheStore()) // which fetches the chunks it wants one by one (ObjectStoreCore/ContentKeeping.h)
  {
    std::ranges::copy_if(_manifest.chunks, std::back_inserter(_change.lackingChunks),
                         [this](const Crypto::Hash256& _chunk) { return Index().FindItem(Encoding::ItemKind::Chunk, _chunk) == nullptr; });
  }
  for (const Crypto::Hash256& epoch : _manifest.epochs)
  {
    if (Index().FindEpochObject(epoch) == nullptr)
    {
      _change.lackingEpochs.push_back(epoch);
    }
  }
}

void SyncRound::CutBatchAtUndeliverable() noexcept
{
  for (std::size_t place = m_entryNext; place != m_batchEnd; ++place)
  {
    const auto change = m_changes.find(m_entries[place].item);
    if (change != m_changes.end() && change->second.isUndeliverable && Index().FindChange(change->first) == nullptr)
    {
      m_batchEnd = place;
      return;
    }
  }
}

std::optional<RoundAsk> SyncRound::AskItems() noexcept
{
  const StoreIndex& index = Index();
  m_wanted.clear();
  std::set<Crypto::Hash256> objects;
  std::set<ItemKey> asked;
  std::uint64_t manifestBytes = 0;
  std::uint64_t itemBytes = 0;
  for (const auto& [name, manifest] : m_manifests)
  {
    manifestBytes += manifest.size();
  }
  const auto want = [this, &asked, &objects](const BatchChange& _change, const Crypto::Hash256& _changeName, Sync::NeededKind _kind,
                                             const Crypto::Hash256& _name, std::size_t _offsetBytes)
  {
    if (m_wanted.size() != Sync::WANTED_PIECES_MAX && asked.insert({_kind, _name}).second)
    {
      m_wanted.push_back({.change = _changeName, .kind = _kind, .name = _name, .offsetBytes = static_cast<std::uint32_t>(_offsetBytes)});
      objects.insert(_change.object);
    }
  };
  // What is begun is gone on with first.
  for (const auto& [key, item] : m_assembling)
  {
    (key.first == Sync::NeededKind::Manifest ? manifestBytes : itemBytes) += item.itemBytes;
    if (const auto change = m_changes.find(item.change); change != m_changes.end())
    {
      want(change->second, change->first, key.first, key.second, item.bytes.size());
    }
  }
  for (std::size_t place = m_entryNext; place != m_batchEnd; ++place)
  {
    const auto found = m_changes.find(m_entries[place].item);
    if (found == m_changes.end() || found->second.isUndeliverable)
    {
      continue;
    }
    BatchChange& change = found->second;
    const auto* write = std::get_if<Encoding::WriteObject>(&change.change.body);
    if (write == nullptr)
    {
      const auto* creation = std::get_if<Encoding::CreateObject>(&change.change.body);
      // Of an object that is only described, the creation is all that passes.
      if (creation != nullptr && creation->binding && !m_shared.IsOnlyDescribed(change.object) &&
          index.FindItem(Encoding::ItemKind::Component, creation->binding->component) == nullptr &&
          !m_triedComponents.contains(creation->binding->component) && itemBytes <= ROUND_ITEM_BYTES_MAX)
      {
        want(change, found->first, Sync::NeededKind::Component, creation->binding->component, 0);
      }
      continue;
    }
    if (!change.isManifestRead)
    {
      if (const HeldManifest* held = index.FindManifest(write->manifest))
      {
        ReadManifestOf(change, *held);
      }
      else if (const auto fetched = m_manifests.find(write->manifest); fetched != m_manifests.end())
      {
        // One that does not read is no device's and no object's, and so not this change's.
        const auto manifest = Encoding::ReadManifest(fetched->second);
        ReadManifestOf(change, manifest ? ManifestAsHeld(*manifest) : HeldManifest{});
      }
      else if (manifestBytes <= ROUND_MANIFEST_BYTES_MAX)
      {
        want(change, found->first, Sync::NeededKind::Manifest, write->manifest, 0);
      }
    }
    if (!change.isManifestRead || change.isUndeliverable)
    {
      continue;
    }
    // From the end, and no further than one question has room for. A version may name tens of thousands of chunks, and
    // looking at all of them for every question would cost more than fetching them.
    std::vector<Crypto::Hash256>& lacking = change.lackingChunks;
    for (std::size_t left = lacking.size(); left != 0 && m_wanted.size() != Sync::WANTED_PIECES_MAX; --left)
    {
      const Crypto::Hash256 chunk = lacking[left - 1];
      if (index.FindItem(Encoding::ItemKind::Chunk, chunk) != nullptr)
      {
        lacking[left - 1] = lacking.back();
        lacking.pop_back();
      }
      else if (!IsWaitingForRoom(Encoding::ItemKind::Chunk, chunk) && itemBytes <= ROUND_ITEM_BYTES_MAX)
      {
        want(change, found->first, Sync::NeededKind::Chunk, chunk, 0);
      }
    }
    // The way to the key travels with what it opens. A version without it is not taken (ADR-072).
    std::erase_if(change.lackingEpochs, [&index](const Crypto::Hash256& _epoch) { return index.FindEpochObject(_epoch) != nullptr; });
    for (const Crypto::Hash256& epoch : change.lackingEpochs)
    {
      if (!IsWaitingForRoom(Encoding::ItemKind::EpochRecord, epoch) && itemBytes <= ROUND_ITEM_BYTES_MAX)
      {
        want(change, found->first, Sync::NeededKind::Epoch, epoch, 0);
      }
    }
  }
  CutBatchAtUndeliverable();
  if (m_batchEnd == m_entryNext)
  {
    m_hasNotYet = true;
    LeaveStretch();
    return std::nullopt;
  }
  if (m_wanted.empty())
  {
    m_phase = Phase::CommitBatch;
    return std::nullopt;
  }
  m_phase = Phase::AwaitItems;
  return AskPeer{.objects = {objects.begin(), objects.end()}, .request = Sync::FetchItems{m_wanted}};
}

SyncRound::BatchChange* SyncRound::FindAskedForContent(const Crypto::Hash256& _change) noexcept
{
  const auto found = m_changes.find(_change);
  const bool wasAsked = std::ranges::any_of(m_wanted, [&_change](const Sync::WantedPiece& _wanted)
                                            { return _wanted.change == _change && _wanted.kind == Sync::NeededKind::Chunk; });
  return found == m_changes.end() || !wasAsked ? nullptr : &found->second;
}

bool SyncRound::GiveUp(BatchChange& _change) const noexcept
{
  // Only of an object whose creation says that each version is its whole value. The creation is here, or in the batch.
  const HeldObject* object = Index().FindObject(_change.object);
  const auto created = m_changes.find(_change.object);
  const Encoding::CreateObject* creation = object != nullptr            ? &object->creation
                                           : created != m_changes.end() ? std::get_if<Encoding::CreateObject>(&created->second.change.body)
                                                                        : nullptr;
  if (creation == nullptr || !creation->isEachVersionWhole)
  {
    return false;
  }
  _change.isGivenUp = true;
  _change.lackingChunks.clear(); // none of them is asked of this store again
  return true;
}

bool SyncRound::LeavesAWholeValue(const BatchChange& _change) const noexcept
{
  const StoreIndex& index = Index();
  const HeldObject* object = index.FindObject(_change.object);
  if (object == nullptr || index.CountsForTheOrder(object->creation, _change.change.signer.device, _change.change.place.number))
  {
    return false;
  }
  return std::ranges::all_of(
    object->heads,
    [&index](const Crypto::Hash256& _head)
    {
      const HeldChange* head = index.FindChange(_head);
      const HeldManifest* manifest = head == nullptr || !head->manifest ? nullptr : index.FindManifest(*head->manifest);
      return manifest != nullptr && std::ranges::all_of(manifest->chunks, [&index](const Crypto::Hash256& _chunk)
                                                        { return index.FindItem(Encoding::ItemKind::Chunk, _chunk) != nullptr; });
    });
}

bool SyncRound::IsHeldBack(const Crypto::Hash256& _change) const noexcept
{
  return std::ranges::contains(m_cursors.heldBack, _change, &HeldBackChange::name);
}

void SyncRound::TakeItems(Sync::ItemsFetched& _fetched) noexcept
{
  m_phase = Phase::FetchItems;
  // It speaks of the changes it was asked about, and of no other.
  if (!std::ranges::all_of(_fetched.stoodLong, [this](const Crypto::Hash256& _version)
                           { return std::ranges::contains(m_wanted, _version, &Sync::WantedPiece::change); }))
  {
    BreakOff();
    return;
  }
  m_heardStoodLong.insert(m_heardStoodLong.end(), _fetched.stoodLong.begin(), _fetched.stoodLong.end());
  for (const Sync::GivenUpVersion& version : _fetched.givenUp)
  {
    BatchChange* change = FindAskedForContent(version.change);
    if (change == nullptr || !GiveUp(*change))
    {
      BreakOff();
      return;
    }
  }
  for (const Crypto::Hash256& version : _fetched.notInBackup)
  {
    BatchChange* change = FindAskedForContent(version);
    if (change == nullptr)
    {
      BreakOff();
      return;
    }
    // The lost device may have let it go as an old version, or the node lost or withholds it: nobody can say. While no
    // device lets old versions go, only the second can be, and the chunk is missing as any chunk that does not come.
    // So it is of an object whose versions are not each the whole value. Of any other the version waits for a later one
    // as a version that was given up does.
    if (m_history.isDroppingOn)
    {
      static_cast<void>(GiveUp(*change));
    }
  }
  if (_fetched.pieces.empty())
  {
    // The other store has none of what was asked for. What needs it is left for another store, or another round.
    for (const Sync::WantedPiece& wanted : m_wanted)
    {
      m_assembling.erase({wanted.kind, wanted.name});
      if (wanted.kind == Sync::NeededKind::Component)
      {
        m_triedComponents.insert(wanted.name);
      }
      else if (const auto change = m_changes.find(wanted.change); change != m_changes.end())
      {
        // A chunk of a version that it gave up is not what the version waits for.
        change->second.isUndeliverable = wanted.kind != Sync::NeededKind::Chunk || !change->second.isGivenUp;
      }
    }
    return;
  }
  std::set<ItemKey> taken;
  for (Sync::FetchedPiece& piece : _fetched.pieces)
  {
    const ItemKey key{piece.kind, piece.name};
    const bool wasAsked = std::ranges::any_of(m_wanted,
                                              [&piece](const Sync::WantedPiece& _wanted)
                                              {
                                                return _wanted.change == piece.change && _wanted.kind == piece.kind &&
                                                       _wanted.name == piece.name && _wanted.offsetBytes == piece.offsetBytes;
                                              });
    if (!wasAsked || !taken.insert(key).second || piece.itemBytes > CeilingOf(piece.kind))
    {
      BreakOff();
      return;
    }
    const auto [found, isNew] =
      m_assembling.try_emplace(key, Assembling{.change = piece.change, .itemBytes = piece.itemBytes, .bytes = {}});
    Assembling& item = found->second;
    if (item.itemBytes != piece.itemBytes || item.bytes.size() != piece.offsetBytes ||
        piece.bytes.size() > item.itemBytes - piece.offsetBytes)
    {
      BreakOff();
      return;
    }
    item.bytes.insert(item.bytes.end(), piece.bytes.begin(), piece.bytes.end());
    if (item.bytes.size() == item.itemBytes)
    {
      TakeWholeItem(key, item);
      m_assembling.erase(key);
      if (IsOver())
      {
        return;
      }
    }
  }
}

bool SyncRound::IsUsable(const ItemKey& _key, const Assembling& _item) const noexcept
{
  if (!Encoding::IsItemWellFormed(ItemKindOf(_key.first), _item.bytes))
  {
    return false;
  }
  if (_key.first != Sync::NeededKind::Epoch)
  {
    return true;
  }
  const auto change = m_changes.find(_item.change);
  const auto record = Encoding::ReadEpochRecord(_item.bytes);
  return change != m_changes.end() && record && record->head.object == change->second.object;
}

void SyncRound::TakeWholeItem(const ItemKey& _key, Assembling& _item) noexcept
{
  // Whatever it was called, it is what its own bytes name.
  if (Encoding::NameOfItem(ItemKindOf(_key.first), _item.bytes) != _key.second)
  {
    BreakOff();
    return;
  }
  if (_key.first == Sync::NeededKind::Manifest)
  {
    m_manifests.insert_or_assign(_key.second, std::move(_item.bytes));
    return;
  }
  if (_key.first == Sync::NeededKind::Component)
  {
    m_triedComponents.insert(_key.second);
  }
  else if (!IsUsable(_key, _item))
  {
    // It is what the manifest names, and it is not what this build stores: a chunk that is not encrypted as ADR-049
    // has it, or an epoch of another object. No other store has anything else by that name, so the version is not taken.
    if (const auto change = m_changes.find(_item.change); change != m_changes.end())
    {
      change->second.isUndeliverable = true;
    }
    return;
  }
  m_toKeep.push_back({.kind = ItemKindOf(_key.first), .name = _key.second, .bytes = std::move(_item.bytes)});
  const bool wasStalled = m_isStalled;
  static_cast<void>(KeepWaitingItems());
  m_isStalled = wasStalled; // it is tried again before the batch is committed
}

bool SyncRound::IsWaitingForRoom(Encoding::ItemKind _kind, const Crypto::Hash256& _name) const noexcept
{
  return std::ranges::any_of(m_toKeep, [_kind, &_name](const WholeItem& _item) { return _item.kind == _kind && _item.name == _name; });
}

bool SyncRound::KeepWaitingItems() noexcept
{
  while (!m_toKeep.empty())
  {
    const auto kept = m_storage.KeepItem(m_toKeep.back().kind, m_toKeep.back().bytes);
    if (!kept && kept.error().fault == StoreFault::TooMuchWaiting)
    {
      m_isStalled = true;
      return false;
    }
    if (!kept)
    {
      m_isStoreFull = true;
      m_phase = Phase::Over;
      return false;
    }
    m_hasMadeProgress = true;
    m_toKeep.pop_back();
  }
  return true;
}

void SyncRound::CommitBatch() noexcept
{
  if (!KeepWaitingItems())
  {
    return;
  }
  // What was held back and has come meanwhile, whole from another store, is held back no longer.
  std::erase_if(m_cursors.heldBack,
                [this](const HeldBackChange& _held)
                {
                  const bool isHere = Index().FindChange(_held.name) != nullptr;
                  m_cursors.heldBackBytes -= isHere ? _held.bytes.size() : 0;
                  return isHere;
                });
  Encoding::StoreCommit unit;
  for (std::size_t place = m_entryNext; place != m_batchEnd; ++place)
  {
    const Encoding::ChainEntry& entry = m_entries[place];
    const auto found = m_changes.find(entry.item);
    if (found != m_changes.end() && Index().FindChange(entry.item) == nullptr)
    {
      // One change in one record, with the links before it: what a crash leaves is then a chain without a gap.
      const BatchChange& change = found->second;
      // A version without content is held back until a later version of its object comes whole, and is taken in the
      // same record as that one, so that the object goes from a value to a value. Its link goes now, as that of any item
      // that is not here (ADR-130).
      const bool isOfHeldBack = std::ranges::contains(m_cursors.heldBack, change.object, &HeldBackChange::object);
      const bool isTakenAlone = change.isGivenUp && !isOfHeldBack && LeavesAWholeValue(change);
      if (change.isGivenUp && !isTakenAlone)
      {
        if (!HoldBack(unit, entry, change))
        {
          return;
        }
        if (Index().FindLink(LinkOf(m_device, entry)) == nullptr)
        {
          unit.entries.emplace_back(Encoding::ChainLinkEntry{.device = m_device, .link = entry});
        }
        continue;
      }
      std::vector<std::vector<std::uint8_t>> manifests;
      const auto* write = std::get_if<Encoding::WriteObject>(&change.change.body);
      if (write != nullptr)
      {
        if (const auto manifest = m_manifests.find(write->manifest); manifest != m_manifests.end())
        {
          manifests.push_back(manifest->second);
        }
      }
      // Only the version that becomes the value closes what is held back: a write that counts for the object's order
      // and follows the last change held back. Any device of yours can send another write to the object, which moves
      // no head, and a store that lies could close them with one of its own and leave a version without content as
      // the value. Such a write is taken by itself, if what it follows is here.
      const auto lastHeldBack =
        std::ranges::find(m_cursors.heldBack.rbegin(), m_cursors.heldBack.rend(), change.object, &HeldBackChange::object);
      const HeldObject* object = isOfHeldBack ? Index().FindObject(change.object) : nullptr;
      const bool closes = object != nullptr && write != nullptr && lastHeldBack != m_cursors.heldBack.rend() &&
                          Index().CountsForTheOrder(object->creation, change.change.signer.device, change.change.place.number) &&
                          std::ranges::contains(write->follows, lastHeldBack->name);
      if (closes)
      {
        if (!CommitHeldBack(unit, change.object, &change, std::move(manifests)))
        {
          return;
        }
      }
      else
      {
        if (isTakenAlone)
        {
          // It is no part of the object's order here, so the value stays what it is, and that is whole.
          unit.entries.insert(
            unit.entries.begin(),
            Encoding::VersionNotesEntry{
              .notes = {{.version = entry.item, .kind = Encoding::VersionNoteKind::WithoutContent, .day = 0, .device = {}}},
              .chunks = {},
              .identityTurn = {}});
        }
        unit.entries.emplace_back(Encoding::ChangeEntry{change.bytes});
        if (!CommitUnit(unit, std::move(manifests)))
        {
          return;
        }
      }
      m_changedObjects.insert(change.object);
      unit.entries.clear();
      m_entryNext = place + 1;
    }
    else if (Index().FindLink(LinkOf(m_device, entry)) == nullptr)
    {
      unit.entries.emplace_back(Encoding::ChainLinkEntry{.device = m_device, .link = entry});
    }
  }
  // A signature that is held stays: it may be the one that a suspension on this link was taken with.
  if (m_batchEnd == m_entries.size() && m_reachesSignature && Index().FindSignatures(LinkOf(m_device, m_entries.back())) == nullptr)
  {
    unit.entries.emplace_back(Encoding::SignatureEntry{m_signatures});
  }
  if (!unit.entries.empty() && !CommitUnit(unit, {}))
  {
    return;
  }
  for (std::size_t place = m_entryNext; place != m_batchEnd; ++place)
  {
    m_changes.erase(m_entries[place].item);
  }
  m_entryNext = m_batchEnd;
  m_manifests.clear();
  m_phase = Phase::StartBatch;
}

bool SyncRound::HoldBack(Encoding::StoreCommit& _unit, const Encoding::ChainEntry& _entry, const BatchChange& _change) noexcept
{
  if (IsHeldBack(_entry.item))
  {
    return true; // from an earlier look at the same stretch
  }
  // Its manifest is kept now: a manifest may stand before its change, and the round forgets it with the batch.
  const auto* write = std::get_if<Encoding::WriteObject>(&_change.change.body);
  const auto manifest = write == nullptr ? m_manifests.end() : m_manifests.find(write->manifest);
  if (manifest != m_manifests.end())
  {
    const auto kept = m_storage.KeepItem(Encoding::ItemKind::Manifest, manifest->second);
    if (!kept)
    {
      m_isStalled = kept.error().fault == StoreFault::TooMuchWaiting;
      if (!m_isStalled)
      {
        m_isStoreFull = true;
        m_phase = Phase::Over;
      }
      return false;
    }
    m_manifests.erase(manifest);
  }
  // No more is held back than the rule has room for. Room is made by forgetting what was held back last for another
  // object: its link is here and its change is not, so the chain is read from it again another time, and what came
  // before it gets to its later version first. Only an object that passes the bound alone is taken as it is, so that a
  // device that was away for so many of its versions gets to the newest at all. A store that lies can't make those
  // up, and gets one object for each bound's worth of versions that were truly given up.
  std::vector<HeldBackChange>& heldBack = m_cursors.heldBack;
  const auto forget = [this, &heldBack](const Crypto::Hash256& _object)
  {
    std::erase_if(heldBack,
                  [this, &_object](const HeldBackChange& _held)
                  {
                    const bool isOfObject = _held.object == _object;
                    m_cursors.heldBackBytes -= isOfObject ? _held.bytes.size() : 0;
                    return isOfObject;
                  });
  };
  while (!heldBack.empty() &&
         (heldBack.size() >= m_history.heldBackChangesMax || m_cursors.heldBackBytes + _change.bytes.size() > m_history.heldBackBytesMax))
  {
    const auto other = std::ranges::find_if(heldBack.rbegin(), heldBack.rend(),
                                            [&_change](const HeldBackChange& _held) { return _held.object != _change.object; });
    if (other != heldBack.rend())
    {
      forget(Crypto::Hash256{other->object});
      m_hasNotYet = true;
      continue;
    }
    if (!CommitHeldBack(_unit, _change.object, nullptr, {}))
    {
      return false;
    }
  }
  m_cursors.heldBackBytes += _change.bytes.size();
  heldBack.push_back({.name = _entry.item, .object = _change.object, .link = LinkOf(m_device, _entry), .bytes = _change.bytes});
  return true;
}

bool SyncRound::CommitHeldBack(Encoding::StoreCommit& _unit, const Crypto::Hash256& _object, const BatchChange* _change,
                               std::vector<std::vector<std::uint8_t>> _manifests) noexcept
{
  // Each record begins with the notes of the versions in it that come without content, in the order of their names.
  Encoding::StoreCommit record;
  record.entries.swap(_unit.entries);
  std::vector<Encoding::VersionNote> notes;
  std::size_t changeCount = 0;
  std::size_t changeBytes = 0;
  const auto commit = [this, &record, &notes, &changeCount, &changeBytes](std::vector<std::vector<std::uint8_t>> _with)
  {
    if (!notes.empty())
    {
      std::ranges::sort(notes, {}, &Encoding::VersionNote::version);
      record.entries.insert(record.entries.begin(),
                            Encoding::VersionNotesEntry{.notes = std::move(notes), .chunks = {}, .identityTurn = {}});
    }
    const bool isTaken = record.entries.empty() || CommitUnit(record, std::move(_with));
    record.entries.clear();
    notes.clear();
    changeCount = 0;
    changeBytes = 0;
    return isTaken;
  };
  const auto forget = [this, &_object]()
  {
    std::erase_if(m_cursors.heldBack,
                  [this, &_object](const HeldBackChange& _held)
                  {
                    const bool isOfObject = _held.object == _object;
                    m_cursors.heldBackBytes -= isOfObject ? _held.bytes.size() : 0;
                    return isOfObject;
                  });
  };
  for (const HeldBackChange& held : m_cursors.heldBack)
  {
    if (held.object != _object)
    {
      continue;
    }
    // Its link was vouched for when it was held back, and went into the store then or goes with this record. One whose
    // link is in neither is from a batch that was left: it and what follows it are asked for again.
    const bool isLinked = Index().FindLink(held.link) != nullptr ||
                          std::ranges::any_of(record.entries,
                                              [&held](const Encoding::StoreEntry& _entry)
                                              {
                                                const auto* link = std::get_if<Encoding::ChainLinkEntry>(&_entry);
                                                return link != nullptr && LinkOf(link->device, link->link) == held.link;
                                              });
    if (!isLinked)
    {
      forget();
      m_hasNotYet = true;
      LeaveStretch();
      return false;
    }
    // More than a record has room for go before, in records of their own. Everything is in hand by now, so nothing
    // but a crash between two of them leaves the object at a version without content.
    if (changeCount == ROUND_HELD_BACK_RECORD_CHANGES_MAX || changeBytes + held.bytes.size() > ROUND_HELD_BACK_RECORD_BYTES_MAX)
    {
      if (!commit({}))
      {
        return false;
      }
    }
    notes.push_back({.version = held.name, .kind = Encoding::VersionNoteKind::WithoutContent, .day = 0, .device = {}});
    record.entries.emplace_back(Encoding::ChangeEntry{held.bytes});
    ++changeCount;
    changeBytes += held.bytes.size();
  }
  if (_change != nullptr)
  {
    record.entries.emplace_back(Encoding::ChangeEntry{_change->bytes});
  }
  if (!commit(std::move(_manifests)))
  {
    return false;
  }
  m_changedObjects.insert(_object);
  forget();
  return true;
}

bool SyncRound::CommitUnit(Encoding::StoreCommit& _unit, std::vector<std::vector<std::uint8_t>> _manifests) noexcept
{
  const auto committed = m_storage.Commit(_unit, std::move(_manifests), CommitOrigin::Settled);
  if (committed)
  {
    NoteKept();
    return true;
  }
  switch (committed.error().fault)
  {
  case StoreFault::TooMuchWaiting:
    m_isStalled = true; // the same is tried again once more of the store is durable
    break;
  case StoreFault::NoRoom:
    m_isStoreFull = true;
    m_phase = Phase::Over;
    break;
  default:
    // It follows a change of another chain that is not here yet, or it is nothing the store can take.
    m_hasNotYet = true;
    LeaveStretch();
    break;
  }
  return false;
}

void SyncRound::NoteExamined(const Crypto::Hash256& _device, const Encoding::ItemLink& _link) noexcept
{
  Encoding::ItemLink& examined = m_examined[_device];
  if (_link.number > examined.number)
  {
    examined = _link;
    m_hasExaminedMore = true;
  }
}

void SyncRound::LeaveStretch() noexcept
{
  const bool wasStalled = m_isStalled;
  static_cast<void>(KeepWaitingItems()); // whole chunks are worth keeping, whatever became of the change
  m_isStalled = wasStalled;
  m_toKeep.clear();
  m_entries.clear();
  m_isOffered.clear();
  m_signatures.clear();
  m_changes.clear();
  m_manifests.clear();
  m_assembling.clear();
  m_wanted.clear();
  m_entryNext = 0;
  m_batchEnd = 0;
  if (m_phase != Phase::Over)
  {
    m_phase = Phase::NextStretch;
  }
}

void SyncRound::AfterStretches() noexcept
{
  m_stretches.clear();
  m_stretchNext = 0;
  if (m_hasProgressSinceCompare || m_hasExaminedMore)
  {
    // The other store is told what is here now, and asked what it has beyond that.
    m_phase = Phase::Compare;
  }
  else if (m_hasNotYet && m_hasProgressSinceLists && m_passCount != ROUND_PASSES_MAX)
  {
    // Something waited for what has arrived since.
    ++m_passCount;
    m_hasNotYet = false;
    m_hasProgressSinceLists = false;
    StartList(Sync::RecordList::KeyEvents);
  }
  else
  {
    m_phase = Phase::Over;
  }
}

void SyncRound::NoteKept() noexcept
{
  m_hasMadeProgress = true;
  m_hasProgressSinceCompare = true;
  m_hasProgressSinceLists = true;
}

void SyncRound::BreakOff() noexcept
{
  m_hasPeerBroken = true;
  m_phase = Phase::Over;
}

const StoreIndex& SyncRound::Index() const noexcept
{
  return m_storage.Index();
}

} // namespace Neuron::ObjectStoreCore
