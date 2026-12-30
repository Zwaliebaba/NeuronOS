// BrokerCore/TakenMessages.h
//
// What a session may ask this broker (ADR-124). Each kind of session has a list of its own, the list is closed, and it is
// this end that decides by it: what the other end says it is allowed counts for nothing. Whatever is not on the list
// ends the connection it came over, and that goes for bytes no reader takes as well. Nothing is answered, so whoever
// sent it learns no more than that this end is gone.
//
// The lists are here and nowhere else, so that a message is added to a kind in one line that a reviewer sees.
#pragma once

#include "Encoding/PeerMessages.h"
#include "Session/PeerName.h"

#include <cstdint>
#include <variant>

namespace Neuron::BrokerCore
{

/// What this machine is itself.
enum class Standing : std::uint8_t
{
  Device = 1,  // of an identity
  Joining = 2, // it has keys and no identity (ADR-125)
  Node = 3     // it has keys, no identity, and a list of machines it stores for (ADR-082)
};

/// Whether a session of that kind may ask this, of a machine of that standing. `_isIntroductionOpen` is whether the
/// person at a machine without an identity has an introduction open now (ADR-131): unless it is said, none is.
[[nodiscard]] constexpr bool IsTaken(Standing _standing, Session::PeerKind _kind, const Encoding::PeerRequest& _request,
                                     bool _isIntroductionOpen = false) noexcept
{
  // What your devices ask each other: a call, a round of sync, a key, key events that a root key signed, where the
  // others were seen (ADR-140), and the recovery key's locks (ADR-137). The key events are what a device sends another
  // whose suspension was lifted (ADR-124), and that one takes them as from any device. Addresses go to accepted devices
  // only and are taken from them only: no storage node, no stranger and no device that was lifted or suspended has a
  // session of this kind. Locks are heard from home devices only, which the part that keeps them checks. A suspension
  // of this device itself is what a device that holds it tells this one (ADR-144), with the key events before it.
  const bool isBetweenDevices =
    std::holds_alternative<Encoding::PeerCall>(_request) || std::holds_alternative<Encoding::PeerSync>(_request) ||
    std::holds_alternative<Encoding::PeerKeyAsk>(_request) || std::holds_alternative<Encoding::PeerKeyEvents>(_request) ||
    std::holds_alternative<Encoding::PeerAddresses>(_request) || std::holds_alternative<Encoding::PeerLocks>(_request) ||
    std::holds_alternative<Encoding::PeerSuspension>(_request);
  // What a machine that asks to join says to the device that approves (ADR-076).
  const bool isOfAPairing = std::holds_alternative<Encoding::PairingCommit>(_request) ||
                            std::holds_alternative<Encoding::PairingOpen>(_request) ||
                            std::holds_alternative<Encoding::PairingFetch>(_request);
  // What is asked of a storage node. Which machine may ask which of it is the node's to decide (BrokerCore/NodeServing.h).
  const bool isOfABackup = std::holds_alternative<Encoding::PeerBackup>(_request);
  // What a device says to a machine it asks to store for it (ADR-131). They are messages of their own, so that one of a
  // join is refused here before anything is worked out, and the other way round.
  const bool isOfAnIntroduction =
    std::holds_alternative<Encoding::IntroductionCommit>(_request) || std::holds_alternative<Encoding::IntroductionOpen>(_request);
  // Who may send them where there is no identity: a stranger, which is a reader there whatever else it is, and a
  // machine on the list, which is the one device that has to begin again when its second number never arrived. Either
  // only while the person has an introduction open.
  const bool isIntroducing =
    _isIntroductionOpen && isOfAnIntroduction && (_kind == Session::PeerKind::Machine || _kind == Session::PeerKind::Reader);
  switch (_standing)
  {
  case Standing::Device:
    switch (_kind)
    {
    case Session::PeerKind::Device:
      return isBetweenDevices;
    case Session::PeerKind::Locked:
      // A locked device of yours: the round of sync and nothing else (ADR-144). Not a call, a key, key events outside
      // a round, addresses or the recovery key's locks.
      return std::holds_alternative<Encoding::PeerSync>(_request);
    case Session::PeerKind::Pairing:
      return isOfAPairing;            // and there is such a session only while the person has a pairing open
    case Session::PeerKind::Switched: // only a switch by the fallback key and what it names: LiftCarrier::Receive (ADR-148)
      return std::holds_alternative<Encoding::PeerKeyEvents>(_request);
    case Session::PeerKind::Machine:    // a storage node is asked and asks nothing
    case Session::PeerKind::Reader:     // there is no such session at a device
    case Session::PeerKind::Lifted:     // it is told of its lift, and nothing is taken from it: a thief has no door to offer anything
    case Session::PeerKind::Introduced: // it is asked to store for this device and answers: it asks nothing of it
    case Session::PeerKind::Told:       // it is told that it is suspended or removed, and nothing is taken from it (ADR-144)
    case Session::PeerKind::Outside:    // a machine that is not yours is asked and answers. Whatever it asks ends its session (ADR-093)
      return false;
    }
    return false;
  case Standing::Node:
    // The machines on its list, and a machine on no list that has a permission to show. Nothing else, from nobody else.
    // While an introduction is open, the messages of one too.
    return ((_kind == Session::PeerKind::Machine || _kind == Session::PeerKind::Reader) && isOfABackup) || isIntroducing;
  case Standing::Joining:
    // A machine without an identity can check nothing that a device signs, and holds nothing to give. In a pairing it
    // is the one that asks. It becomes a storage node by an introduction, and takes the messages of one while its person
    // has one open, and nothing else.
    return isIntroducing;
  }
  return false;
}

} // namespace Neuron::BrokerCore
