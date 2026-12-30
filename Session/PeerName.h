// Session/PeerName.h
//
// Who is at the other end of a session, and what kind of machine that is to this one (ADR-124). A device of yours is
// named by the event that added it. A machine that is in no key-event log this end reads is named by its key and by nothing
// else: it is never given a device's name, and a device is never looked up among the machines.
//
// The kind is part of the name. So two names are the same peer only if this end came to both in the same way, and what
// one kind of peer may ask is never handed to another kind by a mistake over 32 bytes.
#pragma once

#include "Crypto/Hash256.h"

#include <compare>
#include <cstddef>
#include <cstdint>

namespace Neuron::Session
{

enum class PeerKind : std::uint8_t
{
  Device = 1,  // a device your key-event log accepts, named by the event that added it
  Machine = 2, // a machine this end was told the key of, named by its key group
  /// The other end of a pairing by code (ADR-076). At the device that approves it is whoever asks to join, named by its
  /// key group, and anyone may be that while the person has a pairing open. At the machine that asks it is the device it
  /// was sent to, which it can't name: its name there is all zeros.
  Pairing = 3,
  /// At a storage node: a machine that is on no list of it, named by its key group (ADR-082). Anyone may be that, and
  /// all it may do is show a root key's permission to read a holding. Until it has, it is one of a few strangers.
  Reader = 4,
  /// A device of yours whose suspension was lifted and that has shown no working key made since, named as a device is
  /// (ADR-124). This end dials it to hand it the lift, and takes nothing from it.
  Lifted = 5,
  /// At a device: whoever answers the one dial to the address its person typed to add a storage node (ADR-131). The
  /// device can't name it, so its name there is all zeros, and it takes nothing from it. No other dial gives this kind.
  Introduced = 6,
  /// A machine that is not yours: an outside system or untrusted compute, named by its key group (ADR-093). This end
  /// dials it, and nobody who dials this end is ever one. It is asked and it answers, and nothing is taken from it.
  Outside = 7,
  /// A device of yours that is locked (ADR-144), named as a device is. It has shown a standing key, which whoever has
  /// the machine has too: so it is sent and gives what sync carries, sealed or signed, and nothing it says is believed.
  /// No code that asks which device signed something is handed a peer of this kind.
  Locked = 8,
  /// A device of yours that is suspended, or one that was yours and is removed, named as a device is (ADR-144). It came
  /// under a key it still has, locked or not, and has not heard. This end tells it the event and what that rests on,
  /// takes nothing from it, and ends the session.
  Told = 9,
  /// At a device that an event of a root key made void: a machine whose addition that event took away with its own,
  /// named as a device is (ADR-148). It dials to hand over the switch that brings both back, and key events are all
  /// that is taken from it. This end dials nobody as one.
  Switched = 10
};

struct PeerName
{
  PeerKind kind = PeerKind::Device;
  Crypto::Hash256 name{};

