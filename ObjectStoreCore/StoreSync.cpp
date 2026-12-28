// ObjectStoreCore/StoreSync.cpp
#include "pch.h"
#include "ObjectStoreCore/StoreSync.h"

#include "Encoding/KeyEvent.h"
#include "Encoding/ServiceAnswer.h"
#include "Ipc/Frame.h"
#include "ObjectStoreCore/ChainShape.h"
#include "PCode/Outcome.h"
#include "Sync/SyncMessage.h"

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ObjectStoreCore
{
namespace
{

using Encoding::ServiceDetail;

/// What the broker may answer a message it carried, and what it may answer anything else of sync.
constexpr std::uint32_t CARRIED_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::SYNC_BYTES_MAX + 4096);
constexpr std::uint32_t TAKEN_ANSWER_BYTES_MAX = std::uint32_t{1} << 20u;
constexpr std::uint32_t NOTICE_ANSWER_BYTES_MAX = 4096;

/// `_first`, doubled `_count` times, and no more than `_last`.
[[nodiscard]] constexpr std::uint64_t Doubled(std::uint64_t _first, std::uint32_t _count, std::uint64_t _last) noexcept
{
  std::uint64_t delay = _first;
  for (std::uint32_t done = 0; done != _count && delay < _last; ++done)
  {
    delay *= 2;
  }
  return std::min(delay, _last);
}

/// What leads to an item that is wanted for an object, if anything here does.
[[nodiscard]] std::optional<NeededItem> FindNeed(const StoreIndex& _index, const Encoding::ReadItem& _wanted) noexcept
{
  const HeldObject* object = _index.FindObject(_wanted.object);
  if (object == nullptr)
  {
    return std::nullopt;
  }
  if (_wanted.kind == Encoding::StoredItemKind::Component)
  {
    const bool isNamed = object->creation.binding && object->creation.binding->component == _wanted.name;
    return isNamed ? std::optional(NeededItem{
                       .kind = Sync::NeededKind::Component, .name = _wanted.name, .change = _wanted.object, .object = _wanted.object})
                   : std::nullopt;
  }
  if (_wanted.kind == Encoding::StoredItemKind::Manifest)
  {
    return std::nullopt; // a version is never here without it
  }
  // The version that named it first, since that is the one most devices hold.
  for (const Crypto::Hash256& write : object->writes)
  {
    const HeldChange* change = _index.FindChange(write);
    const HeldManifest* manifest = change == nullptr || !change->manifest ? nullptr : _index.FindManifest(*change->manifest);
    if (manifest != nullptr && std::ranges::binary_search(manifest->chunks, _wanted.name))
    {
      return NeededItem{.kind = Sync::NeededKind::Chunk, .name = _wanted.name, .change = write, .object = _wanted.object};
    }
  }
  return std::nullopt;
}

template <class Answer> [[nodiscard]] Answer NotDone(PCode::Outcome _outcome, std::uint32_t _detail) noexcept
{
  return {.outcome = _outcome, .detail = _detail, .results = std::nullopt};
}

} // namespace

StoreSync::StoreSync(ObjectStorage& _storage, const HistoryRule& _history) noexcept
  : m_storage(_storage),
    m_history(_history),
    m_fetching(_storage),
    m_keeping(_storage, m_fetching),
    m_aging(_storage, m_keeping, _history)
{
}

StoreSync::~StoreSync() = default;

// ── Asked of this store ──

Encoding::BrokerToStoreAnswer StoreSync::Serve(const Encoding::ServeSync& _request, ItemReading& _reading,
                                               std::uint64_t _nowNanoseconds) noexcept
{
  using Answer = Encoding::BrokerToStoreAnswer;
  const auto request = Sync::ReadSyncRequest(_request.message);
  if (!request)
  {
    return request.error() == Encoding::EncodingFault::UnsupportedVersion
             ? NotDone<Answer>(PCode::Outcome::UnsupportedVersion, 0)
             : NotDone<Answer>(PCode::Outcome::Rejected, static_cast<std::uint32_t>(PCode::Detail::BadValue));
  }
  FindPeers();
  // The broker says with every message what the two devices share. One it did not fill in shares nothing.
  const SharedObjects shared(_request.scope);
  SyncServed served = AnswerSync(m_storage.Index(), m_places, *request, shared, _reading, m_history.periodDays, m_self);
  if (_reading.IsLacking())
  {
    return NotDone<Answer>(PCode::Outcome::Busy, 0);
  }
  auto message = Sync::WriteSyncAnswer(served.answer);
  if (!message)
  {
    // An answer is cut to what a message takes, so this is a fault of this build. The other store asks again later.
    return NotDone<Answer>(PCode::Outcome::Rejected, static_cast<std::uint32_t>(PCode::Detail::ResultTooLarge));
  }
  if (const auto* stated = std::get_if<Sync::CompareChains>(&*request))
  {
    // A device this store has no key event of yet is answered, since the broker let it through, but nothing is kept
    // of what it states. The same goes for a device that is locked (ADR-144): behind its session there may be a thief,
    // who would state that it holds everything, and a cache device would then drop what is nowhere else (ADR-117).
    // What it stated before, when it was believed, stays as it was.
    if (const auto found = m_peers.find(_request.device); found != m_peers.end() && _request.isBelieved)
    {
      TakeStatement(found->second, *stated, shared, _nowNanoseconds);
    }
  }
  return {.outcome = PCode::Outcome::Done,
          .detail = 0,
          .results = Encoding::SyncServed{
            .objects = std::move(served.objects), .described = std::move(served.described), .message = std::move(*message)}};
}

