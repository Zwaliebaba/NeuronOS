// BrokerCore/Backup.cpp
#include "pch.h"
#include "BrokerCore/Backup.h"
#include "BrokerCore/BackupEgress.h"
#include "BrokerCore/RecoveryKey.h"
#include "BrokerCore/StoredKeyEvents.h"
#include "Crypto/HashKind.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/PeerMessages.h"
#include "Encoding/SigningChain.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <expected>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::BackupTrouble;
using Encoding::NodeItemKind;
using Encoding::NodeItemName;
using Encoding::NodeStatus;
using PCode::Outcome;

/// What a backup reads of the key events, which is every event the rules let a log hold.
constexpr std::size_t BACKUP_EVENTS_MAX = 4096;
constexpr std::size_t BACKUP_EVENT_BYTES_MAX = std::size_t{64} * 1024 * 1024;
/// What one request carries of key events, beside the bound on their number.
constexpr std::size_t LOG_PART_BYTES_MAX = std::size_t{1} * 1024 * 1024;
constexpr std::uint32_t STORE_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::SYNC_BYTES_MAX + 4096);

[[nodiscard]] Encoding::OwnerAnswer Refused(std::uint32_t _detail) noexcept
{
  return {.outcome = Outcome::Rejected, .detail = _detail, .body = {}};
}

[[nodiscard]] Encoding::OwnerAnswer Done(const Encoding::BackupResult& _result) noexcept
{
  auto body = Encoding::WriteBackupResult(_result);
  if (!body)
  {
    return Refused(static_cast<std::uint32_t>(PCode::Detail::ResultTooLarge));
  }
  return {.outcome = Outcome::Done, .detail = 0, .body = std::move(*body)};
}

/// What the store answered a call, if it carried it out.
template <class Result> [[nodiscard]] std::optional<Result> ResultOf(CallResult&& _result) noexcept
{
  const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
  auto answer =
    bytes != nullptr
      ? Encoding::ReadBrokerToStoreAnswer(*bytes)
      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  if (!answer || answer->outcome != Outcome::Done || !answer->results)
  {
    return std::nullopt;
  }
  auto* result = std::get_if<Result>(&*answer->results);
  return result == nullptr ? std::nullopt : std::optional<Result>(std::move(*result));
}

[[nodiscard]] BackupTrouble TroubleOf(NodeStatus _status) noexcept
{
  switch (_status)
  {
  case NodeStatus::NoRoom:
    return BackupTrouble::Full;
  case NodeStatus::NotAllowed:
    return BackupTrouble::Refused;
  case NodeStatus::WrongName:
  case NodeStatus::NotThere:
    return BackupTrouble::Damaged;
  default:
    return BackupTrouble::Unreachable; // busy, or something a device is never told: tried again later
  }
}

} // namespace

Backup::Backup(ServingParts& _parts) noexcept
  : m_parts(_parts)
{
}

Crypto::Hash256 Backup::NameOfNode(const Encoding::NamedNode& _node) noexcept
{
  return Encoding::NameOf(_node.keys).value_or(Crypto::Hash256{});
}

const std::vector<Encoding::NamedNode>& Backup::Nodes() const noexcept
{
  return m_book.nodes;
}

const Encoding::NamedNode* Backup::FindNode(Encoding::NodeRole _role) const noexcept
{
  const auto node = std::ranges::find(m_book.nodes, _role, &Encoding::NamedNode::role);
  return node == m_book.nodes.end() ? nullptr : &*node;
}

void Backup::Start(std::span<const Encoding::KnownMachine> _known) noexcept
{
  m_known.assign(_known.begin(), _known.end());
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{Encoding::KEPT_BACKUP_BOOK}});
  m_parts.store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}),
                     static_cast<std::uint32_t>(Encoding::BACKUP_BOOK_BYTES_MAX + 4096), Ipc::NO_DEADLINE,
                     [this](CallResult&& _result)
                     {
                       const auto read = ResultOf<Encoding::KeptValueRead>(std::move(_result));
                       if (!read)
                       {
                         return; // the store is gone or refuses: nothing is sent, and the next start asks again
                       }
                       auto book = read->bytes ? Encoding::ReadBackupBook(*read->bytes)
                                               : std::expected<Encoding::BackupBook, Encoding::EncodingFault>(Encoding::BackupBook{});
                       if (!book)
                       {
                         return; // a book that does not read names no node: sending to a guess would be worse
                       }
                       m_isRead = true;
                       Use(std::move(*book));
                       if (FindNode(Encoding::NodeRole::Backup) != nullptr)
                       {
                         m_nextRunNanoseconds = m_parts.port.MonotonicNanoseconds() + BACKUP_FIRST_NANOSECONDS;
                       }
                     });
}

void Backup::Use(Encoding::BackupBook&& _book) noexcept
{
  m_book = std::move(_book);
  // A named node is a peer by its keys, beside the machines this device was told of otherwise.
  std::vector<Encoding::KnownMachine> machines;
  machines.reserve(m_book.nodes.size());
  for (const Encoding::NamedNode& node : m_book.nodes)
  {
    machines.push_back({.keys = node.keys, .address = node.address});
  }
  for (const Encoding::KnownMachine& known : m_known)
  {
    if (std::ranges::none_of(machines, [&known](const Encoding::KnownMachine& _machine) { return _machine.keys == known.keys; }))
    {
      machines.push_back(known);
    }
  }
  m_parts.sessions.SetMachines(machines);
  std::erase_if(m_seen, [this](const auto& _seen)
                { return std::ranges::none_of(m_book.nodes, [&_seen](const auto& _node) { return NameOfNode(_node) == _seen.first; }); });
  std::erase_if(m_sentEvents, [this](const auto& _sent)
                { return std::ranges::none_of(m_book.nodes, [&_sent](const auto& _node) { return NameOfNode(_node) == _sent.first; }); });
}

