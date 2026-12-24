// BrokerCore/NodeHost.cpp
#include "pch.h"
#include "BrokerCore/NodeHost.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/KeptCalls.h"
#include "Encoding/NodeCalls.h"
#include "PCode/Outcome.h"

#include <algorithm>
#include <map>
#include <memory>
#include <expected>
#include <optional>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{
namespace
{

using PCode::Outcome;

/// Room for the largest answer of the node's store, and for what the service call wraps it in.
constexpr std::uint32_t NODE_ANSWER_BYTES_MAX = static_cast<std::uint32_t>(Encoding::NODE_CALL_BYTES_MAX + 4096);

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

} // namespace

NodeHost::NodeHost(Platform::Port& _port, Neighbor& _store, PeerSessions& _sessions, const TrustedClock& _clock,
                   const MachineSigner& _signer, std::span<const Encoding::KnownMachine> _known) noexcept
  : m_port(_port),
    m_store(_store),
    m_sessions(_sessions),
    m_clock(_clock),
    m_signer(_signer),
    m_known(_known.begin(), _known.end()),
    m_serving(_signer.Name())
{
}

void NodeHost::Start() noexcept
{
  auto record = Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ReadKeptValue{Encoding::KEPT_SERVED_MACHINES}});
  m_store.Call(std::move(record).value_or(std::vector<std::uint8_t>{}),
               static_cast<std::uint32_t>(Encoding::SERVED_MACHINES_BYTES_MAX + 4096), Ipc::NO_DEADLINE,
               [this](CallResult&& _result)
               {
                 const auto read = ResultOf<Encoding::KeptValueRead>(std::move(_result));
                 if (!read)
                 {
                   return; // the store is gone or refuses: nobody is served, and the next start asks again
                 }
                 auto served = read->bytes ? Encoding::ReadServedMachines(*read->bytes)
                                           : std::expected<Encoding::ServedMachines, Encoding::EncodingFault>(Encoding::ServedMachines{});
                 if (!served)
                 {
                   return; // a list that does not read serves nobody: serving a guess would be worse
                 }
                 m_isRead = true;
                 Use(std::move(*served));
               });
}

bool NodeHost::IsNode() const noexcept
{
  return m_isRead && !m_served.machines.empty();
}

bool NodeHost::IsSettled() const noexcept
{
  return m_isRead && !m_isKeeping;
}

bool NodeHost::IsLogUnread(const Crypto::Hash256& _holding) const noexcept
{
  return LogOf(_holding) == nullptr && std::ranges::any_of(m_served.machines, [&_holding](const Encoding::ServedMachine& _machine)
                                                           { return _machine.holding == _holding; });
}

void NodeHost::KnowAlso(std::span<const Encoding::KnownMachine> _machines) noexcept
{
  for (const Encoding::KnownMachine& machine : _machines)
  {
    std::erase_if(m_known, [&machine](const Encoding::KnownMachine& _known) { return _known.keys == machine.keys; });
    m_known.push_back(machine);
  }
  TellSessions();
}

void NodeHost::TellSessions() noexcept
{
  // The machines it serves are peers by their keys, as those are that this machine was told of. It dials none of them.
  std::vector<Encoding::KnownMachine> machines = m_known;
  for (const Encoding::ServedMachine& served : m_served.machines)
  {
    if (std::ranges::none_of(machines, [&served](const Encoding::KnownMachine& _known) { return _known.keys == served.keys; }))
    {
      machines.push_back({.keys = served.keys, .address = {}});
    }
  }
  m_sessions.SetMachines(machines);
}

void NodeHost::Use(Encoding::ServedMachines&& _served) noexcept
{
  m_served = std::move(_served);
  TellSessions();
  m_serving.SetList(m_served.machines);
  // Only a node lets a stranger come as far as showing a permission, and a machine that is to become one as far as
  // sending the number of an introduction.
  m_sessions.OpenReading(!m_served.machines.empty() || m_isLettingStrangersIn);
}

void NodeHost::LetStrangersIn(bool _isLet) noexcept
{
  if (m_isLettingStrangersIn != _isLet)
  {
    m_isLettingStrangersIn = _isLet;
    m_sessions.OpenReading(!m_served.machines.empty() || m_isLettingStrangersIn);
  }
}

const Encoding::ServedMachines& NodeHost::Served() const noexcept
{
  return m_served;
}