std::uint64_t StoreSync::CoveredNumber(const Peer& _peer, const Crypto::Hash256& _device) const noexcept
{
  // Up to the highest place it stated at which it holds the very items that are here. A place on another branch, or
  // one at which the two hold different items, says less than this store can tell, and counts nothing.
  const auto stated = _peer.stated.find(_device);
  const HeldChain* chain = m_storage.Index().FindChain(_device);
  if (stated == _peer.stated.end() || chain == nullptr || chain->line.empty())
  {
    return 0;
  }
  return AgreedNumber(_device, chain->line, ItemDigests(m_storage.Index(), chain->line, _peer.shared), stated->second);
}

bool StoreSync::IsCovered(const Peer& _peer, const Crypto::Hash256& _change) const noexcept
{
  const StoreIndex& index = m_storage.Index();
  const HeldChange* change = index.FindChange(_change);
  const HeldChain* chain = change == nullptr ? nullptr : index.FindChain(change->device);
  // What the two do not share was not counted in what the peer stated, so nothing is known of it.
  if (chain == nullptr || change->number == 0 || change->number > chain->line.size() || !_peer.shared.Counts(_change, *change) ||
      change->number > CoveredNumber(_peer, change->device))
  {
    return false;
  }
  // On a chain that forks, only the change on the line is the one the statement is about.
  return chain->line[static_cast<std::size_t>(change->number - 1)].item == _change;
}

Encoding::RuntimeToStoreAnswer StoreSync::ReadState(const Encoding::ReadSyncState& _request) const noexcept
{
  using Answer = Encoding::RuntimeToStoreAnswer;
  const HeldObject* object = m_storage.Index().FindObject(_request.object);
  if (object == nullptr)
  {
    return NotDone<Answer>(PCode::Outcome::Rejected, static_cast<std::uint32_t>(ServiceDetail::NotHere));
  }
  Encoding::SyncStateRead read{.heldCount = object->writes.size() + 1, .missingCounts = {}}; // and its creation
  read.missingCounts.reserve(_request.devices.size());
  for (const Crypto::Hash256& device : _request.devices)
  {
    // A device that has stated nothing, which this one is to itself, lacks all of it (ADR-111).
    std::uint64_t missing = read.heldCount;
    if (const auto peer = m_peers.find(device); peer != m_peers.end())
    {
      missing -= IsCovered(peer->second, _request.object) ? 1U : 0U;
      for (const Crypto::Hash256& write : object->writes)
      {
        missing -= IsCovered(peer->second, write) ? 1U : 0U;
      }
    }
    read.missingCounts.push_back(missing);
  }
  return {.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(read)};
}

void StoreSync::NoteOwnCommit(std::uint64_t _nowNanoseconds) noexcept
{
  FindPeers();
  for (auto& [device, peer] : m_peers)
  {
    if (peer.round)
    {
      peer.wantsRoundNow = true;
    }
    else if (peer.notReachedCount == 0)
    {
      // One that does not answer is tried when its turn comes, and no sooner for this.
      peer.nextRoundNanoseconds = std::min(peer.nextRoundNanoseconds, _nowNanoseconds);
    }
  }
}

void StoreSync::FindPeers() noexcept
{
  const StoreIndex& index = m_storage.Index();
  m_places.CatchUp(index);
  const std::vector<HeldKeyEvent>& events = index.KeyEvents();
  std::set<Crypto::Hash256> weightyBefore;
  const bool isStartingOver = m_keyEventDropCount != index.KeyEventDropCount();
  if (isStartingOver)
  {
    // The list lost an event, and is read from its beginning. A drop is not news: only an event that was not here
    // before is.
    m_keyEventDropCount = index.KeyEventDropCount();
    m_keyEventsSeen = 0;
    weightyBefore = std::exchange(m_weightyEvents, {});
  }
  bool hasGainedWeighty = false;
  for (; m_keyEventsSeen != events.size(); ++m_keyEventsSeen)
  {
    const HeldKeyEvent& held = events[m_keyEventsSeen];
    const auto event = Encoding::ReadKeyEvent(held.bytes);
    if (!event)
    {
      continue; // the store took it, so it reads. If not, it adds no device
    }
    if (!std::holds_alternative<Encoding::SuspendDevice>(event->body) && m_weightyEvents.insert(held.name).second)
    {
      hasGainedWeighty = hasGainedWeighty || !isStartingOver || !weightyBefore.contains(held.name);
    }
    if (const auto* added = std::get_if<Encoding::AddDevice>(&event->body))
    {
      // This device is among them: the store is not told which it is, and the broker refuses to carry to it.
      if (m_peers.size() < SYNC_PEERS_MAX)
      {
        m_peers.try_emplace(held.name).first->second.role = added->role;
      }
    }
    else if (const auto* suspended = std::get_if<Encoding::SuspendDevice>(&event->body))
    {
      if (const auto found = m_peers.find(suspended->device); found != m_peers.end())
      {
        found->second.isSuspended = true;
      }
    }
    else if (const auto* removed = std::get_if<Encoding::RemoveDevice>(&event->body))
    {
      // A round with it that is under way ends when the broker refuses the next question.
      const auto found = m_peers.find(removed->device);
      if (found != m_peers.end() && !found->second.round)
      {
        m_fetching.NoteNotReached(found->first); // a question for items that is out is answered to nobody
        m_peers.erase(found);
      }
      else if (found != m_peers.end())
      {
        found->second.isRemoved = true;
      }
    }
  }
  if (hasGainedWeighty)
  {
    // Whoever committed it: what was spent may count again, and a suspension can never bring that about. Every
    // device is asked for its list from the beginning, and for what was set aside as spent (ADR-033).
    for (auto& [device, peer] : m_peers)
    {
      peer.cursors.StartKeyEventsOver();
    }
  }
}