void Backup::Keep(Encoding::BackupBook&& _book, std::function<void(bool)>&& _onKept) noexcept
{
  auto bytes = Encoding::WriteBackupBook(_book);
  if (!bytes)
  {
    _onKept(false);
    return;
  }
  // The book counts once the store has it: a node that was sent a backup before its naming was durable would be sent
  // one by nobody's decision after a power cut.
  m_isKeeping = true;
  m_parts.committer.Commit(
    [bytes = std::move(*bytes)](const Encoding::ChainPlace& /*_place*/) mutable -> std::optional<CommitPlan>
    {
      CommitPlan plan{.entries = {}, .item = std::nullopt};
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_BACKUP_BOOK, .bytes = std::move(bytes)}});
      return plan;
    },
    [this, book = std::move(_book), onKept = std::move(_onKept)](CommitEnd&& _end) mutable
    {
      m_isKeeping = false;
      const bool isKept = PCode::EffectOf(_end.outcome) == PCode::Effect::Done;
      if (isKept)
      {
        Use(std::move(book));
      }
      onKept(isKept);
    });
}

Encoding::BackupState Backup::State() const noexcept
{
  Encoding::BackupState state{.identity = m_parts.identity.log.Identity(),
                              .nodes = m_book.nodes,
                              .standing = Encoding::BackupStanding::Done,
                              .trouble = m_hasFailed ? m_trouble : BackupTrouble::None,
                              .doneGeneration = m_book.doneGeneration,
                              .doneAtNanoseconds = m_book.doneAtNanoseconds,
                              .lockedRootKeyCount = m_parts.recoveryKey != nullptr ? m_parts.recoveryKey->LockedRootKeyCount() : 0};
  if (FindNode(Encoding::NodeRole::Backup) == nullptr)
  {
    state.standing = Encoding::BackupStanding::NoNode;
  }
  else if (m_run)
  {
    state.standing = Encoding::BackupStanding::Running;
  }
  else if (m_hasFailed)
  {
    state.standing = Encoding::BackupStanding::Failed;
  }
  else if (m_book.doneGeneration == 0)
  {
    state.standing = Encoding::BackupStanding::Never;
  }
  return state;
}

