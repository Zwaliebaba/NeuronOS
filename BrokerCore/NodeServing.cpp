// BrokerCore/NodeServing.cpp
#include "pch.h"
#include "BrokerCore/NodeServing.h"
#include "BrokerCore/BackupEgress.h"
#include "Crypto/ConstantTime.h"
#include "Crypto/HashKind.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/RecoveryNumbers.h"
#include "Rules/KeyEvent.h"
#include "Rules/KeyEventLog.h"

#include <algorithm>
#include <iterator>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using Encoding::NodeStatus;
using Encoding::RecordVerdict;

[[nodiscard]] Crypto::Hash256 NameOfEvent(const Encoding::SignedRecord& _event) noexcept
{
  return Crypto::HashOf(Crypto::HashKind::KeyEvent, _event.record);
}

/// A suspension is signed with a working key, whose certificates a node does not hold, and it says nothing a node asks
/// about: a node serves a machine until its removal.
[[nodiscard]] bool IsSuspension(const Encoding::SignedRecord& _event) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event.record);
  return event && std::holds_alternative<Encoding::SuspendDevice>(event->body);
}

static_assert(Rules::KEY_EVENT_LAYER_COUNT == Encoding::NODE_LOG_LAYER_COUNT);

/// Hands the variant's value to `_fn`, whatever its kind is. std::visit may throw, and nothing here does.
template <class Variant, class Fn, std::size_t... Kinds>
void ForKind(Variant& _variant, Fn&& _fn, std::index_sequence<Kinds...> /*_kinds*/) noexcept
{
  const auto apply = [&_fn](auto* _kind)
  {
    if (_kind != nullptr)
    {
      _fn(*_kind);
    }
  };
  (apply(std::get_if<Kinds>(&_variant)), ...);
}

/// What the store answered, as the machine is told it, if it is the answer to what the machine asked.
[[nodiscard]] std::optional<Encoding::NodeAnswer> AnswerOf(Encoding::NodeStoreAnswer&& _answer) noexcept
{
  struct Maker
  {
    std::optional<Encoding::NodeAnswer> operator()(Encoding::NodeHaveAnswer& _have) const
    {
      return std::move(_have);
    }
    std::optional<Encoding::NodeAnswer> operator()(Encoding::NodePutAnswer& _put) const
    {
      return _put;
    }
    std::optional<Encoding::NodeAnswer> operator()(Encoding::NodeGetAnswer& _get) const
    {
      return std::move(_get);
    }
    std::optional<Encoding::NodeAnswer> operator()(Encoding::NodeListAnswer& _list) const
    {
      return std::move(_list);
    }
    std::optional<Encoding::NodeAnswer> operator()(Encoding::NodeLogKept& /*_kept*/) const
    {
      return std::nullopt;
    }
    std::optional<Encoding::NodeAnswer> operator()(Encoding::NodeLogReadAnswer& _read) const
    {
      return std::move(_read);
    }
    std::optional<Encoding::NodeAnswer> operator()(Encoding::NodeUsedAnswer& /*_used*/) const
    {
      return std::nullopt; // how much a machine has used is the node's person's to see, and no machine's
    }
  };
  std::optional<Encoding::NodeAnswer> made;
  ForKind(
    _answer, [&made](auto& _one) { made = Maker{}(_one); }, std::make_index_sequence<std::variant_size_v<Encoding::NodeStoreAnswer>>{});
  return made;
}

} // namespace

NodeServing::NodeServing(const Crypto::Hash256& _node) noexcept
  : m_node(_node)
{
}

void NodeServing::SetList(std::span<const Encoding::ServedMachine> _list) noexcept
{
  m_list.clear();
  std::set<Crypto::Hash256> named;
  for (const Encoding::ServedMachine& entry : _list)
  {
    const auto name = Encoding::NameOf(entry.keys);
    if (!name || m_list.size() >= Encoding::SERVED_MACHINES_MAX)
    {
      continue;
    }
    m_list.emplace(*name, entry);
    named.insert(entry.holding);
  }
  // A holding that left the list is served to nobody, whatever was under way.
  for (auto holding = m_holdings.begin(); holding != m_holdings.end();)
  {
    if (named.contains(holding->first))
    {
      ++holding;
      continue;
    }
    for (const Waiting& waiting : holding->second->waiting)
    {
      End(waiting.token);
    }
    holding = m_holdings.erase(holding);
  }
  std::erase_if(m_readers, [&named](const auto& _reader) { return !named.contains(_reader.second.holding); });
  for (const Crypto::Hash256& name : named)
  {
    auto& holding = m_holdings[name];
    if (holding == nullptr)
    {
      holding = std::make_unique<Holding>(name, ++m_lifeCount);
      ReadOn(name, *holding);
    }
  }
}