const KeyLog* NodeHost::LogOf(const Crypto::Hash256& _holding) const noexcept
{
  return m_serving.LogOf(_holding);
}

bool NodeHost::IsReaderKept(const Crypto::Hash256& _machine) const noexcept
{
  return m_keptReaders.contains(_machine);
}

void NodeHost::OnRequest(Session::RequestArrived&& _request, Encoding::PeerBackup&& _asked) noexcept
{
  auto request = Encoding::ReadNodeRequest(_asked.request);
  if (!IsNode() || !request)
  {
    m_sessions.End(_request.exchange);
    return;
  }
  const std::uint64_t token = ++m_askedCount;
  m_asked.emplace(
    token,
    Asked{.exchange = _request.exchange, .peer = _request.peer, .isPermit = std::holds_alternative<Encoding::NodeShowPermit>(*request)});
  m_serving.Ask(token, _request.peer.name, std::move(*request), m_clock.NowNanoseconds());
}

void NodeHost::CallStore(NodeServing::StoreCall&& _call) noexcept
{
  const std::uint64_t call = _call.call;
  auto bytes = Encoding::WriteNodeStoreCall(_call.request);
  auto record = bytes ? Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ServeNode{.call = std::move(*bytes)}})
                      : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(bytes.error()));
  if (!record)
  {
    m_serving.OnStoreAnswer(call, std::nullopt);
    return;
  }
  m_store.Call(std::move(*record), NODE_ANSWER_BYTES_MAX, m_port.MonotonicNanoseconds() + NODE_STORE_CALL_NANOSECONDS,
               [this, call](CallResult&& _result)
               {
                 const auto served = ResultOf<Encoding::NodeServed>(std::move(_result));
                 auto answer = served ? Encoding::ReadNodeStoreAnswer(served->answer)
                                      : std::expected<Encoding::NodeStoreAnswer, Encoding::EncodingFault>(
                                          std::unexpected(Encoding::EncodingFault::Truncated));
                 m_serving.OnStoreAnswer(call, answer ? std::optional(std::move(*answer)) : std::nullopt);
               });
}

void NodeHost::Turn() noexcept
{
  // An answer of the store may make the next call, so this goes on until nothing more comes.
  for (auto calls = m_serving.TakeStoreCalls(); !calls.empty(); calls = m_serving.TakeStoreCalls())
  {
    for (NodeServing::StoreCall& call : calls)
    {
      CallStore(std::move(call));
    }
  }
  for (NodeServing::Answer& answer : m_serving.TakeAnswers())
  {
    const auto asked = m_asked.find(answer.token);
    if (asked == m_asked.end())
    {
      continue;
    }
    auto bytes = answer.answer
                   ? Encoding::WriteNodeAnswer(*answer.answer)
                   : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
    auto record = bytes ? Encoding::WritePeerAnswer(Encoding::PeerBackupAnswer{.answer = std::move(*bytes)})
                        : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(bytes.error()));
    if (!record)
    {
      // Nothing is said, and the connection ends: the machine learns no more than that this end is gone.
      if (asked->second.peer.kind == Session::PeerKind::Reader)
      {
        m_serving.Forget(asked->second.peer.name);
      }
      m_sessions.End(asked->second.exchange);
    }
    else
    {
      if (asked->second.isPermit && asked->second.peer.kind == Session::PeerKind::Reader &&
          m_serving.IsReader(asked->second.peer.name, m_clock.NowNanoseconds()))
      {
        // Its permission was taken: no stranger takes its place among the few that may come, for as long as it holds.
        m_sessions.KeepReader(asked->second.peer.name);
        if (m_keptReaders.insert(asked->second.peer.name).second && m_keptReaders.size() == 1)
        {
          m_nextLookNanoseconds = m_port.MonotonicNanoseconds() + NODE_READER_LOOK_NANOSECONDS;
        }
      }
      m_sessions.Answer(asked->second.exchange, std::move(*record), m_port.MonotonicNanoseconds() + NODE_STORE_CALL_NANOSECONDS);
    }
    m_asked.erase(asked);
  }
  LookAtReaders();
}

