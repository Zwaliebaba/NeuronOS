// BrokerCore/Joining.h
//
// What the identity broker is on a machine that is no device of anyone's yet (ADR-125). It has keys of its own and
// nothing else: no identity, no key-event log, no working key and no signing chain. So it checks nothing and signs
// nothing, the runtime and the object store are answered that there is no identity, and no device's message is taken.
//
// The one thing it does is join (BrokerCore/Joiner.h). For that it makes sessions with the machines it was told the keys
// of (ADR-124) and, when a person asks it to, with the device that is to add it. It shows them its own keys, which sign
// for a session key and, once the machine is a device, for its first working key.
#pragma once

#include "BrokerCore/Joiner.h"
#include "BrokerCore/KeyLock.h"
#include "BrokerCore/MachineSigner.h"
#include "BrokerCore/Neighbor.h"
#include "BrokerCore/NodeHost.h"
#include "BrokerCore/PeerSessions.h"
#include "BrokerCore/Recovering.h"
#include "BrokerCore/TrustedClock.h"
#include "Encoding/KnownMachines.h"
#include "BrokerCore/Introducing.h"
#include "Platform/Port.h"
#include "Session/SessionEvent.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>

namespace Neuron::BrokerCore
{

/// How long after the answer about new keys the broker ends.
inline constexpr std::uint64_t NEW_KEYS_END_NANOSECONDS = 100'000'000;

/// R8: a public aggregate, so plain fields. Its parts refer to each other, so it stays where it was made.
struct Joining
{
  /// The port and the gate outlive this.
  Joining(Platform::Port& _port, Neighbor& _gate, Neighbor& _store, std::unique_ptr<MachineSigner>&& _signer, KeyLock&& _lock,
          std::span<const Encoding::KnownMachine> _machines) noexcept;

  Joining(const Joining&) = delete;
  Joining& operator=(const Joining&) = delete;

  void OnRequest(Session::RequestArrived&& _request) noexcept;
  /// What a person asks at the backup desk of a machine without an identity: to keep other machines' backups, or to
  /// come back from one.
  void AskBackupDesk(std::span<const std::uint8_t> _body, NodeHost::OnAnswer&& _onAnswer) noexcept;
  void Turn() noexcept;
  [[nodiscard]] std::uint64_t NextWakeNanoseconds() const noexcept;
  /// What a person asks at any other desk: to join by a code.
  void AskToJoin(std::span<const std::uint8_t> _request, NodeHost::OnAnswer&& _onAnswer) noexcept;
  /// The store was asked to keep this machine as a device, one way or the other, or to keep new keys for it. Either
  /// way the broker starts again and reads what the store holds.
  [[nodiscard]] bool HasEnded() const noexcept;

  Platform::Port& port;
  Neighbor& store;
  std::unique_ptr<MachineSigner> signer;
  /// What the store keeps the machine's keys under, and will keep them under as a device's (BrokerCore/KeyLock.h).
  KeyLock lock;
  /// The machine's own clock. It has no time floor: nothing that anyone signed has reached it.
  TrustedClock clock;
  PeerSessions sessions;
  /// What makes the machine a device, when a person asks for it.
  Joiner joiner;
  /// What makes it a storage node instead, for as long as it has no identity: the machines it serves (ADR-082).
  NodeHost node;
  /// What makes it a device again when every device is lost: a backup and a root key (ADR-083).
  Recovering recovering;
  /// How a device gets on the node's list without anybody typing keys: by a code (ADR-131).
  NodeIntroduction introduction;
  /// The store is asked to keep new keys for this machine. Nothing else is begun meanwhile.
  bool isRenewingKeys = false;
  /// It has answered, whatever it answered, and this is when the broker ends: only a new start knows which keys the
  /// store holds now.
  std::optional<std::uint64_t> endsAtNanoseconds;

private:
  void MakeNewKeys(NodeHost::OnAnswer&& _onAnswer) noexcept;
};

} // namespace Neuron::BrokerCore
