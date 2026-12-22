# ADR-052 — Datagrams, and the session that sends them

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without waiting for a review of
each choice.

## Context

[Vision.md](../Vision.md#open-topics) asks that the first stage's datagrams already have the final header, with a
connection ID, a packet number and a key phase, and that its round trip is already the cookie. The keys and the cipher of
a session are [ADR-040](ADR-040-the-session-handshake.md), which leaves the header, the cookie's place, splitting and
resending open.

## Decision: the datagram

- **A datagram has at most 1,200 bytes**, header included. IPv6 asks every link to carry 1,280.
- **There are six kinds.** Each begins with the version, two bytes, now 1; the kind, one byte; and a connection ID, eight
  bytes, never zero. Numbers are little-endian and nothing is padded but the knock.

  | Kind | From | After the head |
  |---|---|---|
  | 1 Knock | starter | 1,189 zeros |
  | 2 Cookie | answerer | the cookie, 32 bytes |
  | 3 Hello | starter | the cookie; the piece's place; the piece |
  | 4 Reply | answerer | the answerer's connection ID, 8 bytes; the piece's place; the piece |
  | 5 Finish | starter | the piece's place; the piece |
  | 6 Sealed | both | key phase, 1 byte; number, 8 bytes; the sealed bytes, 17 to 1,180 |

- **The connection ID in the head is the receiver's**, except in a knock and a hello, where the answerer has none yet and
  it is the starter's own. Each end draws its ID at random, so a cookie or a reply also shows that its sender saw what
  the starter sent.
- **A piece's place is its index and the count, one byte each.** Every piece but the last fills its datagram, so a piece
  has one place and two never overlap. A hello has at most 2 pieces, a reply and a finish at most 32. ADR-040's hello
  has 1,216 bytes and needs both.
- **A knock is as large as a datagram gets**, so nothing sent to an address that has not answered is larger than what came
  from it. A hello whose cookie has run out may be answered with a new cookie: the smallest hello is larger than that.
- **The cookie is opaque.** The gate that gives it out makes and checks it, and binds it to the address, to the starter's
  connection ID and to a time.
- **A sealed datagram does not show what it is a piece of.** The gate passes each one on by itself, and the session puts
  the pieces together after it has opened them. [Platform.md](../Platform.md#the-network-gate) says that the gate passes
  on whole messages: for a sealed datagram that is the datagram. Otherwise the gate would hold memory for claims
  nobody has authenticated, and the sizes of messages would be readable on the way.