const Encoding::ServedMachine* NodeServing::FindEntry(const Crypto::Hash256& _machine) const noexcept
{
  const auto found = m_list.find(_machine);
  return found == m_list.end() ? nullptr : &found->second;
}

NodeServing::Holding* NodeServing::FindHolding(const Crypto::Hash256& _holding) noexcept
{
  const auto found = m_holdings.find(_holding);
  return found == m_holdings.end() ? nullptr : found->second.get();
}

const KeyLog* NodeServing::LogOf(const Crypto::Hash256& _holding) const noexcept
{
  const auto found = m_holdings.find(_holding);
  return found == m_holdings.end() || !found->second->isRead ? nullptr : &found->second->log;
}

bool NodeServing::IsListed(const Crypto::Hash256& _machine) const noexcept
{
  return m_list.contains(_machine);
}

bool NodeServing::IsReader(const Crypto::Hash256& _machine, std::uint64_t _nowNanoseconds) noexcept
{
  const auto reader = m_readers.find(_machine);
  if (reader == m_readers.end())
  {
    return false;
  }
  if (!IsStillGood(_machine, reader->second, _nowNanoseconds))
  {
    m_readers.erase(reader);
    return false;
  }
  return true;
}

void NodeServing::Forget(const Crypto::Hash256& _machine) noexcept
{
  m_readers.erase(_machine);
  // And what it asked while a log was being read, a permission among it: nobody is there to be answered.
  for (auto& [name, holding] : m_holdings)
  {
    std::erase_if(holding->waiting,
                  [this, &_machine](const Waiting& _waiting)
                  {
                    if (_waiting.machine != _machine)
                    {
                      return false;
                    }
                    End(_waiting.token);
                    return true;
                  });
  }
}

std::vector<NodeServing::StoreCall> NodeServing::TakeStoreCalls() noexcept
{
  return std::exchange(m_calls, {});
}

std::vector<NodeServing::Answer> NodeServing::TakeAnswers() noexcept
{
  return std::exchange(m_answers, {});
}

void NodeServing::End(std::uint64_t _token) noexcept
{
  m_answers.push_back({.token = _token, .answer = std::nullopt});
}

void NodeServing::Give(std::uint64_t _token, Encoding::NodeAnswer&& _answer) noexcept
{
  m_answers.push_back({.token = _token, .answer = std::move(_answer)});
}

void NodeServing::CallStore(Open&& _open, Encoding::NodeStoreCall&& _call) noexcept
{
  const std::uint64_t call = ++m_callCount;
  if (const Holding* holding = FindHolding(_open.holding))
  {
    _open.life = holding->life;
  }
  m_open.emplace(call, std::move(_open));
  m_calls.push_back({.call = call, .request = std::move(_call)});
}

void NodeServing::ReadOn(const Crypto::Hash256& _holdingName, Holding& _holding) noexcept
{
  _holding.isReading = true;
  CallStore(
    {.holding = _holdingName, .token = std::nullopt, .verdicts = {}, .keptNames = {}, .spent = {}, .isStartRead = true, .isKeepLog = false},
    Encoding::NodeStoreReadLog{.holding = _holdingName, .after = _holding.lastRead});
}

bool NodeServing::IsReadOrWaits(const Crypto::Hash256& _holdingName, Holding& _holding, Waiting& _asked) noexcept
{
  if (_holding.isRead)
  {
    return true;
  }
  if (_holding.waiting.size() >= NODE_WAITING_MAX)
  {
    End(_asked.token);
    return false;
  }
  _holding.waiting.push_back(std::move(_asked));
  if (!_holding.isReading)
  {
    ReadOn(_holdingName, _holding); // an earlier try failed
  }
  return false;
}

void NodeServing::Ask(std::uint64_t _token, const Crypto::Hash256& _machine, Encoding::NodeRequest&& _request,
                      std::uint64_t _nowNanoseconds) noexcept
{
  Serve({.token = _token, .machine = _machine, .request = std::move(_request), .nowNanoseconds = _nowNanoseconds});
}

