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
  Device = 1, // of an identity
  Joining = 2 // it has keys and no identity (ADR-125)
};

/// Whether a session of that kind may ask this, of a machine of that standing.
[[nodiscard]] constexpr bool IsTaken(Standing _standing, Session::PeerKind _kind, const Encoding::PeerRequest& _request) noexcept
{
  // What your devices ask each other: a call, a round of sync, a key, and key events that a root key signed. The last
  // is what a device sends another whose suspension was lifted (ADR-124), and that one takes it as from any device.
  const bool isBetweenDevices =
    std::holds_alternative<Encoding::PeerCall>(_request) || std::holds_alternative<Encoding::PeerSync>(_request) ||
    std::holds_alternative<Encoding::PeerKeyAsk>(_request) || std::holds_alternative<Encoding::PeerKeyEvents>(_request);
  // What a machine that asks to join says to the device that approves (ADR-076).
  const bool isOfAPairing = std::holds_alternative<Encoding::PairingCommit>(_request) ||
                            std::holds_alternative<Encoding::PairingOpen>(_request) ||
                            std::holds_alternative<Encoding::PairingFetch>(_request);
  switch (_standing)
  {
  case Standing::Device:
    switch (_kind)
    {
    case Session::PeerKind::Device:
      return isBetweenDevices;
    case Session::PeerKind::Machine:
      return false; // nothing yet: a storage node's and an outside system's messages are added with them
    case Session::PeerKind::Pairing:
      return isOfAPairing; // and there is such a session only while the person has a pairing open
    case Session::PeerKind::Lifted:
      return false; // it is told of its lift, and nothing is taken from it: a thief has no door to offer anything
    }
    return false;
  case Standing::Joining:
    // A machine without an identity can check nothing that a device signs, and holds nothing to give. In a pairing it
    // is the one that asks.
    return false;
  }
  return false;
}

} // namespace Neuron::BrokerCore