void Backup::Serve(std::span<const std::uint8_t> _body, OnAnswer&& _onAnswer) noexcept
{
  const auto request = Encoding::ReadBackupRequest(_body);
  if (!request)
  {
    const bool isOfALaterBuild = request.error() == Encoding::EncodingFault::UnsupportedVersion;
    _onAnswer({.outcome = isOfALaterBuild ? Outcome::UnsupportedVersion : Outcome::Rejected,
               .detail = isOfALaterBuild ? 0 : static_cast<std::uint32_t>(PCode::Detail::BadValue),
               .body = {}});
    return;
  }
  if (std::holds_alternative<Encoding::AskServeMachine>(*request) || std::holds_alternative<Encoding::AskStopServing>(*request) ||
      std::holds_alternative<Encoding::AskServed>(*request) || std::holds_alternative<Encoding::AskOpenIntroduction>(*request) ||
      std::holds_alternative<Encoding::AskTypeIntroductionCode>(*request))
  {
    // A device of an identity is no storage node, and serves no machine.
    _onAnswer(Refused(static_cast<std::uint32_t>(Encoding::ServiceDetail::NobodySitsHere)));
    return;
  }
  if (!m_isRead || m_isKeeping)
  {
    _onAnswer({.outcome = Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  if (std::holds_alternative<Encoding::AskBackupState>(*request))
  {
    _onAnswer(Done(State()));
    return;
  }
  if (std::holds_alternative<Encoding::AskBackUpNow>(*request))
  {
    if (FindNode(Encoding::NodeRole::Backup) == nullptr)
    {
      _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
      return;
    }
    if (!m_run)
    {
      m_nextRunNanoseconds = 0;
    }
    _onAnswer(Done(Encoding::BackupBegun{}));
    return;
  }
  // The list changes. Only at a home device: a backup is a home device's, and so is the decision where it goes.
  const Encoding::AddDevice* self = m_parts.identity.log.FindDevice(m_parts.identity.Self());
  if (self == nullptr || self->role != Encoding::DeviceRole::Home)
  {
    _onAnswer(Refused(static_cast<std::uint32_t>(Encoding::ServiceDetail::NobodySitsHere)));
    return;
  }
  if (m_run)
  {
    _onAnswer({.outcome = Outcome::Busy, .detail = 0, .body = {}}); // a backup is on its way to the nodes as they are named
    return;
  }
  Encoding::BackupBook book = m_book;
  if (const auto* name = std::get_if<Encoding::AskNameNode>(&*request))
  {
    const auto keysName = Encoding::NameOf(name->node.keys);
    if (!keysName || name->node.keys == self->signingKeys)
    {
      _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
      return;
    }
    // A backup goes out right after the naming, and a machine that is not yours would learn from it when you write and
    // how much. The person crosses it out there first (ADR-093).
    if (m_parts.sessions.IsWrittenDownAsOutside(*keysName))
    {
      _onAnswer(Refused(static_cast<std::uint32_t>(Encoding::ServiceDetail::NodeIsOutside)));
      return;
    }
    std::erase_if(book.nodes,
                  [&](const Encoding::NamedNode& _node) { return _node.role == name->node.role || NameOfNode(_node) == *keysName; });
    book.nodes.push_back(name->node);
    std::ranges::sort(book.nodes, {}, NameOfNode);
  }
  else if (const auto* forget = std::get_if<Encoding::AskForgetNode>(&*request))
  {
    const Crypto::Hash256& node = forget->node;
    if (std::erase_if(book.nodes, [&node](const Encoding::NamedNode& _node) { return NameOfNode(_node) == node; }) == 0)
    {
      _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
      return;
    }
  }
  else
  {
    // Nothing else changes the book: a request that some other part answers, and that came here, changes nothing.
    _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
    return;
  }
  Keep(std::move(book),
       [this, onAnswer = std::move(_onAnswer)](bool _isKept)
       {
         if (!_isKept)
         {
           onAnswer({.outcome = Outcome::Busy, .detail = 0, .body = {}});
           return;
         }
         // A node that was just named is sent a backup now, and not in an hour.
         m_hasFailed = false;
         m_nextRunNanoseconds = FindNode(Encoding::NodeRole::Backup) != nullptr ? 0 : Platform::WAIT_FOREVER;
         onAnswer(Done(Encoding::NodesChanged{}));
       });
}

void Backup::Turn() noexcept
{
  // A device that only reads sends nothing, and has nothing of its own to back up yet.
  if (m_isRead && !m_run && !m_isKeeping && !m_parts.identity.isReadOnly && m_nextRunNanoseconds <= m_parts.port.MonotonicNanoseconds())
  {
    Begin();
  }
}

std::uint64_t Backup::NextWakeNanoseconds() const noexcept
{
  // Not while the device only reads: Turn then begins nothing, and a time that has passed would come again at once.
  return !m_isRead || m_run || m_isKeeping || m_parts.identity.isReadOnly ? Platform::WAIT_FOREVER : m_nextRunNanoseconds;
}

bool Backup::IsRun(std::uint64_t _number) const noexcept
{
  return m_run && m_run->number == _number;
}

void Backup::Fail(BackupTrouble _trouble) noexcept
{
  m_run.reset();
  m_hasFailed = true;
  m_trouble = _trouble;
  m_nextRunNanoseconds = m_parts.port.MonotonicNanoseconds() + BACKUP_AGAIN_NANOSECONDS;
}

void Backup::Begin() noexcept
{
  const Encoding::NamedNode* backup = FindNode(Encoding::NodeRole::Backup);
  m_nextRunNanoseconds = Platform::WAIT_FOREVER;
  if (backup == nullptr)
  {
    return;
  }
  const Encoding::NamedNode* checkpoint = FindNode(Encoding::NodeRole::Checkpoint);
  m_run.emplace(Run{.number = ++m_runCount,
                    .backup = *backup,
                    .checkpoint = checkpoint != nullptr ? std::optional(*checkpoint) : std::nullopt,
                    .events = {},
                    .suspensionRecords = {},
                    .suspensionLists = {},
                    .cursor = {},
                    .wanted = {},
                    .nextWanted = 0,
                    .objects = {},
                    .chains = {},
                    .stretches = {},
                    .credentialLists = {},
                    .frontier = {}});
  ReadStoredKeyEvents(m_parts.port, m_parts.store, BACKUP_EVENTS_MAX, BACKUP_EVENT_BYTES_MAX,
                      [this, number = m_run->number](StoredKeyEvents&& _events)
                      {
                        if (!IsRun(number))
                        {
                          return;
                        }
                        if (!_events)
                        {
                          Fail(_events.error() == StoredKeyEventsFault::TooMany ? BackupTrouble::TooLarge : BackupTrouble::StoreFailed);
                          return;
                        }
                        m_run->events = std::move(*_events);
                        if (!ListSuspensions())
                        {
                          Fail(BackupTrouble::TooLarge);
                          return;
                        }
                        // The key events first, to each node: it knows of a removal before it is asked anything else.
                        SendLog(m_run->backup, 0,
                                [this]
                                {
                                  if (m_run->checkpoint)
                                  {
                                    SendLog(*m_run->checkpoint, 0, [this] { ReadPart(); });
                                  }
                                  else
                                  {
                                    ReadPart();
                                  }
                                });
                      });
}

void Backup::Send(const Encoding::NamedNode& _node, const Encoding::NodeRequest& _request, std::span<const std::uint8_t> _wholeItem,
                  OnNodeAnswer&& _onAnswer) noexcept
{
  if (!m_run)
  {
    return;
  }
  const Crypto::Hash256 node = NameOfNode(_node);
  // The check for what leaves, for every request and before anything else is done with it.
  if (!MayLeaveForBackup(m_book, node, _request, _wholeItem))
  {
    Fail(BackupTrouble::Damaged);
    return;
  }
  auto bytes = Encoding::WriteNodeRequest(_request);
  auto record = bytes ? Encoding::WritePeerRequest(Encoding::PeerBackup{.request = std::move(*bytes)})
                      : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(bytes.error()));
  const bool isAsked =
    record &&
    m_parts.sessions.AskMachine(
      node, std::move(*record), m_parts.port.MonotonicNanoseconds() + BACKUP_REQUEST_NANOSECONDS,
      [this, number = m_run->number, onAnswer = std::move(_onAnswer)](Session::RequestOutcome _outcome, std::vector<std::uint8_t>&& _bytes)
      {
        if (!IsRun(number))
        {
          return;
        }
        const auto answer =
          _outcome == Session::RequestOutcome::Answered
            ? Encoding::ReadPeerAnswer(_bytes)
            : std::expected<Encoding::PeerAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
        const auto* backup = answer ? std::get_if<Encoding::PeerBackupAnswer>(&*answer) : nullptr;
        auto told = backup != nullptr
                      ? Encoding::ReadNodeAnswer(backup->answer)
                      : std::expected<Encoding::NodeAnswer, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
        if (!told)
        {
          // No answer, or the connection was ended: a node says nothing to a machine
          // it does not serve.
          Fail(_outcome == Session::RequestOutcome::Answered ? BackupTrouble::Damaged : BackupTrouble::Unreachable);
          return;
        }
        onAnswer(std::move(*told));
      });
  if (!isAsked)
  {
    Fail(BackupTrouble::Unreachable);
  }
}

void Backup::AskStore(const Encoding::BackupQuestion& _question, std::function<void(Encoding::BackupAnswer&&)>&& _onAnswer) noexcept
{
  if (!m_run)
  {
    return;
  }
  auto question = Encoding::WriteBackupQuestion(_question);
  auto record = question ? Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadForBackup{std::move(*question)}})
                         : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(question.error()));
  if (!record)
  {
    Fail(BackupTrouble::StoreFailed);
    return;
  }
  m_parts.store.Call(std::move(*record), STORE_ANSWER_BYTES_MAX, m_parts.port.MonotonicNanoseconds() + BACKUP_REQUEST_NANOSECONDS,
                     [this, number = m_run->number, onAnswer = std::move(_onAnswer)](CallResult&& _result)
                     {
                       if (!IsRun(number))
                       {
                         return;
                       }
                       const auto read = ResultOf<Encoding::BackupRead>(std::move(_result));
                       auto answer = read ? Encoding::ReadBackupAnswer(read->answer)
                                          : std::expected<Encoding::BackupAnswer, Encoding::EncodingFault>(
                                              std::unexpected(Encoding::EncodingFault::Truncated));
                       if (!answer)
                       {
                         Fail(BackupTrouble::StoreFailed);
                         return;
                       }
                       onAnswer(std::move(*answer));
                     });
}