bool StoreSync::MayHoldMore(const Sync::CompareChains& _stated, const SharedObjects& _shared) const noexcept
{
  if (_stated.keyEvents != m_places.KeyEventDigest() || _stated.credentials != m_places.CredentialDigest())
  {
    return true;
  }
  const StoreIndex& index = m_storage.Index();
  for (const Sync::ChainStatement& chain : _stated.chains)
  {
    if (!chain.line.empty() && !index.HoldsLink(chain.line.front().link))
    {
      return true;
    }
    // Where the two hold different items up to its end, it may be the one that holds more.
    const HeldChain* held = index.FindChain(chain.device);
    if (held == nullptr || chain.line.empty())
    {
      return true;
    }
    const std::vector<Sync::RecordDigest> digests = ItemDigests(index, held->line, _shared);
    const std::uint64_t agreed =
      std::max(AgreedNumber(chain.device, held->line, digests, chain.line), AgreedNumber(chain.device, held->line, digests, chain.tips));
    if (agreed < chain.line.front().number && agreed < held->line.size())
    {
      return true;
    }
    for (const Sync::StatedPlace& tip : chain.tips)
    {
      if (!index.HoldsLink(tip.link))
      {
        return true;
      }
    }
  }
  return false;
}

void StoreSync::TakeStatement(Peer& _peer, const Sync::CompareChains& _stated, const SharedObjects& _shared,
                              std::uint64_t _nowNanoseconds) noexcept
{
  const StoreIndex& index = m_storage.Index();
  // Its last statement replaces the one before it whole: what it no longer states, it is no longer taken to hold.
  std::map<Crypto::Hash256, std::uint64_t> before;
  for (const auto& [device, places] : _peer.stated)
  {
    before.emplace(device, CoveredNumber(_peer, device));
  }
  // Where the two share other objects than before, a change below what was covered may count differently as well.
  const bool isSharedAnew = !(_peer.shared == _shared);
  _peer.shared = _shared;
  _peer.stated.clear();
  _peer.withoutContent.clear();
  std::size_t keptCount = 0;
  for (const Sync::ChainStatement& chain : _stated.chains)
  {
    if (keptCount + chain.line.size() + chain.tips.size() > SYNC_STATED_PLACES_KEPT_MAX)
    {
      break;
    }
    keptCount += chain.line.size() + chain.tips.size();
    // The end of a branch it holds beside its line may be on the line here.
    std::vector<Sync::StatedPlace> places = chain.line;
    places.insert(places.end(), chain.tips.begin(), chain.tips.end());
    _peer.stated.emplace(chain.device, std::move(places));
    if (!chain.withoutContent.empty())
    {
      _peer.withoutContent.emplace(chain.device, chain.withoutContent);
    }
    before.try_emplace(chain.device, 0);
  }
  m_keeping.NoteShown();
  // Every object with a change between what it held and what it holds reads differently now.
  bool hasChanged = false;
  for (const auto& [device, number] : before)
  {
    const HeldChain* held = index.FindChain(device);
    const std::uint64_t now = CoveredNumber(_peer, device);
    if (held == nullptr || (now == number && !isSharedAnew))
    {
      continue;
    }
    const std::uint64_t last = std::min<std::uint64_t>(std::max(number, now), held->line.size());
    for (std::uint64_t place = isSharedAnew ? 1 : std::min(number, now) + 1; place <= last; ++place)
    {
      if (const HeldChange* change = index.FindChange(held->line[static_cast<std::size_t>(place - 1)].item))
      {
        m_changedStates.insert(change->object);
        hasChanged = true;
      }
    }
  }
  if (hasChanged && m_changedObjects.empty())
  {
    m_noticeReceipt = m_storage.Receipt();
  }
  if (MayHoldMore(_stated, _shared))
  {
    AskRoundOf(_peer, _nowNanoseconds);
  }
}

