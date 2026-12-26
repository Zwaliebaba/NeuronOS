# ADR-052 — Datagrams, and the session that sends them

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without waiting for a review of
each choice.

## Context

[Vision.md](../Vision.md#open-topics) asks that the first stage's datagrams already have the final header, with a
connection ID, a packet number and a key phase, and that its round trip is already the cookie. The keys and the cipher of
a session are [ADR-040](ADR-040-the-session-handshake.md), which leaves the header, the cookie's place, splitting and
resending open. Who is at each end is [ADR-074](ADR-074-who-is-at-each-end-of-a-session.md).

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
  | 7 Seek | a gate that asks | the name of a place, 16 bytes. The ID in the head is the asking's own number. No session's: [ADR-152](ADR-152-finding-a-device-without-an-address.md) |
  | 8 Here | a gate that waits there | the same name, with the asking's number in the head |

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

## Decision: the session

`Session` is a library the identity broker links. `Endpoint` is this machine's end of all its sessions, and `Connection`
is one of them after its handshake. Neither does I/O or reads a clock: they are told the time, take in what the gate passes
on, and hand out datagrams, events and the time of the next wake.

- **A session carries requests and answers, not a stream.** A message has 1 byte to 24 MiB, which is a call at its ceiling
  of 16 MiB with its credentials and signatures. Both ends ask over one connection.
- **A request ends once**, as *answered*, *unreachable* or *timed out*, at its deadline at the latest. One that waits for
  longer than its connection's keys live ends as *timed out* with them, a day at most (ADR-075).
- **Unreachable means that no part of the request was handed to the gate.** The first piece leaves only when the other
  machine answered something that was sent in the last 5 seconds: the ping that opens a connection, or another one after a
  longer silence. A machine is tried for 5 seconds, or until the deadline if that is sooner.
- **A device can be reached without a request.** The broker spends a number on its signing chain for a first send, and does
  so only after this says that the machine is there. *Reached* means an answer to something sent in the last 2.5
  seconds, which leaves as long again to sign and ask.
- **A request is handed to the other machine at most once.** Each has a number on its connection, and the receiver keeps
  the newest 1,024. A request that has left stays with its connection: after a restart of the other machine it ends as
  *timed out*, at its deadline, and whoever made it sends it again as a retry under its intent. The session never makes a
  second first send of its own.
- **A connection that is silent for a second while a request waits is replaced**, or for longer on a link whose answers take
  longer. A machine that restarted has forgotten
  its connections and does not say so. The old connection is kept for what it still carries.
- **Losses are found and repaired as RFC 9002 describes**: round-trip estimate, a distance of three datagrams or 9/8 of a
  round trip, a probe when nothing comes back, and a window that doubles at first and halves at a loss. Two things differ.
  The wait between probes stops growing at 2 seconds, because a caller has a deadline and a link that returns should be
  noticed before it. And nothing is paced, so a window can leave in one burst.
- **What waits, travels or is half there has a ceiling**: 64 open requests for each device, 64 connections and 8 of one device, 64 half-open
  handshakes, 128 MiB going out and 128 MiB of messages that are half there. A datagram there is no room for is
  dropped before it is confirmed, so its sender slows down and sends it again.
- **Only devices the broker lists are heard or asked.** The broker takes the list from the key-event log, and the device
  has to prove which one it is (ADR-074). Later records added peers that are no devices, each with bounds of its own:
  [ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md), and
  [ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md) for whoever reads a backup.

### What a sealed datagram holds

A list, with a count of four bytes, of items that each begin with their kind, one byte:

| Kind | Holds |
|---|---|
| 1 Arrived | a list of 1 to 16 ranges of datagram numbers: first and last, 8 bytes each, ascending, with a gap between |
| 2 Ping | nothing |
| 3 Piece | the message: whether it is an answer, a flag, and its number, 8 bytes; index and count, 4 bytes each; the bytes, with a length of four bytes, 1,138 in every piece but the last |
| 4 Withdrawal | the message: its sender has given it up |

It has no version of its own, because the datagram's header has one.

### The null cipher, which is gone

The first stage encrypted nothing and proved nothing. Since
[ADR-074](ADR-074-who-is-at-each-end-of-a-session.md) every session has the handshake and the cipher of
[ADR-040](ADR-040-the-session-handshake.md), and no build falls back. The headers, the pieces, the loss repair and the
outcomes are as they were. New keys and a changed address are in [ADR-075](ADR-075-new-keys-and-a-new-address.md).

## What was weighed and not chosen

- **One request in one datagram, and the caller resends.** It is much smaller. It fails at the first call that is larger
  than 1,138 bytes, and those are common: a signature that holds against a quantum computer has 3,309.
- **Ending a sent request as soon as its connection looks dead.** A cut of two seconds would then lose requests that a
  longer wait still completes, and *timed out* is defined by the deadline.
- **Sending a request again over a new connection.** The receiver's intents would catch a write that ran twice. A read
  would run twice, and the rule that a retry says it is one (AGENTS.md R22) would be broken by the layer below it.

## How it was tested

- **Every pattern up to a bound.** `LossPatternTests` makes one request while each of the first ten datagrams, from either
  end, is lost or not, and after that every one is lost or none: 6,144 patterns, on a new connection, on a silent one and
  on one that is due for new keys, with a request of one piece and of three. For the first five datagrams it also tries every mix of arriving, being lost,
  arriving twice and arriving late: 2,048 more. CI runs a part of them, because each makes keys of its own. In each, *unreachable* is returned exactly when no byte of the request
  was handed to the gate, and the other machine is handed the request at most once.
- **On a simulated link**: 1 MB each way with one datagram in ten lost and the rest out of order, which took 3.03 MB of
  traffic and 19 s of simulated time; the largest message; seven devices whose messages together exceed the room; cuts,
  restarts, cookies that ran out, both ends starting at once.
- **Hostile input**: 150 runs in which a third of all datagrams have a byte changed, and content written by hand.
- **Eight faults were planted, one at a time.** Six were found at once. The other two were a missing check of the
  finish's device and a missing lower bound in the log of arrivals, and each led to a stronger test that finds it.
- **The encodings** against a second writer in Python, and 5.7 million inputs to `EncodingFuzz` in 46 s, clean.

All of this ran in the container, under g++ 13.3 with AddressSanitizer and UndefinedBehaviorSanitizer, and the fuzzer
under clang 23.1.7. MSVC builds it in CI only. **Nothing had gone over a real socket then**: the network gate did not
exist, and the tests stood in for it. Since then the system tests have run it over UDP on one machine
([ADR-070](ADR-070-the-system-tests.md)).

## What this forecloses

- **The datagram's header**, from the first two versions that have to talk to each other.
- **Streams.** Large data goes as messages, and the layer above asks for it by hash.
- **More than 64 requests at once to one device.** The caller waits for one to end.