void Backup::SendLog(const Encoding::NamedNode& _node, std::size_t _from, OnDone&& _onDone) noexcept
{
  if (!m_run)
  {
    return;
  }
  const Crypto::Hash256 node = NameOfNode(_node);
  std::set<Crypto::Hash256>& sent = m_sentEvents[node];
  Encoding::NodeLogPut put;
  std::vector<Crypto::Hash256> names;
  std::size_t bytes = 0;
  std::size_t next = _from;
  for (; next < m_run->events.size() && put.events.size() < Encoding::NODE_EVENTS_MAX; ++next)
  {
    const Encoding::SignedRecord& event = m_run->events[next];
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record);
    if (sent.contains(name) || (_node.role == Encoding::NodeRole::Checkpoint && !IsForCheckpoint(event)))
    {
      continue;
    }
    const std::size_t eventBytes = event.record.size() + event.signatures.size();
    if (!put.events.empty() && bytes + eventBytes > LOG_PART_BYTES_MAX)
    {
      break;
    }
    bytes += eventBytes;
    put.events.push_back(event);
    names.push_back(name);
  }
  if (put.events.empty())
  {
    _onDone();
    return;
  }
  Send(_node, put, {},
       [this, _node, node, next, names = std::move(names), onDone = std::move(_onDone)](Encoding::NodeAnswer&& _answer) mutable
       {
         const auto* told = std::get_if<Encoding::NodeLogPutAnswer>(&_answer);
         if (told == nullptr || told->status != NodeStatus::Done || told->verdicts.size() != names.size())
         {
           Fail(told != nullptr ? TroubleOf(told->status) : BackupTrouble::Damaged);
           return;
         }
         for (std::size_t index = 0; index != names.size(); ++index)
         {
           // What the node took, or has no use for as its log stands, is not sent again. The rest is, at the next backup.
           if (told->verdicts[index] == Encoding::RecordVerdict::Taken || told->verdicts[index] == Encoding::RecordVerdict::Spent)
           {
             m_sentEvents[node].insert(names[index]);
           }
         }
         SendLog(_node, next, std::move(onDone));
       });
}

namespace
{

/// The suspensions stay whatever they take: no node has them, and all that a log has room for fit. Then goes what they rest
/// on, which a node may have dropped, and then the rest, which a machine that comes back only uses to see that an event is
/// void: of each the smallest first, as far as there is room. So whoever holds a root key and signs large events stops no
/// backup, also when the events are additions of devices that are then suspended. An event that is left out is waited for
/// if a manifest names it and no node gives it.
void LeaveOutWhatFindsNoRoom(std::vector<std::pair<Crypto::Hash256, const Encoding::SignedRecord*>>& _ordered) noexcept
{
  constexpr std::size_t ROOM_BYTES = Encoding::BACKUP_SUSPENSION_BYTES_MAX - std::size_t{256} * 1024; // the rest is for lengths and counts
  const std::map<Crypto::Hash256, const Encoding::SignedRecord*> held(_ordered.begin(), _ordered.end());
  const auto sizeOf = [](const Encoding::SignedRecord& _event) { return _event.record.size() + _event.signatures.size(); };
  std::set<Crypto::Hash256> kept;
  std::vector<Crypto::Hash256> next; // what the suspensions rest on, all the way down
  std::size_t bytes = 0;
  const auto follow = [&next](const Encoding::KeyEvent& _event)
  {
    const std::vector<Crypto::Hash256> restsOn = Encoding::WhatItRestsOn(_event);
    next.insert(next.end(), restsOn.begin(), restsOn.end());
  };
  for (const auto& [name, event] : held)
  {
    const auto read = Encoding::ReadKeyEvent(event->record);
    if (read && std::holds_alternative<Encoding::SuspendDevice>(read->body))
    {
      kept.insert(name);
      bytes += sizeOf(*event);
      follow(*read);
    }
  }
  std::set<Crypto::Hash256> rested;
  while (!next.empty())
  {
    const Crypto::Hash256 name = next.back();
    next.pop_back();
    const auto event = held.find(name);
    if (event == held.end() || !rested.insert(name).second)
    {
      continue;
    }
    if (const auto read = Encoding::ReadKeyEvent(event->second->record))
    {
      follow(*read);
    }
  }
  std::vector<std::tuple<bool, std::size_t, Crypto::Hash256>> others; // what no suspension rests on comes last
  for (const auto& [name, event] : held)
  {
    if (!kept.contains(name))
    {
      others.emplace_back(!rested.contains(name), sizeOf(*event), name);
    }
  }
  std::ranges::sort(others);
  for (const auto& [isUnrested, size, name] : others)
  {
    if (bytes + size <= ROOM_BYTES)
    {
      bytes += size;
      kept.insert(name);
    }
  }
  std::erase_if(_ordered, [&kept](const auto& _one) { return !kept.contains(_one.first); });
}

} // namespace

