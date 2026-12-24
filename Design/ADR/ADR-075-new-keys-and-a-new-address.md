# ADR-075 — New keys, and a new address

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without waiting for a review of
each choice.

## Context

[ADR-040](ADR-040-the-session-handshake.md) says that new keys come from a new handshake and leaves open when. A machine
that changes networks keeps its keys and loses its address, and [ADR-052](ADR-052-datagrams-and-the-session.md) dropped
what came from another one, because nothing proved who sent it. Now each datagram does.

## Decision: new keys

- **New keys are a new connection beside the old one**, with IDs and a handshake of its own. The old one goes on until what
  it carries has ended. Nothing has to agree at which datagram the keys change, and no request waits for it.
- **The key phase stays 0**, and a datagram with any other is dropped. The byte is in the header for a scheme that would
  change keys within a connection.

| When | What happens |
|---|---|
| After 60 minutes | The end that started the connection makes a new one, if the connection is in use |
| After 70 minutes | The other end does, if the first did not |
| After 2 hours | Nothing new is asked on the old connection. Until then it serves if no new one can be had |
| After 24 hours | It is closed, whatever it carries, and nothing that comes later is read |
| An attempt fails | The next follows after 60 seconds |

- **A connection that is not in use gets no new keys.** It is forgotten after 60 seconds of silence once it is due for them,
  and after 5 minutes before that. The next request makes a new one.
- **A renewal never pushes out another device's connection** when all 64 places are taken.
- **After 24 hours a request may end as *timed out* before its deadline.** This is the one exception to ADR-052's rule that
  a request that has left ends by an answer or at its deadline. It is as open what became of it, and the caller does the
  same as always, a retry under its intent. A call that takes a day should not be one call.

So a key that is stolen from memory opens what was said over an hour or two when the machine is in use, and never more
than a day.

### Why the replay window needs nothing more

Each datagram has a number, authenticated with its header, and the receiver keeps 2,048 of them (ADR-040). A new
connection has new keys and a new window, so a datagram of one never opens on another. Within one, a datagram that is
repeated is dropped, one that is late is taken once if it is within the window, and one that is older is lost, which the
sender repairs as it does any loss.

## Decision: a new address

- **A datagram that is authentic, has the highest number so far and comes from another address** shows that the other
  machine may have moved. It does not show it: whoever can copy datagrams can send one on from elsewhere, and faster than
  the original.
- **So the new address is asked first.** It gets one datagram with a ping, smaller than what came from it, at most ten in a
  second. Everything else still goes to the old address.
- **The old address is asked too**, five times, 100 ms apart. If anything sent there since is confirmed, the machine is
  where it was, and no other address is looked at for a second.
- **The connection moves when the ping to the new address is confirmed and the old one has stayed silent**, for one
  probe timeout after the fifth. RFC 9000, section 9.3.3, has the same defence. So a machine that moves is followed after
  about half a second and a round trip or two. And somebody who only copies datagrams, and brings them first, can't pull the
  session away from a path that is whole.
- **A ping that is lost says nothing about congestion.** Otherwise copies alone would slow a session down.
- **After the move everything is measured again.** What was on its way counts as lost and is sent again, and the round
  trip and the window start anew.
- **The same rule leads back.** Somebody who cuts the old path and relays all traffic does get the session to run through
  them. They could read nothing before and can't now, and when they fall silent the next datagram from the real address
  moves it back.
- **On a path that loses much, a copier still has a small chance**: all five pings or their confirmations have to be lost.
  With a third of all datagrams lost, that is one time in twenty. The session is then dialed anew once it is silent.
- **Who copies datagrams while a machine moves can hold the move up.** The request under way then times out, and the next is
  dialed anew. In the review's test that next one was answered 40 times in 40, and 35 with 30% of all datagrams lost.
- **New keys are asked for where the session is**, also after a move. A machine without a session is dialed at the address
  it was configured with. Where to find a device that moved while there was no session is a topic of its own (P38).

An address that has not proved itself is thus never sent more than came from it, which is within the three times that
Vision.md allows.

## What was weighed and not chosen

- **A key phase, as in QUIC.** It derives the next key from the current one, so whoever copied the current one has the next.
  ADR-040 ruled that out. A new exchange within the connection would do, at the price of a second handshake protocol
  with rules of its own for loss and for both ends beginning at once.
- **WireGuard's two minutes.** A handshake here costs three ML-KEM operations, eight X25519 operations, four signature
  checks and about 5 KB. That is little, and an hour bounds the harm of a copied key well enough while a session can be stolen
  only along with the working key.
- **Moving at once to the address of the latest authentic datagram, as WireGuard does.** One datagram that is copied and
  sent on faster would then turn the traffic away until the next one arrived from the right place.
- **Never moving, and dialing again.** A device has no other way to say where it is now, so a laptop that changed networks
  would be out of reach until it asked for something itself.

## How it was tested

- **`NewKeysTests`**, on the simulated link: five hours in which requests never stop, a request that waits for a day, a request that is under way when the keys
  change, no handshake to be had for hours, a finish that is lost, a machine that moves and moves back, a datagram that is
  copied and sent from elsewhere, and a relay that falls silent.
- **`LossPatternTests`** makes its request, while the first ten datagrams are lost in each of the 1,024 ways, also at the
  time the keys are renewed. CI runs a part of each set, and all of them with `NEURON_EVERY_LOSS_PATTERN` set.
- **`HostileInputTests`** hands every datagram of a session to its receiver a second time: nothing arrives and nothing is
  sent. It also changes bytes in a third of all datagrams, and the link delivers them out of order.

- **`InterferenceTests`**: somebody who copies every datagram and brings it first neither moves a session nor slows it.

It ran in the container, under g++ 13.3 with AddressSanitizer and UndefinedBehaviorSanitizer. **Nothing had gone over a
real socket then**; the system tests have since run sessions over UDP on one machine
([ADR-070](ADR-070-the-system-tests.md)). No machine has changed networks.
