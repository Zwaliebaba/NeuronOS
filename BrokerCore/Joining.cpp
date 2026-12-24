// BrokerCore/Joining.cpp
#include "pch.h"
#include "BrokerCore/Joining.h"
#include "BrokerCore/TakenMessages.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"

#include <expected>
#include <optional>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

Joining::Joining(Platform::Port& _port, Neighbor& _gate, Neighbor& _store, std::unique_ptr<MachineSigner>&& _signer,
                 std::span<const Encoding::KnownMachine> _machines) noexcept
  : port(_port),
    signer(std::move(_signer)),
    clock(_port, std::nullopt),
    sessions(_port, _gate, SessionSelf{.identity = nullptr, .machine = signer.get(), .clock = &clock}, std::nullopt,
             [this](Session::RequestArrived&& _request) { OnRequest(std::move(_request)); }),
    joiner(_port, _store, sessions, clock, *signer),
    node(_port, _store, sessions, clock, *signer, _machines),
    recovering(_port, _store, sessions, node, clock, *signer),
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
  if (request && request->desk == Encoding::OwnerDesk::Pairing && !isState)
  {
    if (recovering.IsUnderWay() || introduction.IsOpen() || !node.IsSettled())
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
  joiner.Ask(_request, std::move(_onAnswer));
}

void Joining::Turn() noexcept
{
  introduction.Turn();
}

std::uint64_t Joining::NextWakeNanoseconds() const noexcept
{
  return introduction.NextWakeNanoseconds();
}

bool Joining::HasEnded() const noexcept
{
  return joiner.HasEnded() || recovering.HasEnded();
}

} // namespace Neuron::BrokerCore
