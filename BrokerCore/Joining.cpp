// BrokerCore/Joining.cpp
#include "pch.h"
#include "BrokerCore/Joining.h"
#include "BrokerCore/TakenMessages.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/PeerMessages.h"

#include <optional>
#include <utility>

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
    recovering.Ask(*request, std::move(_onAnswer));
    return;
  }
  node.Ask(_body, std::move(_onAnswer)); // which also says what is wrong with a request that does not read
}

bool Joining::HasEnded() const noexcept
{
  return joiner.HasEnded() || recovering.HasEnded();
}

} // namespace Neuron::BrokerCore