void NodeServing::Serve(Waiting&& _asked) noexcept
{
  if (const Encoding::ServedMachine* entry = FindEntry(_asked.machine))
  {
    Holding* holding = FindHolding(entry->holding);
    if (holding == nullptr)
    {
      End(_asked.token);
      return;
    }
    if (!IsReadOrWaits(entry->holding, *holding, _asked))
    {
      return;
    }
    if (entry->right != Encoding::MachineRight::Read)
    {
      ServeWriter(*entry, *holding, std::move(_asked));
    }
    else if (_asked.nowNanoseconds < entry->untilNanoseconds)
    {
      ServeReading(entry->holding, std::move(_asked));
    }
    else
    {
      End(_asked.token);
    }
    return;
  }
  if (std::holds_alternative<Encoding::NodeShowPermit>(_asked.request))
  {
    ShowPermit(std::move(_asked));
    return;
  }
  if (std::holds_alternative<Encoding::NodeShowProof>(_asked.request))
  {
    ShowProof(std::move(_asked));
    return;
  }
  const auto reader = m_readers.find(_asked.machine);
  if (reader == m_readers.end())
  {
    End(_asked.token);
    return;
  }
  if (!IsStillGood(_asked.machine, reader->second, _asked.nowNanoseconds))
  {
    m_readers.erase(reader);
    End(_asked.token);
    return;
  }
  ServeReading(reader->second.holding, std::move(_asked));
}

void NodeServing::ServeWriter(const Encoding::ServedMachine& _entry, Holding& _holding, Waiting&& _asked) noexcept
{
  // A removal is signed by a root key: only whoever holds one can turn this against a device that is still yours.
  if (IsRemovedDevice(_holding.log, _asked.machine))
  {
    End(_asked.token);
    return;
  }
  const bool isCheckpoint = _entry.right == Encoding::MachineRight::Checkpoint;
  const auto mayHold = [isCheckpoint](const Encoding::NodeItemName& _item)
  { return !isCheckpoint || _item.kind == Encoding::NodeItemKind::Head; };
  Open open{.holding = _entry.holding,
            .token = _asked.token,
            .verdicts = {},
            .keptNames = {},
            .spent = {},
            .isStartRead = false,
            .isKeepLog = false};
  if (auto* have = std::get_if<Encoding::NodeHave>(&_asked.request))
  {
    CallStore(std::move(open),
              Encoding::NodeStoreHave{.holding = _entry.holding, .sender = _asked.machine, .items = std::move(have->items)});
  }
  else if (auto* put = std::get_if<Encoding::NodePut>(&_asked.request))
  {
    if (!mayHold(put->item))
    {
      Give(_asked.token, Encoding::NodePutAnswer{.status = NodeStatus::NotAllowed, .nextOffsetBytes = 0});
      return;
    }
    CallStore(
      std::move(open),
      Encoding::NodeStorePut{.holding = _entry.holding, .sender = _asked.machine, .roomBytes = _entry.roomBytes, .put = std::move(*put)});
  }
  else if (const auto* get = std::get_if<Encoding::NodeGet>(&_asked.request))
  {
    if (!mayHold(get->item))
    {
      Give(_asked.token, Encoding::NodeGetAnswer{.status = NodeStatus::NotAllowed, .itemBytes = 0, .bytes = {}});
      return;
    }
    CallStore(std::move(open), Encoding::NodeStoreGet{.holding = _entry.holding, .sender = _asked.machine, .get = *get});
  }
  else if (const auto* log = std::get_if<Encoding::NodeLogPut>(&_asked.request))
  {
    PutLog(_entry.holding, _holding, _asked.token, *log);
  }
  else if (std::holds_alternative<Encoding::NodeList>(_asked.request))
  {
    // A list would name what the other machines sent.
    Give(_asked.token, Encoding::NodeListAnswer{.status = NodeStatus::NotAllowed, .names = {}, .isLast = false});
  }
  else if (std::holds_alternative<Encoding::NodeLogRead>(_asked.request))
  {
    Give(_asked.token, Encoding::NodeLogReadAnswer{.status = NodeStatus::NotAllowed, .events = {}, .isLast = false});
  }
  else
  {
    End(_asked.token);
  }
}