bool Backup::ListSuspensions() noexcept
{
  if (!m_run)
  {
    return false;
  }
  Run& run = *m_run;
  // The key events the store holds go as records of the backup, in the order of their names, so that the same events
  // make the same records; all of them, unless they find no room. A node leaves suspensions out of its log, and a chain holds their names alone: without them
  // a machine that comes back could not know who was suspended. And a node's log drops what a later event makes void,
  // with what only a suspension had kept in it: a machine that comes back can say that an event is void only if it is
  // shown the event (ADR-083).
  std::vector<std::pair<Crypto::Hash256, const Encoding::SignedRecord*>> ordered;
  ordered.reserve(run.events.size());
  for (const Encoding::SignedRecord& event : run.events)
  {
    ordered.emplace_back(Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record), &event);
  }
  std::ranges::sort(ordered, {}, [](const auto& _one) { return _one.first; });
  LeaveOutWhatFindsNoRoom(ordered);
  Encoding::BackedSuspensions suspensions;
  std::size_t listBytes = 0;
  std::size_t wholeBytes = 0;
  const auto close = [&]
  {
    auto record = Encoding::WriteBackupRecord(suspensions);
    if (!record)
    {
      return false;
    }
    wholeBytes += record->size();
    run.suspensionLists.push_back(Encoding::NameOfNodeItem(NodeItemKind::Record, *record));
    run.suspensionRecords.push_back(std::move(*record));
    suspensions.events.clear();
    listBytes = 0;
    return wholeBytes <= Encoding::BACKUP_SUSPENSION_BYTES_MAX && run.suspensionLists.size() <= Encoding::BACKUP_SUSPENSION_LISTS_MAX;
  };
  for (const auto& named : ordered)
  {
    const Encoding::SignedRecord& event = *named.second;
    const std::size_t eventBytes = event.record.size() + event.signatures.size();
    const bool isFull = suspensions.events.size() == Encoding::BACKUP_LISTED_SUSPENSIONS_MAX ||
                        listBytes + eventBytes > Encoding::BACKUP_SUSPENSION_LIST_BYTES;
    if (!suspensions.events.empty() && isFull && !close())
    {
      return false;
    }
    suspensions.events.push_back(event);
    listBytes += eventBytes;
  }
  if (!suspensions.events.empty() && !close())
  {
    return false;
  }
  std::ranges::sort(run.suspensionLists);
  return true;
}

void Backup::ReadPart() noexcept
{
  if (!m_run)
  {
    return;
  }
  AskStore(Encoding::AskBackupPart{m_run->cursor},
           [this](Encoding::BackupAnswer&& _answer)
           {
             auto* part = std::get_if<Encoding::BackupPart>(&_answer);
             if (part == nullptr)
             {
               Fail(BackupTrouble::StoreFailed);
               return;
             }
             Run& run = *m_run;
             const std::set<NodeItemName>& seen = m_seen[NameOfNode(run.backup)];
             run.wanted.clear();
             run.nextWanted = 0;
             // With the first part, and before the manifest, as everything it names.
             std::ranges::move(std::exchange(run.suspensionRecords, {}), std::back_inserter(part->records));
             for (std::vector<std::uint8_t>& record : part->records)
             {
               const NodeItemName name{.kind = NodeItemKind::Record, .name = Encoding::NameOfNodeItem(NodeItemKind::Record, record)};
               // The lists of credentials are named in the manifest, in the order the store hands them over.
               const auto read = Encoding::ReadBackupRecord(record);
               if (read && std::holds_alternative<Encoding::BackedCredentialList>(*read))
               {
                 run.credentialLists.push_back(name.name);
               }
               if (read && std::holds_alternative<Encoding::BackedChain>(*read))
               {
                 run.stretches.insert(name.name);
               }
               if (!seen.contains(name))
               {
                 run.wanted.push_back({.name = name, .bytes = std::move(record)});
               }
             }
             for (const Encoding::BackupItemName& item : part->items)
             {
               const NodeItemName name{.kind = item.kind, .name = item.name};
               if (!seen.contains(name))
               {
                 run.wanted.push_back({.name = name, .bytes = {}});
               }
             }
             std::ranges::sort(run.wanted, {}, &Wanted::name);
             const auto [first, last] = std::ranges::unique(run.wanted, {}, &Wanted::name);
             run.wanted.erase(first, last);
             // What a stretch says of its items may change while the store is read, as when an old version goes (ADR-130).
             // The end of the chain then names a stretch that was in no part, and no manifest may name that.
             for (const Encoding::BackedChainEnd& end : part->chains)
             {
               for (const Crypto::Hash256& stretch : end.stretches)
               {
                 if (run.stretches.erase(stretch) == 0)
                 {
                   Fail(BackupTrouble::Changing);
                   return;
                 }
               }
             }
             run.objects.insert(run.objects.end(), part->objects.begin(), part->objects.end());
             run.chains.insert(run.chains.end(), part->chains.begin(), part->chains.end());
             if (part->isLast)
             {
               run.frontier = std::move(part->logFrontier);
             }
             run.cursor = part->next;
             if (run.objects.size() > Encoding::BACKUP_OBJECTS_MAX || run.chains.size() > Encoding::BACKUP_CHAINS_MAX ||
                 run.credentialLists.size() > Encoding::BACKUP_CREDENTIAL_LISTS_MAX || run.stretches.size() > BACKUP_STRETCHES_WAITING_MAX)
             {
               Fail(BackupTrouble::TooLarge);
               return;
             }
             AskWhatIsThere(0);
           });
}

