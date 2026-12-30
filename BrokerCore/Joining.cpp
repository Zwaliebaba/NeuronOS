// BrokerCore/Joining.cpp
#include "pch.h"
#include "BrokerCore/Joining.h"
#include "BrokerCore/TakenMessages.h"
#include "Crypto/SecureWipe.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BrokerStoreCalls.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/PairingRequest.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"

#include <algorithm>
#include <expected>
#include <optional>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

Joining::Joining(Platform::Port& _port, Neighbor& _gate, Neighbor& _store, std::unique_ptr<MachineSigner>&& _signer, KeyLock&& _lock,
                 std::span<const Encoding::KnownMachine> _machines) noexcept
  : port(_port),
    store(_store),
    signer(std::move(_signer)),
    lock(std::move(_lock)),
    clock(_port, std::nullopt),
    sessions(_port, _gate, SessionSelf{.identity = nullptr, .machine = signer.get(), .clock = &clock}, std::nullopt,
             [this](Session::RequestArrived&& _request) { OnRequest(std::move(_request)); }),
    joiner(_port, _gate, _store, sessions, clock, *signer, lock),
    node(_port, _store, sessions, clock, *signer, _machines),
    recovering(_port, _store, sessions, node, clock, *signer, lock),
    introduction(_port, sessions, node, *signer)
{
  sessions.SetMachines(_machines);
  node.Start();
}

void Joining::OnRequest(Session::RequestArrived&& _request) noexcept
{
  introduction.Turn();
  auto request = Encoding::ReadPeerRequest(_request.request);
  if (!request || !IsTaken(node.IsNode() ? Standing::Node : Standing::Joining, _request.peer.kind, *request, introduction.IsOpen()))
  {
    sessions.End(_request.exchange);
    return;
  }
  // What a node is asked. Who may ask what of it is the node's to say.
  if (auto* backup = std::get_if<Encoding::PeerBackup>(&*request))
  {
    node.OnRequest(std::move(_request), std::move(*backup));
    return;
  }
  // And the messages of an introduction, which are taken only while one is open.
  introduction.Receive(_request.peer, std::move(*request),
                       [this, exchange = _request.exchange](std::optional<Encoding::PeerAnswer>&& _answer)
                       {
                         auto record = _answer ? Encoding::WritePeerAnswer(*_answer)
                                               : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(
                                                   std::unexpected(Encoding::EncodingFault::Truncated));
                         if (!record)
                         {
                           sessions.End(exchange); // it is told nothing
                           return;
                         }
                         sessions.Answer(exchange, std::move(*record), port.MonotonicNanoseconds() + 60 * NANOSECONDS_PER_SECOND);
                       });
}