  auto operator<=>(const PeerName&) const = default;
};

/// What all the peers of one kind may take up at this end. Each kind has its own, so that no kind can use up another's:
/// what your devices need is never shared with a machine that is not yours.
struct KindBounds
{
  std::size_t connectionsMax = 0;
  std::size_t connectionsPerPeerMax = 0;
  std::size_t requestsPerPeerMax = 0;
  std::size_t outgoingBytesMax = 0;
  std::size_t incomingBytesMax = 0;
};

inline constexpr std::size_t REQUESTS_PER_DEVICE_MAX = 64;
inline constexpr std::size_t CONNECTIONS_MAX = 64;
/// So that one device can't keep the others out, whatever has become of it.
inline constexpr std::size_t CONNECTIONS_PER_DEVICE_MAX = 8;
/// The room for messages that wait or are on their way out, and for those that are half there, over all connections.
inline constexpr std::size_t OUTGOING_BYTES_MAX = std::size_t{128} * 1024 * 1024;
inline constexpr std::size_t INCOMING_BYTES_MAX = std::size_t{128} * 1024 * 1024;

// The same for the machines that are known by their keys. There are few of them, and each needs a connection and a second
// one while its keys are renewed.
inline constexpr std::size_t MACHINE_CONNECTIONS_MAX = 16;
inline constexpr std::size_t CONNECTIONS_PER_MACHINE_MAX = 4;
inline constexpr std::size_t REQUESTS_PER_MACHINE_MAX = 16;
inline constexpr std::size_t MACHINE_OUTGOING_BYTES_MAX = std::size_t{32} * 1024 * 1024;
inline constexpr std::size_t MACHINE_INCOMING_BYTES_MAX = std::size_t{32} * 1024 * 1024;

// Strangers may be peers of a pairing, so what they get is little: room for the one that the person is pairing with and
// for a few beside it, and for the key events that are handed over at the end.
inline constexpr std::size_t PAIRING_CONNECTIONS_MAX = 8;
inline constexpr std::size_t CONNECTIONS_PER_PAIRING_MAX = 2;
inline constexpr std::size_t REQUESTS_PER_PAIRING_MAX = 4;
inline constexpr std::size_t PAIRING_OUTGOING_BYTES_MAX = std::size_t{4} * 1024 * 1024;
inline constexpr std::size_t PAIRING_INCOMING_BYTES_MAX = std::size_t{4} * 1024 * 1024;

// A lifted device is sent a few key events and nothing else, over one connection.
inline constexpr std::size_t LIFTED_CONNECTIONS_MAX = 8;
inline constexpr std::size_t CONNECTIONS_PER_LIFTED_MAX = 1;
inline constexpr std::size_t REQUESTS_PER_LIFTED_MAX = 2;
inline constexpr std::size_t LIFTED_OUTGOING_BYTES_MAX = std::size_t{4} * 1024 * 1024;
inline constexpr std::size_t LIFTED_INCOMING_BYTES_MAX = std::size_t{64} * 1024;

// A locked device of yours syncs and does nothing else. It has room of its own, so that a thief with a locked machine
// never pushes out a device, and one such machine has one connection and a second while the first is lost.
inline constexpr std::size_t LOCKED_CONNECTIONS_MAX = 16;
inline constexpr std::size_t CONNECTIONS_PER_LOCKED_MAX = 2;
inline constexpr std::size_t REQUESTS_PER_LOCKED_MAX = 8;
inline constexpr std::size_t LOCKED_OUTGOING_BYTES_MAX = std::size_t{32} * 1024 * 1024;
inline constexpr std::size_t LOCKED_INCOMING_BYTES_MAX = std::size_t{32} * 1024 * 1024;

// A device that is suspended or removed is sent a few key events and nothing else, over one connection. It has room of
// its own, so that whoever holds such a device pushes out nobody.
inline constexpr std::size_t TOLD_CONNECTIONS_MAX = 8;
inline constexpr std::size_t CONNECTIONS_PER_TOLD_MAX = 1;
inline constexpr std::size_t REQUESTS_PER_TOLD_MAX = 2;
inline constexpr std::size_t TOLD_OUTGOING_BYTES_MAX = std::size_t{4} * 1024 * 1024;
inline constexpr std::size_t TOLD_INCOMING_BYTES_MAX = std::size_t{64} * 1024;

// A device that was made void is sent the switch that brings it back and what the switch names, by the few devices
// that were made void with it. It answers each message with a few bytes.
inline constexpr std::size_t SWITCHED_CONNECTIONS_MAX = 8;
inline constexpr std::size_t CONNECTIONS_PER_SWITCHED_MAX = 1;
inline constexpr std::size_t REQUESTS_PER_SWITCHED_MAX = 2;
inline constexpr std::size_t SWITCHED_OUTGOING_BYTES_MAX = std::size_t{64} * 1024;
inline constexpr std::size_t SWITCHED_INCOMING_BYTES_MAX = std::size_t{4} * 1024 * 1024;

// A reader at a storage node is a stranger until its permission was taken, so there is room for few. What it is sent is
// a backup, piece by piece; what it sends is a permission and names.
inline constexpr std::size_t READER_CONNECTIONS_MAX = 8;
inline constexpr std::size_t CONNECTIONS_PER_READER_MAX = 2;
inline constexpr std::size_t REQUESTS_PER_READER_MAX = 8;
inline constexpr std::size_t READER_OUTGOING_BYTES_MAX = std::size_t{32} * 1024 * 1024;
inline constexpr std::size_t READER_INCOMING_BYTES_MAX = std::size_t{1} * 1024 * 1024;

// The machine a device asks to store for it is sent a commitment and an opening, and answers each: one connection, and
// a second while the first is lost.
inline constexpr std::size_t INTRODUCED_CONNECTIONS_MAX = 2;
inline constexpr std::size_t CONNECTIONS_PER_INTRODUCED_MAX = 2;
inline constexpr std::size_t REQUESTS_PER_INTRODUCED_MAX = 4;
inline constexpr std::size_t INTRODUCED_OUTGOING_BYTES_MAX = std::size_t{64} * 1024;
inline constexpr std::size_t INTRODUCED_INCOMING_BYTES_MAX = std::size_t{64} * 1024;

// A machine that is not yours is sent an order and answers with a statement. What it can hold here is little, whatever
// it sends: the largest statement is a few MiB (Encoding/OutsideMessages.h).
inline constexpr std::size_t OUTSIDE_CONNECTIONS_MAX = 16;
inline constexpr std::size_t CONNECTIONS_PER_OUTSIDE_MAX = 2;
inline constexpr std::size_t REQUESTS_PER_OUTSIDE_MAX = 8;
inline constexpr std::size_t OUTSIDE_OUTGOING_BYTES_MAX = std::size_t{32} * 1024 * 1024;
inline constexpr std::size_t OUTSIDE_INCOMING_BYTES_MAX = std::size_t{16} * 1024 * 1024;

[[nodiscard]] constexpr KindBounds BoundsOf(PeerKind _kind) noexcept
{
  switch (_kind)
  {
  case PeerKind::Device:
    return {.connectionsMax = CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_DEVICE_MAX,
            .requestsPerPeerMax = REQUESTS_PER_DEVICE_MAX,
            .outgoingBytesMax = OUTGOING_BYTES_MAX,
            .incomingBytesMax = INCOMING_BYTES_MAX};
  case PeerKind::Machine:
    return {.connectionsMax = MACHINE_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_MACHINE_MAX,
            .requestsPerPeerMax = REQUESTS_PER_MACHINE_MAX,
            .outgoingBytesMax = MACHINE_OUTGOING_BYTES_MAX,
            .incomingBytesMax = MACHINE_INCOMING_BYTES_MAX};
  case PeerKind::Pairing:
    return {.connectionsMax = PAIRING_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_PAIRING_MAX,
            .requestsPerPeerMax = REQUESTS_PER_PAIRING_MAX,
            .outgoingBytesMax = PAIRING_OUTGOING_BYTES_MAX,
            .incomingBytesMax = PAIRING_INCOMING_BYTES_MAX};
  case PeerKind::Reader:
    return {.connectionsMax = READER_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_READER_MAX,
            .requestsPerPeerMax = REQUESTS_PER_READER_MAX,
            .outgoingBytesMax = READER_OUTGOING_BYTES_MAX,
            .incomingBytesMax = READER_INCOMING_BYTES_MAX};
  case PeerKind::Lifted:
    return {.connectionsMax = LIFTED_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_LIFTED_MAX,
            .requestsPerPeerMax = REQUESTS_PER_LIFTED_MAX,
            .outgoingBytesMax = LIFTED_OUTGOING_BYTES_MAX,
            .incomingBytesMax = LIFTED_INCOMING_BYTES_MAX};
  case PeerKind::Locked:
    return {.connectionsMax = LOCKED_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_LOCKED_MAX,
            .requestsPerPeerMax = REQUESTS_PER_LOCKED_MAX,
            .outgoingBytesMax = LOCKED_OUTGOING_BYTES_MAX,
            .incomingBytesMax = LOCKED_INCOMING_BYTES_MAX};
  case PeerKind::Told:
    return {.connectionsMax = TOLD_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_TOLD_MAX,
            .requestsPerPeerMax = REQUESTS_PER_TOLD_MAX,
            .outgoingBytesMax = TOLD_OUTGOING_BYTES_MAX,
            .incomingBytesMax = TOLD_INCOMING_BYTES_MAX};
  case PeerKind::Introduced:
    return {.connectionsMax = INTRODUCED_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_INTRODUCED_MAX,
            .requestsPerPeerMax = REQUESTS_PER_INTRODUCED_MAX,
            .outgoingBytesMax = INTRODUCED_OUTGOING_BYTES_MAX,
            .incomingBytesMax = INTRODUCED_INCOMING_BYTES_MAX};
  case PeerKind::Outside:
    return {.connectionsMax = OUTSIDE_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_OUTSIDE_MAX,
            .requestsPerPeerMax = REQUESTS_PER_OUTSIDE_MAX,
            .outgoingBytesMax = OUTSIDE_OUTGOING_BYTES_MAX,
            .incomingBytesMax = OUTSIDE_INCOMING_BYTES_MAX};
  case PeerKind::Switched:
    return {.connectionsMax = SWITCHED_CONNECTIONS_MAX,
            .connectionsPerPeerMax = CONNECTIONS_PER_SWITCHED_MAX,
            .requestsPerPeerMax = REQUESTS_PER_SWITCHED_MAX,
            .outgoingBytesMax = SWITCHED_OUTGOING_BYTES_MAX,
            .incomingBytesMax = SWITCHED_INCOMING_BYTES_MAX};
  }
  return {}; // a kind this build does not know gets no room at all
}

} // namespace Neuron::Session
