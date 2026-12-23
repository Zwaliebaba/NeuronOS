# ADR-124 — A session with a machine known by its key

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23.

## Context

[ADR-074](ADR-074-who-is-at-each-end-of-a-session.md) gives a session two ends that each prove which **device of
yours** they are. Some machines you have to talk to are not devices of yours, and can't prove that:

- a **storage node** that holds your backup, and the machine you restore to, which is no device yet (Design/Objects.md,
  "Off-site backup");
- a **machine that stands in for an outside system**;
- later, a device that asks to join and a device that is suspended, which get kinds of their own
  ([ADR-125](ADR-125-a-broker-without-an-identity.md) and the steps after it).

What these have in common is that you know the machine by a key, and that it must never pass for a device.

## Decision

### A peer has a kind, and the kind is part of its name

`Session::PeerName` is a kind and a name. There are two kinds now:

| Kind | Named by | Who says it is one |
|---|---|---|
| `Device` | the event that added it | the key-event log |
| `Machine` | the name of its signing keys | a list this machine keeps |

- **A machine is named by its keys and never by a device.** No code that asks "which device is this" can be handed one:
  the broker's parts that take a device take the name only where the kind is `Device`.
- **The receiver decides the kind.** It is what `SessionIdentity::OwnerOf` returns for a proof. Nothing the other end
  sends says "treat me as".
- **The asker says the kind it wants**, and a finish from a peer of another kind under the same 32 bytes is no answer
  to it.

### What a machine shows

`SessionProof` begins with the machine's signing keys in full, for both kinds. A device's proof is as it was: its keys
signed its working key's certificate, and the working key signed the session's. A machine that has no working key
signs a `MachineSessionCertificate` with its own keys: its name, the session key, and the times it is in force. That
record has a hash kind of its own (42), so no signature made for it is a signature over anything else.

The broker decides by the keys alone which of the two it looks at:

1. **Keys that the log names as a device's are judged as that device, and as nothing else.** The device is accepted or
   there is no session. A device that was removed or suspended does not come back as the machine somebody was told
   the key of, and a device's own keys never sign for a session without a working key.
2. **Any other keys make a session only if they are on the list**, and then the proof has to hold by itself: the
   signatures, the session key that the handshake proved, the times, and at most 48 hours. With an identity the
   algorithms have to be ones the log accepts.

A machine on the list may show a working key as a device does: it may be a device of somebody else. It is a `Machine`
here all the same, named by its keys.

**What a machine's proof shows is that the other end holds the key, and no more.** Whether its owner still trusts it is
not known here. You take it off the list.

### The list

The broker's kept value 6 holds up to 16 machines, each with its keys and its address. The broker reads it when it
starts. A list that does not read stops the start: going on without it would look like machines that are away.
Nothing writes the list yet but a test and the fixture tool's successors. Backup and the outside systems add what
writes it, each from something a person decided.

### Each kind has its own list of messages, and the list is closed

`BrokerCore/TakenMessages.h` says what a session of each kind may ask, and it is the receiving broker that goes by it.

| This machine is | The session is with | It takes |
|---|---|---|
| a device | a device | a call, a round of sync, a key ask |
| a device | a machine | nothing yet |
| no device yet | a machine | nothing yet |

- **Whatever is not on the list ends the connection it came over**, and so do bytes that no reader takes. Nothing is
  answered. The peer stays a peer, and has to make a new session.
- This replaces [ADR-110](ADR-110-what-two-brokers-say.md)'s "what doesn't read is not answered" for devices too. One
  rule for every kind is easier to hold than two, and a device that sends what its peer can't read is of another
  version or is not what it says.
- A storage node's messages and an outside system's are added with them, each as one line in that file.

### What a machine costs

[ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)'s bounds on what strangers cost are before anyone is known, so
they stay as they are and are shared: half-open handshakes and the rate of hellos. Everything after the finish is
counted **by kind**:

| | Devices | Machines | A pairing |
|---|---|---|---|
| Connections | 64, 8 for one | 16, 4 for one | 8, 2 for one |
| Requests waiting from one | 64 | 16 | 4 |
| Bytes held, each way | 128 MiB | 32 MiB | 4 MiB |

A connection that has to go makes room within its own kind. So machines known by a key can't keep your devices out,
and your devices can't keep them out.

### A third kind: whoever dials while a pairing is open

*Added with the pairing messages ([ADR-076](ADR-076-the-owners-door.md), "Pairing by code").*

A machine that asks to join is on no list and in no log. So a kind can be **open**: `Endpoint::SetOpenKind`. While it
is, anyone is a peer of that kind whom the identity names as one **when this end answers a handshake**. Such a peer is in
no list. It is a peer for as long as it has a connection, and closing the kind ends them all.

- **At a device, the kind *pairing* is open only while a person has a pairing open**, which is five minutes. The
  stranger's proof is a machine's, and it is named by its signing keys. Devices and known machines are judged as
  before and are never peers of this kind. One thing is new: keys that the log names, shown in a machine's proof while a
  pairing is open, are a peer of the pairing. That is the machine that was just added and has yet to be handed the log.
  It has no working key, so it can show no device's proof, and it gets no device's messages.
- **At a machine without an identity, whoever answers where it dials is the peer it asks**, of the same kind and with
  no name, since it can't know who that is. That holds only while a person has asked it to join
  ([ADR-125](ADR-125-a-broker-without-an-identity.md)), and only for the handshake it starts.
- **It takes the pairing's messages and no other**, and no other kind takes those.
- **Strangers can't keep out the machine that is meant.** When all eight places are held, the peer that has held one
  longest makes way for a newcomer. `Endpoint::Keep` exempts one peer: the approving device calls it for the machine
  that sent the pairing's number. None of this touches a device's place or a known machine's.

The bounds before the finish are shared with every stranger and are unchanged.

## Alternatives

- **Add such a machine to the log as a device with no rights.** Every rule that reads the log would have to know the
  exception, and one that forgot it would give a storage node what a device has.
- **One name space, and a flag beside it.** The flag is forgotten where the name is passed on. A name that holds its kind
  can't be.
- **Let the asker say what it is.** Then the list of messages is the asker's choice.
- **Answer a wrong message with a refusal.** It tells whoever probes which messages exist.

## What this forecloses, and what is open

- The proof's format changed in place at version 1, since nothing real is stored or sent yet. Two installations of
  before and after make no session.
- A machine has one address, kept with its key. Following it to a new one is as for devices
  ([ADR-075](ADR-075-new-keys-and-a-new-address.md)), and nothing finds it again after a restart elsewhere.
- Nothing yet asks a machine anything: `PeerSessions::AskMachine` and `ReachMachine` are there for backup and the
  outside systems.
- Sixteen is a guess. It is as many as the connections, so that no machine on the list is kept out by the others.

## How it was tested

`Tests/SessionTests/PeerKindTests`: strangers are no peers unless their kind is open, and strangers that hold every
place make way for the one that is kept, without taking a device's place; a machine is asked and named by its key, neither kind is reached under the other's
name, the answerer says the kind, a wrong ask ends the connection, a machine taken off the list is cut off, and each
kind has its own room. `Tests/BrokerCoreTests/KnownMachineTests`: each thing a machine's proof has to show, taken away
or changed; a device on the list is a device, and removed it is nobody; a device of another identity is a machine;
a device takes no device's message from a machine. On Linux with g++ and the sanitizers only: no Windows build has
run it yet.
