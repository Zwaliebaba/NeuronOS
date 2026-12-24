# ADR-110 — What two brokers say to each other

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.

## Context

[ADR-052](ADR-052-datagrams-and-the-session.md) gives the brokers of two machines a session that carries a request and
brings back an answer, and reads neither. [ADR-043](ADR-043-the-canonical-encodings.md) has the call and its answer as
they are signed. Between them is a layer nobody had described: what has to come along so that the receiver can check a
call, and how the object stores' messages travel.

## Decision

`Encoding/PeerMessages.h` began with two requests and an answer to each, in the canonical encoding with a version in
front. Later records added others: key asks ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)),
pairing ([ADR-076](ADR-076-the-owners-door.md)), key events handed over
([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)) and backup
([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)).

| Request | Holds | Answer |
|---|---|---|
| `PeerCall` | the call's place, its bytes, its signatures, its credentials | the answer's bytes, and the credentials of the handles in it |
| `PeerSync` | the time left, and a message of the object stores | an outcome, and the other store's message |

- **The place and the signatures stand beside the call.** A first send is signed by its link, which is made of its
  place. With both outside, the signature is checked before the call is read (ADR-050).
- **None of it is signed as a whole.** Each part proves itself or proves nothing. What stands beside a signed call only
  says where to look.
- **Every call brings every credential that it rests on**: the signer's certificate, the token and all it was handed on
  from, the hosting decisions, and the certificates of whoever signed those. The receiver keeps what is new to it. It is
  a few kilobytes for each call, and the receiver never has to ask back before it can decide.
- **Events of the log do not come along.** They reach a machine by sync. A call that cites a position the receiver
  doesn't hold is judged by what it holds, and one that rests on a device it has not heard of is answered
  `TooFarBehind`.
- **The time left travels, and never a time of day**, since the clocks of two machines may differ.
- **What doesn't read is not answered**, and since [ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md) it
  ends the connection it came over. The asker's deadline ends the request. An answer would tell a stranger that
  something is there that understands it.
- **The broker does not read what the stores say to each other.** The asking store names the objects a message is about,
  and the egress check goes by those names.

A call may hold 256 KiB beside its values. A larger answer is `ResultTooLarge`, on either machine.

## Alternatives

- **Send credentials only when they are asked for.** Smaller, and each first call to a machine would take two round
  trips and a state in between. The kilobytes go once in a call whose handshake is as large.
- **Put them in the call itself.** They would be signed over again, and a retry with a new token would be another call.
- **Let the stores have a session of their own.** The egress check would then not be in one place (AGENTS.md R23).

## What this forecloses

Two machines have to speak the same version. The version is in front of each message, and which ones a device accepts is
not agreed on yet. That is needed once two installations are not updated together.
