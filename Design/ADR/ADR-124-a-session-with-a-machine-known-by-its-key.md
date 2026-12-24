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

`Session::PeerName` is a kind and a name. There were two kinds at first. `Pairing` and `Lifted` are below, and `Reader`,
a machine on no list that may ask a storage node for a backup, is in
[ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md):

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
Nothing writes the list yet but a test. Backup keeps lists of its own, kept values 7 and 8
([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md),
[ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md)). The outside systems add what writes this one, from
something a person decided.

### Each kind has its own list of messages, and the list is closed

`BrokerCore/TakenMessages.h` says what a session of each kind may ask, and it is the receiving broker that goes by it.

| This machine is | The session is with | It takes |
|---|---|---|
| a device | a device | a call, a round of sync, a key ask, key events handed over |
| a device | a device whose lift it carries | nothing |
| a device | a machine | nothing yet |
| no device yet | a machine | nothing yet |
| a storage node | a machine it serves, or a reader | the messages of a backup ([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)) |

- **Whatever is not on the list ends the connection it came over**, and so do bytes that no reader takes. Nothing is
  answered. The peer stays a peer, and has to make a new session.
- This replaces [ADR-110](ADR-110-what-two-brokers-say.md)'s "what doesn't read is not answered" for devices too. One
  rule for every kind is easier to hold than two, and a device that sends what its peer can't read is of another
  version or is not what it says.
- An outside system's messages are added with it, as one line in that file, as a storage node's were.

### What a machine costs

[ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)'s bounds on what strangers cost are before anyone is known, so
they stay as they are and are shared: half-open handshakes and the rate of hellos. Everything after the finish is
counted **by kind**:

| | Devices | Machines | A pairing | Lifted devices |
|---|---|---|---|---|
| Connections | 64, 8 for one | 16, 4 for one | 8, 2 for one | 8, 1 for one |
| Requests waiting from one | 64 | 16 | 4 | 2 |
| Bytes held, each way | 128 MiB | 32 MiB | 4 MiB | 4 MiB out, 64 KiB in |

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

### A fourth kind: a device whose suspension was lifted

*Added with the lift that arrives by itself. **Not yet reviewed by the owner**, but for the one choice that was the
owner's, marked below, which is decided.*

Nobody speaks with a suspended device. So a device that was suspended and then lifted never heard of the lift: its
working key is from before the lift, every device refuses it, and it stayed out until somebody carried the signed
event to its own screen. Now a device that holds the lift hands it over.

- **Who is such a peer.** A device that the log accepts, that has a lift which asks it for a new working key, and that
  shows a working key from before that lift. It is a peer of the kind *lifted*, named as the device is, **only to the
  end that dials it**. Whoever dials in with such a key is nobody, as before. So the thief who holds the old key opens
  nothing: the only door is one your own device walks through, towards the address it has for that device.
- **Nothing goes the other way.** The kind is on no list of messages, so anything the lifted device asks over that
  session ends the connection. Your device holds at most 64 KiB of what such a peer sends, which is the answer "taken".
- **What it is sent** is one message, `PeerKeyEvents`: key events with their signatures. The lifted device takes them
  from a device it believes, through the same check as an event that a person hands in at the screen: it counts only
  if a root key signed it. Then it does what it did before when a lift reached it: it makes a new working key, starts
  again, and is a device like any other ([ADR-076](ADR-076-the-owners-door.md)).
- **It is no sync.** The store is asked nothing but to read key events at the sending end, and to keep them at the
  receiving end. Nothing of it counts for freshness at either end ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)).
- **A device that is still suspended gets nothing, and so does a removed one.** Neither is dialled, and neither is a
  peer of any kind.
- **It is tried again** for as long as the lift stands and the device is not heard as a device: at once, then after
  a minute, doubling to fifteen minutes. What was handed over is remembered in memory only.

#### The owner's choice: what the lifted device is told