void Joining::AskBackupDesk(std::span<const std::uint8_t> _body, NodeHost::OnAnswer&& _onAnswer) noexcept
{
  // A machine without an identity does one thing at a time (ADR-131). A join and a recovery would each keep a log and
  // this machine's keys as a device's, and the store would hold parts of both. And a machine that takes a device on its
  // list while it becomes a device itself would store for it as nobody: a device's store is not a node's.
  introduction.Turn();
  if (isRenewingKeys)
  {
    _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  const auto request = Encoding::ReadBackupRequest(_body);
  if (request && Recovering::IsAskedHere(*request))
  {
    // How a recovery stands may be asked at any time.
    const bool isUnsettled = std::holds_alternative<Encoding::AskBeginRecovery>(*request) && !node.IsSettled();
    if ((joiner.IsUnderWay() || introduction.IsOpen() || isUnsettled) && !std::holds_alternative<Encoding::AskRecoveryState>(*request))
    {
      _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
      return;
    }
    recovering.Ask(*request, std::move(_onAnswer));
    return;
  }
  if (request && NodeIntroduction::IsAskedHere(*request))
  {
    if (joiner.IsUnderWay() || recovering.IsUnderWay())
    {
      _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
      return;
    }
    introduction.Ask(*request, std::move(_onAnswer));
    return;
  }
  // Whole keys are the other way onto the list, and the same rule holds for them.
  if (request && std::holds_alternative<Encoding::AskServeMachine>(*request) && (joiner.IsUnderWay() || recovering.IsUnderWay()))
  {
    _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  node.Ask(_body, std::move(_onAnswer)); // which also says what is wrong with a request that does not read
}

void Joining::AskToJoin(std::span<const std::uint8_t> _request, NodeHost::OnAnswer&& _onAnswer) noexcept
{
  // The other half of the same rule. What is no request of the pairing desk the joiner refuses as before.
  introduction.Turn();
  const auto request = Encoding::ReadOwnerRequest(_request);
  // How a join stands may be asked at any time, as how a recovery stands may.
  const auto asked =
    request && request->desk == Encoding::OwnerDesk::Pairing
      ? Encoding::ReadPairingRequest(request->body)
      : std::expected<Encoding::PairingRequest, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  const bool isState = asked && std::holds_alternative<Encoding::AskJoinState>(*asked);
  const bool isForNewKeys = asked && std::holds_alternative<Encoding::AskNewKeys>(*asked);
  if (request && request->desk == Encoding::OwnerDesk::Pairing && !isState)
  {
    // New keys make this another machine to everybody, so they are made only while nobody is served under the old
    // ones (below). An asking whose second number was not right yet ends with the wish, or the person would wait out
    // its five minutes. A root key may have signed for the old keys by then: the device shows the number and offers the
    // adding at once. Then a device stays in the list with keys that nobody has, which harms nothing and which the
    // person should remove. Once the number was right the machine may be taking the log. It is asked last, because it
    // ends the asking.
    const bool isBusy = recovering.IsUnderWay() || introduction.IsOpen() || !node.IsSettled() || isRenewingKeys;
    if (isBusy || (isForNewKeys && !joiner.EndUndecided()))
    {
      _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
      return;
    }
    // A machine that serves anybody stays a node until its person has stopped serving every machine: as a device it
    // would start anew, and nobody would serve what the others stored.
    if (node.IsNode())
    {
      _onAnswer(
        {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::ServesMachines), .body = {}});
      return;
    }
  }
  if (isForNewKeys)
  {
    MakeNewKeys(std::move(_onAnswer));
    return;
  }
  joiner.Ask(_request, std::move(_onAnswer));
}

void Joining::MakeNewKeys(NodeHost::OnAnswer&& _onAnswer) noexcept
{
  // Kept in place of the old ones in one write, before anyone is shown them. This run goes on with the old keys in its
  // sessions, so it ends when the store has answered, and the next one reads what the store holds.
  //
  // New keys are new secrets, which no store has seen: they get a lock of their own (ADR-144). In this stage the only
  // lock that can be made is a stand-in's. Keys that lie under a lock of another kind are therefore not replaced here:
  // that would put the machine's next keys under a lock that anybody opens, which nobody asked for (the code review's
  // finding 19). Whoever builds the making of those locks makes one of the same kind here.
  if (lock.IsThere() && !lock.IsStandIn())
  {
    _onAnswer({.outcome = PCode::Outcome::Rejected, .detail = DetailOf(PCode::Detail::BadValue), .body = {}});
    return;
  }
  const auto keys = DrawMachineKeys(port);
  const auto newLock = keys ? KeyLock::MakeStandIn(port, *keys) : std::nullopt;
  auto bytes = newLock
                 ? newLock->Write(*keys)
                 : std::expected<std::vector<std::uint8_t>, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
  if (!bytes)
  {
    _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  Encoding::BrokerToStore request{Encoding::CommitEntries{}};
  auto* commit = std::get_if<Encoding::CommitEntries>(&request);
  commit->entries.emplace_back(Encoding::CommitKeptValue{.owner = Encoding::KeptValueOwner::Broker,
                                                         .value = {.name = Encoding::KEPT_MACHINE_KEYS, .bytes = std::move(*bytes)}});
  auto record = Encoding::WriteBrokerToStore(request);
  if (auto* kept = std::get_if<Encoding::CommitKeptValue>(&commit->entries.front()))
  {
    Crypto::SecureWipe(kept->value.bytes.data(), kept->value.bytes.size()); // AGENTS.md R15
  }
  if (!record)
  {
    _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  isRenewingKeys = true;
  store.Call(std::move(*record), 256, Ipc::NO_DEADLINE,
             [this, onAnswer = std::move(_onAnswer)](CallResult&& _result)
             {
               const auto* answered = std::get_if<std::vector<std::uint8_t>>(&_result);
               if (answered == nullptr)
               {
                 return; // the store is gone, and with it whoever would be answered
               }
               const auto answer = Encoding::ReadBrokerToStoreAnswer(*answered);
               auto body = Encoding::WritePairingResult(Encoding::NewKeysMade{});
               // Kept or not, this run is over: the next start reads what the store holds.
               // A moment later, so that the answer is read before the channel it goes over closes.
               endsAtNanoseconds = port.MonotonicNanoseconds() + NEW_KEYS_END_NANOSECONDS;
               if (answer && answer->outcome == PCode::Outcome::Done && body)
               {
                 onAnswer({.outcome = PCode::Outcome::Done, .detail = 0, .body = std::move(*body)});
                 return;
               }
               onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
             });
}

void Joining::Turn() noexcept
{
  introduction.Turn();
}

std::uint64_t Joining::NextWakeNanoseconds() const noexcept
{
  return std::min(introduction.NextWakeNanoseconds(), endsAtNanoseconds.value_or(Platform::WAIT_FOREVER));
}

bool Joining::HasEnded() const noexcept
{
  return joiner.HasEnded() || recovering.HasEnded() || (endsAtNanoseconds && *endsAtNanoseconds <= port.MonotonicNanoseconds());
}

} // namespace Neuron::BrokerCore