void Backup::AskWhatIsThere(std::size_t _from) noexcept
{
  if (!m_run)
  {
    return;
  }
  Run& run = *m_run;
  if (_from >= run.wanted.size())
  {
    // What the node said it has was taken out of the list: the rest is sent.
    std::erase_if(run.wanted, [this, &run](const Wanted& _wanted) { return m_seen[NameOfNode(run.backup)].contains(_wanted.name); });
    run.nextWanted = 0;
    SendNextWanted();
    return;
  }
  const std::size_t end = std::min(run.wanted.size(), _from + Encoding::NODE_ASKED_ITEMS_MAX);
  Encoding::NodeHave have;
  for (std::size_t index = _from; index != end; ++index)
  {
    have.items.push_back(run.wanted[index].name);
  }
  Send(run.backup, have, {},
       [this, _from, end](Encoding::NodeAnswer&& _answer)
       {
         const auto* told = std::get_if<Encoding::NodeHaveAnswer>(&_answer);
         if (told == nullptr || told->isThere.size() != end - _from)
         {
           Fail(BackupTrouble::Damaged);
           return;
         }
         std::set<NodeItemName>& seen = m_seen[NameOfNode(m_run->backup)];
         if (seen.size() > BACKUP_SEEN_NAMES_MAX)
         {
           seen.clear(); // it is asked again, which costs questions and nothing else
         }
         for (std::size_t index = _from; index != end; ++index)
         {
           if (told->isThere[index - _from])
           {
             seen.insert(m_run->wanted[index].name);
           }
         }
         AskWhatIsThere(end);
       });
}

void Backup::SendNextWanted() noexcept
{
  if (!m_run)
  {
    return;
  }
  Run& run = *m_run;
  if (run.nextWanted >= run.wanted.size())
  {
    if (run.cursor.section == Encoding::BackupSection::End)
    {
      SignManifest();
    }
    else
    {
      ReadPart();
    }
    return;
  }
  const auto sent = [this]
  {
    m_seen[NameOfNode(m_run->backup)].insert(m_run->wanted[m_run->nextWanted].name);
    ++m_run->nextWanted;
    SendNextWanted();
  };
  Wanted& wanted = run.wanted[run.nextWanted];
  if (!wanted.bytes.empty())
  {
    SendItem(run.backup, wanted.name, std::move(wanted.bytes), sent);
    return;
  }
  ReadItem({}, sent);
}

void Backup::ReadItem(std::vector<std::uint8_t>&& _read, OnDone&& _onDone) noexcept
{
  if (!m_run)
  {
    return;
  }
  const NodeItemName name = m_run->wanted[m_run->nextWanted].name;
  const auto offsetBytes = static_cast<std::uint32_t>(_read.size());
  AskStore(Encoding::AskBackupItem{.kind = name.kind, .name = name.name, .offsetBytes = offsetBytes},
           [this, name, read = std::move(_read), onDone = std::move(_onDone)](Encoding::BackupAnswer&& _answer) mutable
           {
             auto* piece = std::get_if<Encoding::BackupItemPiece>(&_answer);
             if (piece == nullptr)
             {
               Fail(BackupTrouble::StoreFailed);
               return;
             }
             if (piece->itemBytes == 0)
             {
               // The store dropped it since it listed it. It is in no manifest's promise by its name, and a restore
               // says what is missing; the next backup lists what is there then.
               ++m_run->nextWanted;
               SendNextWanted();
               return;
             }
             read.insert(read.end(), piece->bytes.begin(), piece->bytes.end());
             if (read.size() < piece->itemBytes)
             {
               ReadItem(std::move(read), std::move(onDone));
               return;
             }
             SendItem(m_run->backup, name, std::move(read), std::move(onDone));
           });
}

void Backup::SendItem(const Encoding::NamedNode& _node, const NodeItemName& _name, std::vector<std::uint8_t>&& _bytes,
                      OnDone&& _onDone) noexcept
{
  const auto bytes = std::make_shared<const std::vector<std::uint8_t>>(std::move(_bytes));
  const std::size_t pieceCount = (bytes->size() / Encoding::NODE_PIECE_BYTES_MAX) + 1;
  PutPiece(_node, _name, bytes, 0, (pieceCount * 2) + 2, std::move(_onDone));
}