void NodeHost::LookAtReaders() noexcept
{
  // A place is held by a permission, not by having had one. When the permission ended, by its time or because the log
  // turned against the key that signed it, or when the machine has gone, the session ends and the place is free: eight
  // machines that once showed something must not keep out the one that restores (ADR-082, point 5).
  const std::uint64_t now = m_clock.NowNanoseconds();
  for (auto reader = m_keptReaders.begin(); reader != m_keptReaders.end();)
  {
    if (m_sessions.IsReaderConnected(*reader) && m_serving.IsReader(*reader, now))
    {
      ++reader;
      continue;
    }
    m_sessions.DismissReader(*reader);
    m_serving.Forget(*reader);
    reader = m_keptReaders.erase(reader);
  }
  m_nextLookNanoseconds = m_keptReaders.empty() ? Platform::WAIT_FOREVER : m_port.MonotonicNanoseconds() + NODE_READER_LOOK_NANOSECONDS;
}

std::uint64_t NodeHost::NextWakeNanoseconds() const noexcept
{
  return m_nextLookNanoseconds;
}

void NodeHost::Ask(std::span<const std::uint8_t> _body, OnAnswer&& _onAnswer) noexcept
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
  if (!m_isRead || m_isKeeping)
  {
    _onAnswer({.outcome = Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  if (std::holds_alternative<Encoding::AskServed>(*request))
  {
    ListServed(std::move(_onAnswer));
    return;
  }
  Encoding::ServedMachines served = m_served;
  const auto nameOf = [](const Encoding::ServedMachine& _machine) { return Encoding::NameOf(_machine.keys).value_or(Crypto::Hash256{}); };
  if (const auto* serve = std::get_if<Encoding::AskServeMachine>(&*request))
  {
    const Crypto::Hash256 name = nameOf(serve->machine);
    std::erase_if(served.machines, [&](const Encoding::ServedMachine& _machine) { return nameOf(_machine) == name; });
    // Its own keys are no other machine's, and a list has room for as many as there are sessions.
    if (name == m_signer.Name() || served.machines.size() >= Encoding::SERVED_MACHINES_MAX)
    {
      _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
      return;
    }
    served.machines.push_back(serve->machine);
    std::ranges::sort(served.machines, {}, nameOf);
    // The sessions know a bounded number of machines by their keys, those it was told of and those it serves together.
    // One more would be on the list and silently no peer.
    const auto isOnlyKnown = [&served](const Encoding::KnownMachine& _known)
    {
      return std::ranges::none_of(served.machines,
                                  [&_known](const Encoding::ServedMachine& _machine) { return _machine.keys == _known.keys; });
    };
    if (served.machines.size() + static_cast<std::size_t>(std::ranges::count_if(m_known, isOnlyKnown)) > Encoding::KNOWN_MACHINES_MAX)
    {
      _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
      return;
    }
  }
  else if (const auto* stop = std::get_if<Encoding::AskStopServing>(&*request))
  {
    if (std::erase_if(served.machines, [&](const Encoding::ServedMachine& _machine) { return nameOf(_machine) == stop->machine; }) == 0)
    {
      _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
      return;
    }
  }
  else
  {
    // What is asked of a device's backup: a machine without an identity has nothing to back up, and names no node.
    _onAnswer(Refused(static_cast<std::uint32_t>(Encoding::ServiceDetail::NobodySitsHere)));
    return;
  }
  Keep(std::move(served), std::move(_onAnswer));
}

void NodeHost::ListServed(OnAnswer&& _onAnswer) noexcept
{
  // The list as it is now, and one question to the store for each holding: how much each of its machines has used.
  // Until every one is answered nothing is said, and if one is not, the list goes without the used room.
  struct Listing
  {
    Encoding::ServedListed listed;
    std::size_t openCount = 0;
    bool hasFailed = false;
    OnAnswer onAnswer;
  };
  const auto listing = std::make_shared<Listing>();
  listing->listed = {.nodeKeys = m_signer.Group(), .served = m_served, .usedBytes = std::vector<std::uint64_t>(m_served.machines.size())};
  listing->onAnswer = std::move(_onAnswer);
  // By holding, each machine's name with its place in the list. The names of a holding come out in ascending order.
  std::map<Crypto::Hash256, std::map<Crypto::Hash256, std::size_t>> placesOf;
  for (std::size_t place = 0; place != m_served.machines.size(); ++place)
  {
    if (const auto name = Encoding::NameOf(m_served.machines[place].keys))
    {
      placesOf[m_served.machines[place].holding].emplace(*name, place);
    }
  }
  if (placesOf.empty())
  {
    listing->onAnswer(Done(listing->listed));
    return;
  }
  listing->openCount = placesOf.size();
  const auto close = [listing](bool _isAnswered)
  {
    listing->hasFailed = listing->hasFailed || !_isAnswered;
    if (--listing->openCount == 0)
    {
      // A store that can't say now must not hide the list: who is served is the node's own knowledge, and its person
      // may want to take a machine off it just then. The used room is then left out, which says "not known".
      if (listing->hasFailed)
      {
        listing->listed.usedBytes.clear();
      }
      listing->onAnswer(Done(listing->listed));
    }
  };
  for (const auto& [holding, places] : placesOf)
  {
    Encoding::NodeStoreUsed used{.holding = holding, .senders = {}};
    std::vector<std::size_t> placeOf;
    for (const auto& [name, place] : places)
    {
      used.senders.push_back(name);
      placeOf.push_back(place);
    }
    auto bytes = Encoding::WriteNodeStoreCall(used);
    auto record = bytes ? Encoding::WriteBrokerToStore(Encoding::BrokerToStore{Encoding::ServeNode{.call = std::move(*bytes)}})
                        : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(bytes.error()));
    if (!record)
    {
      close(false);
      continue;
    }
    m_store.Call(std::move(*record), NODE_ANSWER_BYTES_MAX, m_port.MonotonicNanoseconds() + NODE_STORE_CALL_NANOSECONDS,
                 [listing, close, placeOf = std::move(placeOf)](CallResult&& _result)
                 {
                   const auto served = ResultOf<Encoding::NodeServed>(std::move(_result));
                   const auto answer = served ? Encoding::ReadNodeStoreAnswer(served->answer)
                                              : std::expected<Encoding::NodeStoreAnswer, Encoding::EncodingFault>(
                                                  std::unexpected(Encoding::EncodingFault::Truncated));
                   const auto* told = answer ? std::get_if<Encoding::NodeUsedAnswer>(&*answer) : nullptr;
                   const bool isAnswered =
                     told != nullptr && told->status == Encoding::NodeStatus::Done && told->usedBytes.size() == placeOf.size();
                   for (std::size_t index = 0; isAnswered && index != placeOf.size(); ++index)
                   {
                     listing->listed.usedBytes[placeOf[index]] = told->usedBytes[index];
                   }
                   close(isAnswered);
                 });
  }
}

void NodeHost::Keep(Encoding::ServedMachines&& _served, OnAnswer&& _onAnswer) noexcept
{
  auto bytes = Encoding::WriteServedMachines(_served);
  Encoding::CommitEntries commit;
  if (bytes)
  {
    commit.entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                          .value = {.name = Encoding::KEPT_SERVED_MACHINES, .bytes = std::move(*bytes)}});
  }
  const Encoding::BrokerToStore request{std::move(commit)};
  auto record = bytes ? Encoding::WriteBrokerToStore(request)
                      : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(bytes.error()));
  if (!record)
  {
    _onAnswer(Refused(static_cast<std::uint32_t>(PCode::Detail::BadValue)));
    return;
  }
  // The list counts once the store has it: a machine that was served before the list was durable would be served by
  // nobody's decision after a power cut.
  m_isKeeping = true;
  m_store.Call(std::move(*record), 4096, Ipc::NO_DEADLINE,
               [this, served = std::move(_served), onAnswer = std::move(_onAnswer)](CallResult&& _result) mutable
               {
                 m_isKeeping = false;
                 const auto* bytes = std::get_if<std::vector<std::uint8_t>>(&_result);
                 const auto answer = bytes != nullptr ? Encoding::ReadBrokerToStoreAnswer(*bytes)
                                                      : std::expected<Encoding::BrokerToStoreAnswer, Encoding::EncodingFault>(
                                                          std::unexpected(Encoding::EncodingFault::Truncated));
                 if (!answer || answer->outcome != Outcome::Done)
                 {
                   onAnswer({.outcome = Outcome::Busy, .detail = 0, .body = {}});
                   return;
                 }
                 Use(std::move(served));
                 onAnswer(Done(Encoding::ServingChanged{}));
               });
}

} // namespace Neuron::BrokerCore
