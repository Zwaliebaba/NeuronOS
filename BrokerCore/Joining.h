// BrokerCore/Joining.h
//
// What the identity broker is on a machine that is no device of anyone's yet (ADR-125). It has keys of its own and
// nothing else: no identity, no key-event log, no working key and no signing chain. So it checks nothing and signs
// nothing, the runtime and the object store are answered that there is no identity, and no device's message is taken.
//
// The one thing it does is join. For that it makes sessions with the machines it was told the keys of (ADR-124), and
// shows them its own keys, which sign for a session key and for nothing else.
#pragma once

#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/TrustedClock.h"
#include "Encoding/KnownMachines.h"
#include "Platform/Port.h"
#include "Session/SessionEvent.h"

#include <memory>
#include <span>

namespace Neuron::BrokerCore
{

/// R8: a public aggregate, so plain fields. Its parts refer to each other, so it stays where it was made.
struct Joining
{
  /// The port and the gate outlive this.
  Joining(Platform::Port& _port, Neighbor& _gate, std::unique_ptr<MachineSigner>&& _signer,
          std::span<const Encoding::KnownMachine> _machines) noexcept;

  Joining(const Joining&) = delete;
  Joining& operator=(const Joining&) = delete;

  void OnRequest(Session::RequestArrived&& _request) noexcept;

  std::unique_ptr<MachineSigner> signer;
  /// The machine's own clock. It has no time floor: nothing that anyone signed has reached it.
  TrustedClock clock;
  PeerSessions sessions;
};

} // namespace Neuron::BrokerCore