void Backup::PutPiece(const Encoding::NamedNode& _node, const NodeItemName& _name,
                      const std::shared_ptr<const std::vector<std::uint8_t>>& _bytes, std::uint32_t _offsetBytes, std::size_t _triesLeft,
                      OnDone&& _onDone) noexcept
{
  const auto itemBytes = static_cast<std::uint32_t>(_bytes->size());
  const std::size_t pieceBytes = std::min<std::size_t>(itemBytes - _offsetBytes, Encoding::NODE_PIECE_BYTES_MAX);
  const auto first = _bytes->begin() + _offsetBytes;
  const Encoding::NodePut put{
    .item = _name, .itemBytes = itemBytes, .offsetBytes = _offsetBytes, .bytes = {first, first + static_cast<std::ptrdiff_t>(pieceBytes)}};
  Send(
    _node, put, *_bytes,
    [this, _node, _name, _bytes, _offsetBytes, _triesLeft, itemBytes, onDone = std::move(_onDone)](Encoding::NodeAnswer&& _answer) mutable
    {
      const auto* told = std::get_if<Encoding::NodePutAnswer>(&_answer);
      if (told == nullptr)
      {
        Fail(BackupTrouble::Damaged);
        return;
      }
      if (told->status == NodeStatus::Done && told->nextOffsetBytes == itemBytes)
      {
        // The node says it is kept. It is believed once it has given every byte back.
        ReadBack(_node, _name, _bytes, 0, std::move(onDone));
        return;
      }
      // It may have pieces from an earlier try, and says where to go on.
      const bool isGoingOn = (told->status == NodeStatus::Done || told->status == NodeStatus::OutOfPlace) && _triesLeft != 0 &&
                             told->nextOffsetBytes < itemBytes && told->nextOffsetBytes % Encoding::NODE_PIECE_BYTES_MAX == 0 &&
                             (told->status == NodeStatus::OutOfPlace || told->nextOffsetBytes > _offsetBytes);
      if (!isGoingOn)
      {
        Fail(told->status == NodeStatus::Done || told->status == NodeStatus::OutOfPlace ? BackupTrouble::Damaged : TroubleOf(told->status));
        return;
      }
      PutPiece(_node, _name, _bytes, told->nextOffsetBytes, _triesLeft - 1, std::move(onDone));
    });
}

void Backup::ReadBack(const Encoding::NamedNode& _node, const NodeItemName& _name,
                      const std::shared_ptr<const std::vector<std::uint8_t>>& _bytes, std::uint32_t _offsetBytes, OnDone&& _onDone) noexcept
{
  Send(_node, Encoding::NodeGet{.item = _name, .offsetBytes = _offsetBytes}, {},
       [this, _node, _name, _bytes, _offsetBytes, onDone = std::move(_onDone)](Encoding::NodeAnswer&& _answer) mutable
       {
         const auto* told = std::get_if<Encoding::NodeGetAnswer>(&_answer);
         const std::size_t leftBytes = _bytes->size() - _offsetBytes;
         const bool isSame = told != nullptr && told->status == NodeStatus::Done && told->itemBytes == _bytes->size() &&
                             !told->bytes.empty() && told->bytes.size() <= leftBytes &&
                             std::equal(told->bytes.begin(), told->bytes.end(), _bytes->begin() + _offsetBytes);
         if (!isSame)
         {
           Fail(BackupTrouble::Damaged);
           return;
         }
         const auto nextOffsetBytes = static_cast<std::uint32_t>(_offsetBytes + told->bytes.size());
         if (nextOffsetBytes < _bytes->size())
         {
           ReadBack(_node, _name, _bytes, nextOffsetBytes, std::move(onDone));
           return;
         }
         onDone();
       });
}

void Backup::SignManifest() noexcept
{
  if (!m_run)
  {
    return;
  }
  struct Made
  {
    Encoding::BackupHead head;
    std::vector<std::uint8_t> manifest;
    Encoding::BackupBook book;
    std::optional<std::vector<std::uint8_t>> locks; // the record of the recovery key's locks the manifest names
  };
  const auto made = std::make_shared<Made>();
  const std::uint64_t number = m_run->number;
  m_parts.committer.Commit(
    [this, number, made](const Encoding::ChainPlace& _place) -> std::optional<CommitPlan>
    {
      if (!IsRun(number))
      {
        return std::nullopt;
      }
      Run& run = *m_run;
      const Crypto::Hash256& self = m_parts.identity.Self();
      std::ranges::sort(run.objects, {}, &Encoding::BackedObject::object);
      std::ranges::sort(run.chains, {}, &Encoding::BackedChainEnd::device);
      // The manifest's link follows the end of this device's chain as the store listed it, or a device that comes back
      // could not take the link: nothing a node holds would lead up to it (BrokerCore/Restoring.h). If the device wrote
      // since the listing, this backup is given up and the next one lists again.
      const auto own = std::ranges::find(run.chains, self, &Encoding::BackedChainEnd::device);
      const Encoding::ItemLink listedEnd = own == run.chains.end() ? Encoding::ItemLink{} : own->end;
      if (listedEnd != Encoding::ItemLink{.number = _place.number - 1, .hash = _place.previous})
      {
        Fail(BackupTrouble::Changing);
        return std::nullopt;
      }
      // A key event that came after they were read is on no node. Named here, it would leave this backup incomplete.
      std::set<Crypto::Hash256> read;
      for (const Encoding::SignedRecord& event : run.events)
      {
        read.insert(Crypto::HashOf(Crypto::HashKind::KeyEvent, event.record));
      }
      if (!std::ranges::all_of(run.frontier, [&read](const Crypto::Hash256& _name) { return read.contains(_name); }))
      {
        Fail(BackupTrouble::Changing);
        return std::nullopt;
      }
      made->book = m_book;
      made->book.generation += 1;
      // The recovery key's locks as this device holds them now go with this manifest and are named in it (ADR-137):
      // what a machine that comes back takes for this device's locks is what this device signed for.
      made->locks = m_parts.recoveryKey != nullptr ? m_parts.recoveryKey->LocksForBackup() : std::nullopt;
      std::vector<Crypto::Hash256> lockRecords;
      if (made->locks)
      {
        lockRecords.push_back(Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, *made->locks));
      }
      auto manifest = Encoding::WriteBackupRecord(Encoding::BackupManifest{.device = self,
                                                                           .generation = made->book.generation,
                                                                           .previous = m_book.lastManifest,
                                                                           .place = _place,
                                                                           .takenAtNanoseconds = m_parts.identity.clock.NowNanoseconds(),
                                                                           .logFrontier = run.frontier,
                                                                           .credentialLists = run.credentialLists,
                                                                           .chains = run.chains,
                                                                           .objects = run.objects,
                                                                           .lockRecords = std::move(lockRecords),
                                                                           .suspensionLists = run.suspensionLists});
      if (!manifest)
      {
        Fail(BackupTrouble::TooLarge);
        return std::nullopt;
      }
      const Crypto::Hash256 name = Encoding::NameOfNodeItem(NodeItemKind::Record, *manifest);
      made->book.lastManifest = name;
      made->manifest = std::move(*manifest);
      made->head = {
        .device = self,
        .generation = made->book.generation,
        .entry = {.number = _place.number, .kind = Encoding::LinkKind::BackupManifest, .item = name, .previous = _place.previous},
        .signatures = m_parts.identity.signer->Sign(Encoding::LinkOf(self, _place, Encoding::LinkKind::BackupManifest, name))};
      auto book = Encoding::WriteBackupBook(made->book);
      if (!book)
      {
        Fail(BackupTrouble::StoreFailed);
        return std::nullopt;
      }
      // The manifest takes a number on this device's chain, and the book says so in the same step: a number is never
      // used twice, whatever is cut off after this.
      CommitPlan plan{.entries = {}, .item = Encoding::LinkedItem{.kind = Encoding::LinkKind::BackupManifest, .name = name}};
      plan.entries.emplace_back(Encoding::CommitLink{.device = self, .entry = made->head.entry});
      plan.entries.emplace_back(Encoding::CommitSignatures{made->head.signatures});
      plan.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_BACKUP_BOOK, .bytes = std::move(*book)}});
      return plan;
    },
    [this, number, made](CommitEnd&& _end)
    {
      if (!IsRun(number))
      {
        return;
      }
      if (PCode::EffectOf(_end.outcome) != PCode::Effect::Done)
      {
        Fail(BackupTrouble::StoreFailed);
        return;
      }
      m_book.generation = made->book.generation;
      m_book.lastManifest = made->book.lastManifest;
      Publish(std::move(made->head), std::move(made->manifest), std::move(made->locks));
    });
}