void NodeServing::ServeReading(const Crypto::Hash256& _holdingName, Waiting&& _asked) noexcept
{
  Open open{
    .holding = _holdingName, .token = _asked.token, .verdicts = {}, .keptNames = {}, .spent = {}, .isStartRead = false, .isKeepLog = false};
  if (const auto* get = std::get_if<Encoding::NodeGet>(&_asked.request))
  {
    CallStore(std::move(open), Encoding::NodeStoreGet{.holding = _holdingName, .sender = std::nullopt, .get = *get});
  }
  else if (const auto* list = std::get_if<Encoding::NodeList>(&_asked.request))
  {
    CallStore(std::move(open), Encoding::NodeStoreList{.holding = _holdingName, .list = *list});
  }
  else if (const auto* read = std::get_if<Encoding::NodeLogRead>(&_asked.request))
  {
    CallStore(std::move(open), Encoding::NodeStoreReadLog{.holding = _holdingName, .after = read->after});
  }
  else
  {
    // Whoever reads writes nothing, and one that tries is not one this node goes on talking to.
    End(_asked.token);
  }
}

bool NodeServing::IsStillGood(const Crypto::Hash256& _machine, Reader& _reader, std::uint64_t _nowNanoseconds) noexcept
{
  const Holding* holding = FindHolding(_reader.holding);
  if (holding == nullptr || !holding->isRead || _nowNanoseconds >= _reader.expiresAtNanoseconds)
  {
    return false;
  }
  if (holding->life == _reader.life && holding->log.Revision() == _reader.revision)
  {
    return true;
  }
  // The log is another one than the permission was judged against: a removal may have come since.
  const auto permit = Encoding::ReadBackupPermit(_reader.permit);
  const PermitAsked asked{
    .permit = _reader.permit, .signatures = _reader.signatures, .node = m_node, .reader = _machine, .nowNanoseconds = _nowNanoseconds};
  if (!permit || JudgePermit(holding->log, *permit, asked) != PermitVerdict::Taken)
  {
    return false;
  }
  _reader.life = holding->life;
  _reader.revision = holding->log.Revision();
  return true;
}

void NodeServing::ShowProof(Waiting&& _asked) noexcept
{
  const auto* shown = std::get_if<Encoding::NodeShowProof>(&_asked.request);
  if (shown == nullptr)
  {
    return;
  }
  // Every identity on the list is worked out and compared, whichever fits, and each comparison takes the same time
  // wherever the bytes differ: how long this takes says nothing of which identities are here or how near a guess was.
  // The list holds at most SERVED_MACHINES_MAX entries, so that is the bound. Two entries of one holding compare twice.
  std::optional<Crypto::Hash256> identity;
  for (const auto& [name, entry] : m_list)
  {
    const Crypto::Hash256 proof = Encoding::RecoveryProofOf(Encoding::IdentityNumberOf(entry.holding), m_node, _asked.machine);
    if (Crypto::ConstantTimeEqual(proof, shown->proof))
    {
      identity = entry.holding;
    }
  }
  Holding* holding = identity ? FindHolding(*identity) : nullptr;
  if (!identity || holding == nullptr)
  {
    End(_asked.token); // as for any machine the node does not serve
    return;
  }
  // From here the machine has shown that it knows the number. The root keys are of the holding's log, so it is read first.
  const Crypto::Hash256 holdingName = *identity;
  const std::uint64_t token = _asked.token;
  if (!IsReadOrWaits(holdingName, *holding, _asked))
  {
    return;
  }
  // The name, and the public halves of the root keys that stand. It is no reader by this, and what it may read is the
  // permission's to say.
  Encoding::NodeProofAnswer answer{.identity = holdingName, .rootKeys = {}};
  for (const Crypto::Hash256& rootKey : holding->log.Judged().rootKeys)
  {
    const Encoding::KeyGroup* keys = rootKey == Crypto::Hash256{} ? nullptr : holding->log.FindRootKey(rootKey);
    if (keys != nullptr && answer.rootKeys.size() < Encoding::RECOVERY_ROOT_KEYS_MAX)
    {
      answer.rootKeys.push_back(*keys);
    }
  }
  Give(token, std::move(answer));
}