**Decided by the owner, 2026-12-23: only the lift, as built.** That is only the lifts that name it and what those rest
on. The sending device reads its store's key events, starts
from the lifts, and follows what each event says it rests on. Suspensions and the inception are left out: no lift rests
on a suspension, and the device holds its inception. Nothing that happened after the lift is among them unless the
lift rests on it.

The other choice is the whole log, which is what the device gets anyway with its first sync as a device. The
difference is only who can read it before that: whoever holds the device with its old key. Lifting says you trust the
device again, so in the case that is meant there is no such reader. The narrow choice is for the lift that was a
mistake, or that was signed before the device was back in your hands: then the holder sees that the lift exists and
which root key signed it, and not each device you added since. It costs nothing in the good case, since the sync that
follows brings the rest.

What the narrow choice does not hide: the holder learns that it was lifted, and with the device key it can make the
new working key itself and be a device. That is what a lift means, and no choice here changes it. **A lift is only as
safe as your certainty about who holds the device.**

#### Limits

- The lifted device has to be at the address this device has for it, and its old session certificate has to be valid
  in time still. Otherwise the lift is brought to its screen, as before.
- This device reads all key events of its store to find the lift, at most 4,096 of them and 16 MiB. A longer log
  hands over nothing. It reads them so that a dropped event is noticed (`BrokerCore/StoredKeyEvents`).
- After the device has its new key and is away, this device dials it in vain every fifteen minutes, as it would for
  a sync. Nothing in the log says that a device has made its new key, so nothing ends the trying.
- An accepted device can hand any device key events to judge, 64 a message. Each costs a signature check and is
  refused unless a root key signed it. A device of yours could do as much through sync.

## Alternatives

- **Add such a machine to the log as a device with no rights.** Every rule that reads the log would have to know the
  exception, and one that forgot it would give a storage node what a device has.
- **One name space, and a flag beside it.** The flag is forgotten where the name is passed on. A name that holds its kind
  can't be.
- **Let the asker say what it is.** Then the list of messages is the asker's choice.
- **Answer a wrong message with a refusal.** It tells whoever probes which messages exist.
- **For the lift: let the suspended device ask.** Then a suspended device has a door to knock on, and each knock costs
  your devices a handshake and a look at the log. Dialling out costs the thief's side nothing to refuse, and yours
  one attempt per lift.
- **For the lift: a round of sync limited to key events.** It runs both ways by its nature, and the store would have
  to know a kind of peer that may be read to and never read from. One message that only goes out is easier to check.

## What this forecloses, and what is open

- The proof's format changed in place at version 1, since nothing real is stored or sent yet. Two installations of
  before and after make no session.
- A machine has one address, kept with its key. Following it to a new one is as for devices
  ([ADR-075](ADR-075-new-keys-and-a-new-address.md)), and nothing finds it again after a restart elsewhere.
- Backup asks machines with `PeerSessions::AskMachine` and `ReachMachine` (ADR-083). Machines that are not yours are asked with
  `PeerSessions::AskOutside` ([ADR-093](ADR-093-machines-that-are-not-yours.md)).
- Sixteen is a guess. It is as many as the connections, so that no machine on the list is kept out by the others.

## How it was tested

`Tests/SessionTests/PeerKindTests`: strangers are no peers unless their kind is open, and strangers that hold every
place make way for the one that is kept, without taking a device's place; a machine is asked and named by its key, neither kind is reached under the other's
name, the answerer says the kind, a wrong ask ends the connection, a machine taken off the list is cut off, and each
kind has its own room. `Tests/BrokerCoreTests/KnownMachineTests`: each thing a machine's proof has to show, taken away
or changed; a device on the list is a device, and removed it is nobody; a device of another identity is a machine;
a device takes no device's message from a machine. `Tests/BrokerCoreTests/LiftTests`: between two brokers a lift
reaches a suspended device that nobody touches, which starts again and syncs; a machine that plays the lifted device
with its old key is sent the lift and what it rests on and nothing that came after, and whatever it asks, over that
session or its own, is not answered and reaches no store; a device still suspended, or removed, is not dialled; a
lifted device is one only to the end that dials. On Linux with g++ and the sanitizers only: no Windows build has
run it yet.