void StoreSync::AskRoundOf(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept
{
  if (_peer.round)
  {
    _peer.wantsRoundAsked = true;
    return;
  }
  const std::uint64_t wait =
    _peer.fruitlessCount == 0 ? 0 : Doubled(SYNC_FRUITLESS_FIRST_NANOSECONDS, _peer.fruitlessCount - 1, SYNC_IDLE_NANOSECONDS);
  // It answered this store a moment ago, so it is there: what was learnt of it before no longer holds this back.
  const std::uint64_t due = std::max(_peer.lastEndNanoseconds + wait, _nowNanoseconds);
  if (!_peer.isRoundAsked || due < _peer.nextRoundNanoseconds)
  {
    _peer.nextRoundNanoseconds = _peer.notReachedCount == 0 ? std::min(_peer.nextRoundNanoseconds, due) : due;
    _peer.notReachedCount = 0;
  }
  _peer.isRoundAsked = true;
}

// ── Asking ──

std::size_t StoreSync::RoundCount() const noexcept
{
  return static_cast<std::size_t>(std::ranges::count_if(m_peers, [](const auto& _peer) noexcept { return _peer.second.round != nullptr; }));
}

void StoreSync::Advance(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker, Ipc::Connection& _runtime) noexcept
{
  FindPeers();
  if (_broker.IsClosed())
  {
    m_isBrokerGone = true;
  }
  // A free round goes to the device that has waited longest for one, and not to the first by name: devices that take a
  // question and never answer would otherwise hold every round for good, and a device behind them would not be heard.
  std::size_t roundCount = RoundCount();
  if (!m_isBrokerGone && roundCount < SYNC_ROUNDS_AT_ONCE_MAX)
  {
    std::vector<std::pair<std::uint64_t, Crypto::Hash256>> due; // R16: at most one for each device of yours
    for (const auto& [device, peer] : m_peers)
    {
      if (!peer.round && peer.nextRoundNanoseconds <= _nowNanoseconds)
      {
        due.emplace_back(peer.nextRoundNanoseconds, device);
      }
    }
    std::ranges::sort(due);
    for (const auto& [since, device] : due)
    {
      if (roundCount >= SYNC_ROUNDS_AT_ONCE_MAX)
      {
        break;
      }
      Peer& peer = m_peers.at(device);
      peer.round = std::make_unique<SyncRound>(device, m_storage, m_places, peer.cursors, m_history);
      ++roundCount;
    }
  }
  for (auto& [device, peer] : m_peers)
  {
    if (peer.round)
    {
      RunRound(device, peer, _nowNanoseconds, _broker);
    }
  }
  m_fetching.KeepWhole();
  FindSelf();
  m_keeping.NoteReachable(PeerNames());
  m_keeping.Advance(_nowNanoseconds, [this] { return ShownByHomes(); });
  if (std::set<Crypto::Hash256> changed = m_keeping.TakeChangedTasks(); !changed.empty())
  {
    m_changedTasks.merge(changed);
    m_noticeReceipt = m_storage.Receipt();
  }
  AskForItems(_nowNanoseconds, _broker);
  AskOfVersions(_nowNanoseconds, _broker);
  AskDeciders(_nowNanoseconds, _broker);
  GiveNotices(_nowNanoseconds, _runtime);
}

VersionAging& StoreSync::Aging() noexcept
{
  return m_aging;
}

void StoreSync::AskOfVersions(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept
{
  m_aging.Advance(_nowNanoseconds);
  if (m_agingCall || m_isBrokerGone)
  {
    return;
  }
  const auto question = m_aging.NextQuestion();
  if (!question)
  {
    return;
  }
  auto record = Encoding::WriteStoreToBroker(Encoding::StoreToBroker{*question});
  const auto call = record ? _broker.Call(std::move(*record), TAKEN_ANSWER_BYTES_MAX, _nowNanoseconds + SYNC_CALL_NANOSECONDS)
                           : std::unexpected(Ipc::CallFault::Full);
  if (!call)
  {
    m_aging.TakeAnswer(nullptr, _nowNanoseconds); // asked again after a later look
    return;
  }
  m_agingCall = *call;
}

// ── What is kept here ──

void StoreSync::NoteSelf(const std::optional<Crypto::Hash256>& _self) noexcept
{
  m_isSelfFound = m_isSelfFound && m_self == _self;
  m_self = _self;
  m_storage.NoteSelf(_self);
}

ContentKeeping& StoreSync::Keeping() noexcept
{
  return m_keeping;
}

void StoreSync::FindSelf() noexcept
{
  if (!m_self || m_isSelfFound)
  {
    return;
  }
  // What the device is stands in the key event that added it, which a root key signed, and is not taken from the broker.
  const auto& events = m_storage.Index().KeyEvents();
  const auto held = std::ranges::find(events, *m_self, &HeldKeyEvent::name);
  const auto event = held == events.end() ? std::unexpected(Encoding::EncodingFault::Truncated) : Encoding::ReadKeyEvent(held->bytes);
  const auto* added = event ? std::get_if<Encoding::AddDevice>(&event->body) : nullptr;
  if (added == nullptr)
  {
    return;
  }
  if (added->role == Encoding::DeviceRole::Cache && !m_storage.Index().IsCacheStore())
  {
    Encoding::StoreCommit commit;
    commit.entries.emplace_back(Encoding::CacheStoreEntry{});
    if (!m_storage.Commit(commit, {}, CommitOrigin::Settled))
    {
      return; // once there is room
    }
  }
  if (const auto group = Encoding::NameOf(added->unwrappingKeys))
  {
    m_keeping.NoteReader(*m_self, *group);
  }
  m_isSelfFound = true;
}

ContentKeeping::ShownNumbers StoreSync::ShownByHomes() const noexcept
{
  ContentKeeping::ShownNumbers shown;
  for (const auto& [name, peer] : m_peers)
  {
    if (peer.role != Encoding::DeviceRole::Home || peer.isSuspended || name == m_self)
    {
      continue;
    }
    for (const auto& [device, places] : peer.stated)
    {
      const auto without = peer.withoutContent.find(device);
      shown[device].push_back({.number = CoveredNumber(peer, device),
                               .withoutContent = without == peer.withoutContent.end() ? std::vector<Sync::NumberSpan>{} : without->second});
    }
  }
  return shown;
}

// ── Single items ──

std::vector<Crypto::Hash256> StoreSync::PeerNames() const noexcept
{
  std::vector<Crypto::Hash256> names;
  names.reserve(m_peers.size());
  for (const auto& [device, peer] : m_peers)
  {
    names.push_back(device);
  }
  return names;
}

bool StoreSync::Fetch(const Encoding::ReadItem& _wanted, bool _isFirst) noexcept
{
  const auto needed = FindNeed(m_storage.Index(), _wanted);
  if (!needed || m_isBrokerGone)
  {
    return false; // nothing here says what it is of, so no other device would give it
  }
  FindPeers();
  if (_isFirst && !m_fetching.Want(*needed, FetchUrgency::Waited))
  {
    return false;
  }
  return m_fetching.MayStillCome({needed->kind, needed->name}, PeerNames());
}

void StoreSync::AskForItems(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept
{
  if (m_isBrokerGone)
  {
    return;
  }
  // Those that answered last go first. The others are asked for what is then left.
  std::vector<std::pair<const Crypto::Hash256*, Peer*>> order;
  order.reserve(m_peers.size());
  for (auto& [device, peer] : m_peers)
  {
    order.emplace_back(&device, &peer);
  }
  std::ranges::stable_sort(order, {}, [](const auto& _one) { return _one.second->notReachedCount != 0; });
  for (const auto& [device, peer] : order)
  {
    if (peer->fetchCall)
    {
      continue;
    }
    // A node may be asked for what it hosts or once hosted, and the broker says which, message by message.
    const auto ask = m_fetching.AskOf(*device, peer->role == Encoding::DeviceRole::Node);
    if (!ask)
    {
      continue;
    }
    auto message = Sync::WriteSyncRequest(ask->request);
    const auto record = message ? Encoding::WriteStoreToBroker(Encoding::StoreToBroker{
                                    Encoding::CarrySync{.device = *device, .objects = ask->objects, .message = std::move(*message)}})
                                : std::unexpected(message.error());
    if (!record)
    {
      m_fetching.NoteNotReached(*device);
      continue;
    }
    const auto call = _broker.Call(*record, CARRIED_ANSWER_BYTES_MAX, _nowNanoseconds + SYNC_CALL_NANOSECONDS);
    if (!call)
    {
      m_fetching.NoteNotAsked(*device); // it is put when there is room
      return;
    }
    peer->fetchCall = *call;
  }
}

void StoreSync::AskDeciders(std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept
{
  if (m_isBrokerGone || !m_history.isDroppingOn)
  {
    return;
  }
  for (auto& [device, peer] : m_peers)
  {
    // Only one whose answer would be taken is asked.
    if (peer.deciderCall || peer.role != Encoding::DeviceRole::Home || peer.isSuspended || peer.isRemoved)
    {
      continue;
    }
    auto question = m_aging.NextDeciderQuestion(device);
    if (!question)
    {
      continue;
    }
    auto message = Sync::WriteSyncRequest(question->request);
    const auto record = message ? Encoding::WriteStoreToBroker(Encoding::StoreToBroker{Encoding::CarrySync{
                                    .device = device, .objects = {question->request.object}, .message = std::move(*message)}})
                                : std::unexpected(message.error());
    const auto call = record ? _broker.Call(*record, CARRIED_ANSWER_BYTES_MAX, _nowNanoseconds + SYNC_CALL_NANOSECONDS)
                             : std::unexpected(Ipc::CallFault::Full);
    if (!call)
    {
      continue; // asked after a later look
    }
    peer.deciderQuestion = std::move(*question);
    peer.deciderCall = *call;
  }
}

void StoreSync::TakeDeciderAnswer(const Crypto::Hash256& _device, Peer& _peer, std::span<const std::uint8_t> _record) noexcept
{
  const std::optional<DeciderQuestion> question = std::exchange(_peer.deciderQuestion, std::nullopt);
  auto answer = Encoding::ReadStoreToBrokerAnswer(_record);
  const auto* carried =
    answer && answer->outcome == PCode::Outcome::Done && answer->results ? std::get_if<Encoding::SyncCarried>(&*answer->results) : nullptr;
  auto message = carried == nullptr ? std::unexpected(Encoding::EncodingFault::Truncated) : Sync::ReadSyncAnswer(carried->message);
  const auto* answered = message ? std::get_if<Sync::StoodAnswered>(&*message) : nullptr;
  // Who speaks is checked here, as for a word that a version stood long: a home device by the key events here, which
  // no event here suspends or removes. That it is the object's decider is for the aging to check. The word of a locked
  // device counts for nothing (ADR-144): on this one content goes that may be nowhere else. It is asked again later.
  if (answered == nullptr || !carried->isBelieved || !question || question->device != _device || _peer.role != Encoding::DeviceRole::Home ||
      _peer.isSuspended || _peer.isRemoved)
  {
    return;
  }
  m_aging.TakeDeciderAnswer(*question, *answered);
}

void StoreSync::TakeItemsAnswer(const Crypto::Hash256& _device, std::span<const std::uint8_t> _record) noexcept
{
  auto answer = Encoding::ReadStoreToBrokerAnswer(_record);
  const auto* carried =
    answer && answer->outcome == PCode::Outcome::Done && answer->results ? std::get_if<Encoding::SyncCarried>(&*answer->results) : nullptr;
  auto message = carried == nullptr ? std::unexpected(Encoding::EncodingFault::Truncated) : Sync::ReadSyncAnswer(carried->message);
  auto* fetched = message ? std::get_if<Sync::ItemsFetched>(&*message) : nullptr;
  if (fetched == nullptr)
  {
    m_fetching.NoteNotReached(_device);
    return;
  }
  m_fetching.TakeAnswer(_device, *fetched);
  m_keeping.NoteFetchAnswered();
  // Taken in any case, so that they are not left for the next device's. A locked device's word counts for nothing
  // (ADR-144): it would put out what the device itself said before.
  const std::vector<Crypto::Hash256> heard = m_fetching.TakeHeardStoodLong();
  if (carried->isBelieved)
  {
    TakeWords(_device, heard);
  }
}

void StoreSync::RunRound(const Crypto::Hash256& _device, Peer& _peer, std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept
{
  if (m_isBrokerGone)
  {
    EndRound(_peer, RoundEnd::NotReached, _nowNanoseconds);
    return;
  }
  while (_peer.round && !_peer.call)
  {
    if (_peer.isAskedAgain)
    {
      const auto call = _broker.Call(_peer.asked, CARRIED_ANSWER_BYTES_MAX, _nowNanoseconds + SYNC_CALL_NANOSECONDS);
      if (!call)
      {
        if (call.error() != Ipc::CallFault::Full)
        {
          EndRound(_peer, RoundEnd::NotReached, _nowNanoseconds);
        }
        return;
      }
      _peer.call = *call;
      _peer.isAskedAgain = false;
      return;
    }
    if (!_peer.ask)
    {
      _peer.ask = _peer.round->Next();
      // What the question states of this store is said to another only once it would survive a crash here.
      _peer.askReceipt = m_storage.Receipt();
      TakeChangedObjects(_peer);
      if (!_peer.ask)
      {
        if (_peer.round->IsOver())
        {
          if (!_peer.round->HasPeerBroken())
          {
            m_fetching.NoteHeard(_device);
            m_keeping.NoteHeard();
          }
          EndRound(_peer, _peer.round->HasPeerBroken() ? RoundEnd::Refused : RoundEnd::Finished, _nowNanoseconds);
        }
        else if (_peer.round->IsStoreFull())
        {
          EndRound(_peer, RoundEnd::Refused, _nowNanoseconds);
        }
        return; // or it waits for the store to write what it took
      }
    }
    if (!m_storage.IsDurable(_peer.askReceipt) || !Ask(_device, _peer, _nowNanoseconds, _broker))
    {
      return;
    }
  }
}

bool StoreSync::Ask(const Crypto::Hash256& _device, Peer& _peer, std::uint64_t _nowNanoseconds, Ipc::Connection& _broker) noexcept
{
  if (!_peer.ask)
  {
    return false;
  }
  std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault> record = std::unexpected(Encoding::EncodingFault::UnknownNumber);
  std::uint32_t answerBytesMax = TAKEN_ANSWER_BYTES_MAX;
  bool isToPeer = false;
  if (const auto* toPeer = std::get_if<AskPeer>(&*_peer.ask))
  {
    auto message = Sync::WriteSyncRequest(toPeer->request);
    if (!message)
    {
      EndRound(_peer, RoundEnd::Refused, _nowNanoseconds);
      return false;
    }
    record = Encoding::WriteStoreToBroker(
      Encoding::StoreToBroker{Encoding::CarrySync{.device = _device, .objects = toPeer->objects, .message = std::move(*message)}});
    answerBytesMax = CARRIED_ANSWER_BYTES_MAX;
    isToPeer = true;
  }
  else if (const auto* events = std::get_if<Encoding::TakeKeyEvents>(&*_peer.ask))
  {
    record = Encoding::WriteStoreToBroker(Encoding::StoreToBroker{*events});
  }
  else if (const auto* credentials = std::get_if<Encoding::TakeCredentials>(&*_peer.ask))
  {
    record = Encoding::WriteStoreToBroker(Encoding::StoreToBroker{*credentials});
  }
  else if (const auto* chain = std::get_if<Encoding::TakeChain>(&*_peer.ask))
  {
    record = Encoding::WriteStoreToBroker(Encoding::StoreToBroker{*chain});
  }
  else if (const auto* scope = std::get_if<Encoding::ReadSyncScope>(&*_peer.ask))
  {
    record = Encoding::WriteStoreToBroker(Encoding::StoreToBroker{*scope});
  }
  if (!record)
  {
    EndRound(_peer, RoundEnd::Refused, _nowNanoseconds);
    return false;
  }
  if (isToPeer)
  {
    _peer.asked = *record;
    _peer.askCount = 1;
  }
  const auto call = _broker.Call(std::move(*record), answerBytesMax, _nowNanoseconds + SYNC_CALL_NANOSECONDS);
  if (!call)
  {
    if (call.error() == Ipc::CallFault::Full)
    {
      return false; // the question stays, and is put when there is room
    }
    if (call.error() == Ipc::CallFault::Closed)
    {
      m_isBrokerGone = true;
    }
    EndRound(_peer, call.error() == Ipc::CallFault::Closed ? RoundEnd::NotReached : RoundEnd::Refused, _nowNanoseconds);
    return false;
  }
  _peer.call = *call;
  _peer.isCallToPeer = isToPeer;
  _peer.ask.reset();
  return true;
}

void StoreSync::OnBrokerEvent(const Ipc::CallEvent& _event, std::uint64_t _nowNanoseconds) noexcept
{
  if (std::holds_alternative<Ipc::ConnectionClosed>(_event))
  {
    m_isBrokerGone = true;
    if (std::exchange(m_agingCall, std::nullopt))
    {
      m_aging.TakeAnswer(nullptr, _nowNanoseconds); // the question that was out gets no answer
    }
    for (auto& [device, peer] : m_peers)
    {
      if (peer.round)
      {
        EndRound(peer, RoundEnd::NotReached, _nowNanoseconds);
      }
    }
    return;
  }
  const auto* arrived = std::get_if<Ipc::AnswerArrived>(&_event);
  const auto* ended = std::get_if<Ipc::CallEnded>(&_event);
  if (arrived == nullptr && ended == nullptr)
  {
    return;
  }
  const Ipc::OutgoingCallId call = arrived != nullptr ? arrived->call : ended->call;
  if (m_agingCall == call)
  {
    m_agingCall.reset();
    auto answer =
      arrived != nullptr ? Encoding::ReadStoreToBrokerAnswer(arrived->record) : std::unexpected(Encoding::EncodingFault::Truncated);
    const auto* judged = answer && answer->outcome == PCode::Outcome::Done && answer->results
                           ? std::get_if<Encoding::VersionsJudged>(&*answer->results)
                           : nullptr;
    m_aging.TakeAnswer(judged, _nowNanoseconds);
    return;
  }
  if (const auto decider = std::ranges::find_if(m_peers, [call](const auto& _peer) noexcept { return _peer.second.deciderCall == call; });
      decider != m_peers.end())
  {
    decider->second.deciderCall.reset();
    if (arrived != nullptr)
    {
      TakeDeciderAnswer(decider->first, decider->second, arrived->record);
    }
    decider->second.deciderQuestion.reset(); // without an answer the same is asked after a later look
    return;
  }
  if (const auto fetcher = std::ranges::find_if(m_peers, [call](const auto& _peer) noexcept { return _peer.second.fetchCall == call; });
      fetcher != m_peers.end())
  {
    fetcher->second.fetchCall.reset();
    if (arrived != nullptr)
    {
      TakeItemsAnswer(fetcher->first, arrived->record);
    }
    else if (ended->end == Ipc::CallEnd::NotStarted)
    {
      m_fetching.NoteNotAsked(fetcher->first);
    }
    else
    {
      m_fetching.NoteNotReached(fetcher->first);
    }
    return;
  }
  const auto found = std::ranges::find_if(m_peers, [call](const auto& _peer) noexcept { return _peer.second.call == call; });
  if (found == m_peers.end())
  {
    return;
  }
  Peer& peer = found->second;
  peer.call.reset();
  if (arrived == nullptr)
  {
    // It ended without an answer. If it was sent, the other store may have been asked.
    if (ended->end == Ipc::CallEnd::TimedOut || ended->end == Ipc::CallEnd::Lost)
    {
      OnNoAnswer(peer, _nowNanoseconds);
    }
    else
    {
      EndRound(peer, RoundEnd::NotReached, _nowNanoseconds);
    }
    return;
  }
  TakeAnswer(peer, arrived->record, _nowNanoseconds);
}

void StoreSync::OnNoAnswer(Peer& _peer, std::uint64_t _nowNanoseconds) noexcept
{
  // No question changes anything at the other store, so one that may have been lost on the way is put again, rather
  // than have the round begin anew for one lost message.
  if (_peer.isCallToPeer && _peer.askCount < SYNC_ASKS_MAX)
  {
    ++_peer.askCount;
    _peer.isAskedAgain = true;
    return;
  }
  EndRound(_peer, RoundEnd::NotReached, _nowNanoseconds);
}

void StoreSync::TakeAnswer(Peer& _peer, std::span<const std::uint8_t> _record, std::uint64_t _nowNanoseconds) noexcept
{
  const auto answer = Encoding::ReadStoreToBrokerAnswer(_record);
  if (!answer)
  {
    EndRound(_peer, RoundEnd::Refused, _nowNanoseconds);
    return;
  }
  if (!_peer.isCallToPeer)
  {
    _peer.round->TakeBrokerAnswer(*answer);
    TakeChangedObjects(_peer);
    return;
  }
  const auto* carried = answer->results ? std::get_if<Encoding::SyncCarried>(&*answer->results) : nullptr;
  if (answer->outcome != PCode::Outcome::Done || carried == nullptr)
  {
    if (answer->outcome == PCode::Outcome::TimedOut)
    {
      OnNoAnswer(_peer, _nowNanoseconds);
      return;
    }
    const bool isNotReached = answer->outcome == PCode::Outcome::Unreachable || answer->outcome == PCode::Outcome::Busy;
    EndRound(_peer, isNotReached ? RoundEnd::NotReached : RoundEnd::Refused, _nowNanoseconds);
    return;
  }
  auto message = Sync::ReadSyncAnswer(carried->message);
  if (!message)
  {
    EndRound(_peer, RoundEnd::Refused, _nowNanoseconds); // what the other store sent is not an answer
    return;
  }
  if (!carried->isBelieved && !_peer.cursorsBelieved)
  {
    _peer.cursorsBelieved = _peer.cursors;
    _peer.round->NoteNotBelieved();
  }
  _peer.round->TakePeerAnswer(std::move(*message));
  TakeChangedObjects(_peer);
}

void StoreSync::TakeWords(const Crypto::Hash256& _device, const std::vector<Crypto::Hash256>& _versions) noexcept
{
  // Who speaks is checked here, and not left to the other store's silence (ADR-130): the device the broker carried
  // the question to, which the key events here name as a home device, and which no event here suspends or removes.
  const auto peer = m_peers.find(_device);
  if (_versions.empty() || peer == m_peers.end() || peer->second.role != Encoding::DeviceRole::Home || peer->second.isSuspended ||
      peer->second.isRemoved)
  {
    return;
  }
  m_aging.TakeWords(_device, _versions);
}

void StoreSync::TakeChangedObjects(Peer& _peer) noexcept
{
  // The device that answered, which is not the one whose chain the changes are of.
  const std::vector<Crypto::Hash256> heard = _peer.round->TakeHeardStoodLong();
  const auto answerer = std::ranges::find_if(m_peers, [&_peer](const auto& _one) noexcept { return &_one.second == &_peer; });
  if (answerer != m_peers.end() && !_peer.cursorsBelieved) // which are set aside once a locked device answered (ADR-144)
  {
    TakeWords(answerer->first, heard);
  }
  std::set<Crypto::Hash256> changed = _peer.round->TakeChangedObjects();
  if (!changed.empty())
  {
    // What another device was taken to lack of these may be less now too: it may have said before that it holds them.
    m_changedStates.insert(changed.begin(), changed.end());
    m_changedObjects.merge(changed);
    m_noticeReceipt = m_storage.Receipt();
  }
}

void StoreSync::EndRound(Peer& _peer, RoundEnd _end, std::uint64_t _nowNanoseconds) noexcept
{
  TakeChangedObjects(_peer);
  const bool hasMadeProgress = _peer.round->HasMadeProgress();
  const bool wasAsked = _peer.isRoundAsked;
  _peer.round.reset();
  if (_peer.cursorsBelieved)
  {
    // The items a locked peer gave are kept, each on its own proof. Its lists are read anew from where the device
    // itself was read to. Where the log gained a weighty event meanwhile, that still starts them over.
    const bool isStartedOver = _peer.cursors.startOverCount != _peer.cursorsBelieved->startOverCount;
    _peer.cursors = std::move(*_peer.cursorsBelieved);
    _peer.cursorsBelieved.reset();
    if (isStartedOver)
    {
      _peer.cursors.StartKeyEventsOver();
    }
  }
  _peer.ask.reset();
  _peer.call.reset(); // its answer, if one comes, is for nobody
  _peer.asked.clear();
  _peer.isAskedAgain = false;
  _peer.isRoundAsked = false;
  _peer.lastEndNanoseconds = _nowNanoseconds;
  if (hasMadeProgress)
  {
    _peer.fruitlessCount = 0;
    // What was taken from this one is news for the others: a round with each tells it where this store stands.
    for (auto& [device, other] : m_peers)
    {
      if (&other == &_peer)
      {
        continue;
      }
      if (other.round)
      {
        other.wantsRoundNow = true;
      }
      else if (other.notReachedCount == 0)
      {
        other.nextRoundNanoseconds = std::min(other.nextRoundNanoseconds, _nowNanoseconds);
      }
    }
  }
  else if (wasAsked && _end == RoundEnd::Finished && _peer.fruitlessCount < 32)
  {
    ++_peer.fruitlessCount;
  }
  switch (_end)
  {
  case RoundEnd::Finished:
    _peer.notReachedCount = 0;
    _peer.nextRoundNanoseconds = _nowNanoseconds + SYNC_IDLE_NANOSECONDS;
    if (std::exchange(_peer.wantsRoundNow, false))
    {
      _peer.nextRoundNanoseconds = _nowNanoseconds;
    }
    if (std::exchange(_peer.wantsRoundAsked, false))
    {
      AskRoundOf(_peer, _nowNanoseconds);
    }
    break;
  case RoundEnd::NotReached:
    _peer.nextRoundNanoseconds =
      _nowNanoseconds + Doubled(SYNC_RETRY_FIRST_NANOSECONDS, _peer.notReachedCount, SYNC_RETRY_LAST_NANOSECONDS);
    _peer.notReachedCount = std::min<std::uint32_t>(_peer.notReachedCount + 1, 32);
    _peer.wantsRoundNow = false;
    _peer.wantsRoundAsked = false;
    break;
  case RoundEnd::Refused:
    _peer.nextRoundNanoseconds = _nowNanoseconds + SYNC_REFUSED_NANOSECONDS;
    _peer.wantsRoundNow = false;
    _peer.wantsRoundAsked = false;
    break;
  }
}

// ── Telling the runtime ──

void StoreSync::OnRuntimeEvent(const Ipc::CallEvent& _event) noexcept
{
  if (const auto* arrived = std::get_if<Ipc::AnswerArrived>(&_event))
  {
    m_noticesOut.erase(arrived->call);
  }
  else if (const auto* ended = std::get_if<Ipc::CallEnded>(&_event))
  {
    const auto found = m_noticesOut.find(ended->call);
    if (found != m_noticesOut.end())
    {
      // One that the runtime had no room for is told again. One that was lost with the runtime is not: the launcher
      // then starts everything again, and the runtime reads what it shows.
      if (ended->end == Ipc::CallEnd::NotStarted)
      {
        found->second.waiting->insert(found->second.name);
      }
      m_noticesOut.erase(found);
    }
  }
}

void StoreSync::GiveNotices(std::uint64_t _nowNanoseconds, Ipc::Connection& _runtime) noexcept
{
  if (_runtime.IsClosed())
  {
    m_changedObjects.clear();
    m_changedStates.clear();
    m_changedTasks.clear();
    return;
  }
  if (!m_storage.IsDurable(m_noticeReceipt))
  {
    return;
  }
  const StoreIndex& index = m_storage.Index();
  for (std::set<Crypto::Hash256>* waiting : {&m_changedObjects, &m_changedStates, &m_changedTasks})
  {
    while (!waiting->empty() && m_noticesOut.size() < SYNC_NOTICES_AT_ONCE_MAX)
    {
      const Crypto::Hash256 name = *waiting->begin();
      const HeldObject* held = index.FindObject(name);
      Encoding::StoreToRuntime notice = Encoding::OfflineStateChanged{.task = name};
      if (waiting == &m_changedObjects)
      {
        notice = Encoding::ObjectChanged{.object = name, .changeCount = held == nullptr ? 0 : held->writes.size()};
      }
      else if (waiting == &m_changedStates)
      {
        notice = Encoding::SyncStateChanged{.object = name};
      }
      auto record = Encoding::WriteStoreToRuntime(notice);
      if (!record || (held == nullptr && waiting != &m_changedTasks))
      {
        waiting->erase(waiting->begin());
        continue;
      }
      const auto call = _runtime.Call(std::move(*record), NOTICE_ANSWER_BYTES_MAX, _nowNanoseconds + SYNC_CALL_NANOSECONDS);
      if (!call)
      {
        return; // when there is room again
      }
      m_noticesOut.emplace(*call, Notice{.waiting = waiting, .name = name});
      waiting->erase(waiting->begin());
    }
  }
}

std::uint64_t StoreSync::NextWakeNanoseconds() const noexcept
{
  std::uint64_t wake = std::min(m_keeping.NextLookNanoseconds(), m_aging.NextLookNanoseconds());
  if (m_isBrokerGone)
  {
    return wake;
  }
  // A device whose round is due while as many rounds run as may run at once is not a reason to wake: its round begins
  // when one of those ends, which is an event. Woken for it, the store would turn without pause for as long as more
  // devices are away than rounds run at once.
  if (RoundCount() >= SYNC_ROUNDS_AT_ONCE_MAX)
  {
    return wake;
  }
  for (const auto& [device, peer] : m_peers)
  {
    if (!peer.round)
    {
      wake = std::min(wake, peer.nextRoundNanoseconds);
    }
  }
  return wake;
}

} // namespace Neuron::ObjectStoreCore