void NodeServing::ShowPermit(Waiting&& _asked) noexcept
{
  const auto* shownPermit = std::get_if<Encoding::NodeShowPermit>(&_asked.request);
  if (shownPermit == nullptr)
  {
    return;
  }
  const Encoding::NodeShowPermit& shown = *shownPermit;
  const auto permit = Encoding::ReadBackupPermit(shown.permit);
  const PermitAsked asked{.permit = shown.permit,
                          .signatures = shown.signatures,
                          .node = m_node,
                          .reader = _asked.machine,
                          .nowNanoseconds = _asked.nowNanoseconds};
  Holding* holding = permit && PermitFor(*permit, asked) != nullptr ? FindHolding(permit->identity) : nullptr;
  if (holding == nullptr)
  {
    End(_asked.token);
    return;
  }
  const Crypto::Hash256 holdingName = permit->identity;
  if (!IsReadOrWaits(holdingName, *holding, _asked))
  {
    return;
  }
  NodeStatus status = NodeStatus::Done;
  switch (JudgePermit(holding->log, *permit, asked))
  {
  case PermitVerdict::Unknown:
    End(_asked.token);
    return;
  case PermitVerdict::TimeWrong:
    status = NodeStatus::TimeWrong;
    break;
  case PermitVerdict::Contested:
    status = NodeStatus::Contested;
    break;
  case PermitVerdict::LogAtFault:
    status = NodeStatus::NotAllowed;
    break;
  case PermitVerdict::Taken:
    // Those whose time is over or whose permission the log has turned against hold no place.
    std::erase_if(m_readers, [this, &_asked](auto& _reader) { return !IsStillGood(_reader.first, _reader.second, _asked.nowNanoseconds); });
    if (m_readers.size() >= NODE_READERS_MAX && !m_readers.contains(_asked.machine))
    {
      status = NodeStatus::Busy;
      break;
    }
    m_readers[_asked.machine] = {.holding = holdingName,
                                 .permit = shown.permit,
                                 .signatures = shown.signatures,
                                 .expiresAtNanoseconds = permit->expiresAtNanoseconds,
                                 .life = holding->life,
                                 .revision = holding->log.Revision()};
    break;
  }
  if (status != NodeStatus::Done)
  {
    m_readers.erase(_asked.machine);
  }
  Give(_asked.token, Encoding::NodePermitAnswer{.status = status, .nodeTimeNanoseconds = _asked.nowNanoseconds});
}

void NodeServing::PutLog(const Crypto::Hash256& _holdingName, Holding& _holding, std::uint64_t _token,
                         const Encoding::NodeLogPut& _put) noexcept
{
  if (_holding.isKeeping)
  {
    // One at a time: what is on its way to the store decides what the next one still has to bring.
    Give(_token, Encoding::NodeLogPutAnswer{.status = NodeStatus::Busy, .verdicts = {}});
    return;
  }
  std::vector<Encoding::SignedRecord> offered;
  std::vector<std::size_t> places;
  std::vector<RecordVerdict> verdicts(_put.events.size(), RecordVerdict::Spent);
  for (std::size_t index = 0; index < _put.events.size(); ++index)
  {
    if (!IsSuspension(_put.events[index]))
    {
      offered.push_back(_put.events[index]);
      places.push_back(index);
    }
  }
  const std::vector<RecordVerdict> taken = _holding.log.TakeEvents(offered);
  Encoding::NodeStoreKeepLog keep{.holding = _holdingName, .events = {}, .layers = {}, .dropped = {}};
  std::vector<Crypto::Hash256> names;
  for (std::size_t index = 0; index < offered.size(); ++index)
  {
    verdicts[places[index]] = taken[index];
    const Crypto::Hash256 name = NameOfEvent(offered[index]);
    if (taken[index] == RecordVerdict::Taken && !_holding.kept.contains(name) && std::ranges::find(names, name) == names.end())
    {
      names.push_back(name);
      keep.layers.push_back(LayerOfKeyEvent(offered[index]));
      keep.events.push_back(std::move(offered[index]));
    }
  }
  KeyLog::SpentEvents spent = _holding.log.TakeSpentEvents(Encoding::NODE_DROPPED_EVENTS_MAX);
  std::ranges::copy_if(spent.names, std::back_inserter(keep.dropped),
                       [&_holding](const Crypto::Hash256& _name) { return _holding.kept.contains(_name); });
  if (keep.events.empty() && keep.dropped.empty())
  {
    Give(_token, Encoding::NodeLogPutAnswer{.status = NodeStatus::Done, .verdicts = std::move(verdicts)});
    return;
  }
  _holding.isKeeping = true;
  CallStore({.holding = _holdingName,
             .token = _token,
             .verdicts = std::move(verdicts),
             .keptNames = std::move(names),
             .spent = std::move(spent),
             .isStartRead = false,
             .isKeepLog = true},
            std::move(keep));
}