void Backup::Publish(Encoding::BackupHead&& _head, std::vector<std::uint8_t>&& _manifest,
                     std::optional<std::vector<std::uint8_t>>&& _locks) noexcept
{
  if (!m_run)
  {
    return;
  }
  // First the recovery key's private half, locked, as the manifest names it: a manifest never reaches a node before
  // what it names (ADR-083), and a backup that nobody can open once every device is gone is not finished (ADR-136).
  // Only the backup node is sent it, and it is the same item every time until a lock changes.
  std::optional<std::vector<std::uint8_t>> locks = std::move(_locks);
  if (!locks)
  {
    PublishManifest(std::move(_head), std::move(_manifest));
    return;
  }
  const NodeItemName locksName{.kind = NodeItemKind::RecoveryKeyLocks,
                               .name = Encoding::NameOfNodeItem(NodeItemKind::RecoveryKeyLocks, *locks)};
  auto rest = std::make_shared<std::pair<Encoding::BackupHead, std::vector<std::uint8_t>>>(std::move(_head), std::move(_manifest));
  SendItem(m_run->backup, locksName, std::move(*locks), [this, rest] { PublishManifest(std::move(rest->first), std::move(rest->second)); });
}

void Backup::PublishManifest(Encoding::BackupHead&& _head, std::vector<std::uint8_t>&& _manifest) noexcept
{
  if (!m_run)
  {
    return;
  }
  auto head = Encoding::WriteBackupHead(_head);
  if (!head)
  {
    Fail(BackupTrouble::StoreFailed);
    return;
  }
  const NodeItemName manifestName{.kind = NodeItemKind::Record, .name = _head.entry.item};
  const NodeItemName headName{.kind = NodeItemKind::Head, .name = Encoding::NameOfNodeItem(NodeItemKind::Head, *head)};
  const std::uint64_t generation = _head.generation;
  // The manifest, and only once it was read back its head; the checkpoint last, so that it never says more than the
  // backup node holds.
  SendItem(m_run->backup, manifestName, std::move(_manifest),
           [this, headName, generation, head = std::move(*head)]() mutable
           {
             std::vector<std::uint8_t> copy = head;
             SendItem(m_run->backup, headName, std::move(copy),
                      [this, headName, generation, head = std::move(head)]() mutable
                      {
                        if (!m_run->checkpoint)
                        {
                          Finish(generation);
                          return;
                        }
                        SendItem(*m_run->checkpoint, headName, std::move(head), [this, generation] { Finish(generation); });
                      });
           });
}

void Backup::Finish(std::uint64_t _generation) noexcept
{
  Encoding::BackupBook book = m_book;
  book.doneGeneration = _generation;
  book.doneAtNanoseconds = m_parts.identity.clock.NowNanoseconds();
  m_run.reset();
  m_hasFailed = false;
  m_trouble = BackupTrouble::None;
  m_nextRunNanoseconds = m_parts.port.MonotonicNanoseconds() + BACKUP_EVERY_NANOSECONDS;
  // If this is lost in a crash, the screen shows the backup before as the last: older than it is, never newer.
  Keep(std::move(book), [](bool /*_isKept*/) {});
}

} // namespace Neuron::BrokerCore
