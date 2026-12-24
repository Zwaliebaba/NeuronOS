// BrokerCore/Joining.cpp
#include "pch.h"
#include "BrokerCore/Joining.h"
#include "BrokerCore/TakenMessages.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/PeerMessages.h"

#include <optional>
#include <utility>
#include <variant>

namespace Neuron::BrokerCore
{

Joining::Joining(Platform::Port& _port, Neighbor& _gate, Neighbor& _store, std::unique_ptr<MachineSigner>&& _signer,
                 std::span<const Encoding::KnownMachine> _machines) noexcept
  : signer(std::move(_signer)),
    clock(_port, std::nullopt),
    sessions(_port, _gate, SessionSelf{.identity = nullptr, .machine = signer.get(), .clock = &clock}, std::nullopt,
             [this](Session::RequestArrived&& _request) { OnRequest(std::move(_request)); }),
    joiner(_port, _store, sessions, clock, *signer),
    node(_port, _store, sessions, clock, *signer, _machines),
    recovering(_port, _store, sessions, node, clock, *signer)
{
  sessions.SetMachines(_machines);
  node.Start();
}

void Joining::OnRequest(Session::RequestArrived&& _request) noexcept
{
  auto request = Encoding::ReadPeerRequest(_request.request);
  if (!request || !IsTaken(node.IsNode() ? Standing::Node : Standing::Joining, _request.peer.kind, *request))
  {
    sessions.End(_request.exchange);
    return;
  }
  // The one thing that is taken, and only at a node. Who may ask what of it is the node's to say.
  if (auto* backup = std::get_if<Encoding::PeerBackup>(&*request))
  {
    node.OnRequest(std::move(_request), std::move(*backup));
  }
}

void Joining::AskBackupDesk(std::span<const std::uint8_t> _body, NodeHost::OnAnswer&& _onAnswer) noexcept
{
  const auto request = Encoding::ReadBackupRequest(_body);
  if (request && Recovering::IsAskedHere(*request))
  {
    // One way at a time. A join and a recovery would each keep a log and this machine's keys as a device's, and the
    // store would hold parts of both. How a recovery stands may be asked at any time.
    if (joiner.IsUnderWay() && !std::holds_alternative<Encoding::AskRecoveryState>(*request))
    {
      _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
      return;
    }
    recovering.Ask(*request, std::move(_onAnswer));
    return;
  }
  node.Ask(_body, std::move(_onAnswer)); // which also says what is wrong with a request that does not read
}

void Joining::AskToJoin(std::span<const std::uint8_t> _request, NodeHost::OnAnswer&& _onAnswer) noexcept
{
  // The other half of the same rule. What is no request of the pairing desk the joiner refuses as before.
  const auto request = Encoding::ReadOwnerRequest(_request);
  if (request && request->desk == Encoding::OwnerDesk::Pairing && recovering.IsUnderWay())
  {
    _onAnswer({.outcome = PCode::Outcome::Busy, .detail = 0, .body = {}});
    return;
  }
  joiner.Ask(_request, std::move(_onAnswer));
}

bool Joining::HasEnded() const noexcept
{
  return joiner.HasEnded() || recovering.HasEnded();
}

} // namespace Neuron::BrokerCore