void NodeServing::OnLogKept(Holding& _holding, Open&& _open, bool _isKept, NodeStatus _status) noexcept
{
  _holding.isKeeping = false;
  if (!_open.token)
  {
    return; // never: a log is kept for a request that waits
  }
  if (!_isKept)
  {
    // The log here holds events that the store does not. An event that came later and rests on one of them would be kept
    // without it, and be given up at the next start: a removal that was answered as taken would be gone. So the log is
    // read from the store again, and is never ahead of it.
    Give(*_open.token, Encoding::NodeLogPutAnswer{.status = _status, .verdicts = {}});
    ReadAgain(_open.holding);
    return;
  }
  _holding.kept.insert(_open.keptNames.begin(), _open.keptNames.end());
  for (const Crypto::Hash256& name : _open.spent.names)
  {
    _holding.kept.erase(name);
  }
  Give(*_open.token, Encoding::NodeLogPutAnswer{.status = NodeStatus::Done, .verdicts = std::move(_open.verdicts)});
}

void NodeServing::ReadAgain(const Crypto::Hash256& _holdingName) noexcept
{
  auto& holding = m_holdings[_holdingName];
  std::deque<Waiting> waiting = holding == nullptr ? std::deque<Waiting>{} : std::move(holding->waiting);
  holding = std::make_unique<Holding>(_holdingName, ++m_lifeCount);
  holding->waiting = std::move(waiting);
  ReadOn(_holdingName, *holding);
}

void NodeServing::OnStartRead(const Crypto::Hash256& _holdingName, Holding& _holding, const Encoding::NodeLogReadAnswer* _read) noexcept
{
  _holding.isReading = false;
  if (_read == nullptr || _read->status != NodeStatus::Done || (_read->events.empty() && !_read->isLast))
  {
    // Nobody is served from a log that was not read whole. The next one who asks has it tried again.
    for (const Waiting& waiting : std::exchange(_holding.waiting, {}))
    {
      End(waiting.token);
    }
    return;
  }
  const std::vector<RecordVerdict> verdicts = _holding.log.TakeEvents(_read->events);
  for (std::size_t index = 0; index < _read->events.size(); ++index)
  {
    const Crypto::Hash256 name = NameOfEvent(_read->events[index]);
    _holding.kept.insert(name);
    if (verdicts[index] != RecordVerdict::Taken)
    {
      _holding.log.GiveUp(name); // the store drops it with the next events it keeps
    }
  }
  if (!_read->events.empty())
  {
    _holding.lastRead = NameOfEvent(_read->events.back());
  }
  if (!_read->isLast)
  {
    ReadOn(_holdingName, _holding);
    return;
  }
  _holding.isRead = true;
  for (Waiting& waiting : std::exchange(_holding.waiting, {}))
  {
    Serve(std::move(waiting));
  }
}

void NodeServing::OnStoreAnswer(std::uint64_t _call, std::optional<Encoding::NodeStoreAnswer>&& _answer) noexcept
{
  const auto found = m_open.find(_call);
  if (found == m_open.end())
  {
    return;
  }
  Open open = std::move(found->second);
  m_open.erase(found);
  Holding* holding = FindHolding(open.holding);
  if (holding == nullptr || holding->life != open.life)
  {
    // The holding left the list meanwhile, or came back to it, or its log was read again: the answer is of another log.
    if (open.token)
    {
      End(*open.token);
    }
    return;
  }
  if (open.isStartRead)
  {
    OnStartRead(open.holding, *holding, _answer ? std::get_if<Encoding::NodeLogReadAnswer>(&*_answer) : nullptr);
    return;
  }
  if (open.isKeepLog)
  {
    const auto* kept = _answer ? std::get_if<Encoding::NodeLogKept>(&*_answer) : nullptr;
    const bool isKept = kept != nullptr && kept->status == NodeStatus::Done;
    OnLogKept(*holding, std::move(open), isKept, kept != nullptr && !isKept ? kept->status : NodeStatus::Busy);
    return;
  }
  if (!open.token)
  {
    return; // never: what is neither a first reading nor a keeping was asked for a request that waits
  }
  std::optional<Encoding::NodeAnswer> answer = _answer ? AnswerOf(std::move(*_answer)) : std::nullopt;
  if (!answer)
  {
    End(*open.token);
    return;
  }
  Give(*open.token, std::move(*answer));
}

} // namespace Neuron::BrokerCore
