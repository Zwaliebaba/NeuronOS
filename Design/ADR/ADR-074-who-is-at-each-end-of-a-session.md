# ADR-074 — Who is at each end of a session

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without waiting for a review of
each choice.

## Context

[ADR-040](ADR-040-the-session-handshake.md) agrees on keys and shows that the other end holds the private half of a
session key. It leaves open whose key that is, and [ADR-052](ADR-052-datagrams-and-the-session.md) carried a null cipher
until this was settled. [Vision.md](../Vision.md#open-topics) asks for "both ends shown to be the devices your key-event
log names".

## Decision

### The session key and its certificate

- **A session key is drawn when the broker starts, and again each day. It is in the broker's memory and nowhere else.** So
  there is none to take from a disk or a backup, and the device's stored keys stay as they are. It is also drawn again
  when the device's time was wrong and is put right, because its certificate has the wrong time in it.
- **The working key signs a session certificate for it**: the device, the name of the working key's certificate, the
  session key, and from when until when. It counts for 48 hours: a day of use, and a day that two clocks may differ
  ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)). Its hash is of kind 22.
- **It is not an item on the signing chain and not in the log.** It says nothing that a third device has to judge later.
- **The working key's own certificate goes along, with its signatures.** A device that renewed its working key while
  another was away could not reach it otherwise: the news comes by sync, and sync needs a session.

| Record | Fields after the version |
|---|---|
| Session certificate | device and working-key certificate, 32 bytes each; session key, 32; issued and expires, 8 each |
| Session proof | working-key certificate, its signature record, session certificate, its signature record; each with a length of 4 bytes |
| Introduction | the starter's and the answerer's connection ID, 8 bytes each; the proof, with a length of 4 bytes |

With Ed25519 an introduction takes about 570 bytes, so a reply takes two datagrams and a finish one.

### In the handshake

- **Each of the three messages begins with two bytes of version, 2.** They are also the prologue, so both ends hash what
  they believe they speak.
- **The reply and the finish each carry an introduction, encrypted.** The connection IDs in it have to be those of the
  datagrams, which nothing else in the handshake authenticates.
- **A reply or a finish that is wrong in any way changes nothing.** ADR-040 has every failure end the handshake, and in
  `Crypto` it still does. So the session reads each message on a copy of the handshake: the copy ends, and the handshake
  waits for the real message. Otherwise one forged datagram, sent in time, would cost a machine its handshake. A starter
  writes one finish and then has no handshake any more, so no key and no nonce gets a second use.
- **A finish that is authentic and shows nothing ends the handshake.** Only the starter can have written it, and no better
  one will come.
- **A starter sends one hello for a minute at most**, and then begins again with new keys. So a machine that was away for
  days is not met with a certificate that has run out.
- **What is sent again is the same bytes.** The gate drops a second hello or reply that differs (ADR-051), and a machine
  that repeats a hello is known by its ID, its address and the handshake's bytes.

### What the broker checks

*Since [ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md) a proof begins with the machine's signing keys,
and a machine that is no device of yours may be a peer of a kind of its own. What follows is the check of a device, and
it is unchanged. The bounds on connections, requests and bytes are counted for each kind apart.*

A session certificate that lasts longer than 48 hours is refused, whatever it says.

Nothing is read further than its framing before it is known who signed it:

1. The working key's certificate has one signature, by the keys of a device in the log.
2. That device is the one the certificate names. It is neither suspended nor removed, and has been certified anew since
   a suspension was lifted. The certificate's algorithms are accepted, and it is in force.
3. The session certificate has one signature, by that working key. It names this device, this certificate and the session
   key that the handshake has just proved, and it is in force.

What the working key's certificate cites need not be here. That is why it is not taken into the book of credentials
from here: sync brings it, with what it rests on.

- **The starter knows whom it wants**, and sends no finish to anyone else.
- **The answerer learns who is there from the finish alone.** Until then the device is unknown, so the bound on half-open
  handshakes is by sender: 64 in all, and 8 for each address, which for IPv6 is its first 64 bits. Whoever has the most
  loses the oldest, so a flood pushes out its own.
- **How many handshakes strangers get has a rate too.** One costs the answerer 1.4 ms, and whoever has a cookie can ask for
  it. A sender gets 8 at once and then 4 in a second. All that this machine doesn't know get 64 at once and then 50 in a
  second, which is less than a tenth of one processor. A machine at exactly the address and port of a session, or of one
  that this machine has asked for something, counts for neither and has a rate of its own. So strangers can't use up what
  it needs, nor can a neighbor in its network. A hello beyond the rate is dropped as if it had been lost. A forged finish
  costs 2 µs.
- **The starter doesn't know that the answerer took its finish.** It may have been lost, or the answerer may not know the
  starter's device. So a new connection carries nothing and counts as nothing until something authentic arrived on it.
  Without it the machine is dialed again, after twice the time from the first hello to the reply, but at least one second
  and at most three. The connection is kept for a minute beside that: the way may have been cut for a moment, and the
  answerer may have sent something on it. If it is heard then, it serves. A first request leaves after four round trips:
  cookie, handshake, and a sign of life.
- **One device has at most 8 connections**, of the 64. The ninth takes the place of the one that has been silent for the
  longest, and rather one that carries nothing. So a device that was taken over can't keep the others out.
- **When the log says that a device is suspended or removed, its sessions end at once.** So do those that rest on a working
  key from before a suspension that has been lifted, also when both events come together and the device never looked
  suspended. For that each connection keeps the proof it was shown, and it is held against the log at each change.
- **That a certificate runs out ends no session.** A connection is closed after a day at the latest
  ([ADR-075](ADR-075-new-keys-and-a-new-address.md)).

### With an installation that has no encryption

**The two don't talk, and neither says why.** The first stage's greeting was version 1 and this is version 2. Each drops
the other's messages without an answer, and a request ends as *unreachable* with no part of it sent. There is no setting
that brings the null cipher back, and its code is gone: a fallback that exists is one that somebody on the network can
ask for. Both machines have to be brought up to date, and until then each looks to the other as if it were off.

## What this gives, and what it does not

- **Who has the disk but not the device's key has no session.** Who copies the broker's memory can pose as the device until
  the session certificate runs out, 48 hours at most, and with the working key for as long as that is certified.
- **Two clocks more than a day apart make no session.** The one that is wrong gets no sync, and so no help. Only its wall
  clock, or a lowering of the time floor by a root key, brings it back.
- **A suspended device is not told so**, and one whose suspension was lifted has to be certified anew before it reaches
  anybody.
- **The proof of who is there does not hold against a quantum computer** that exists while the session is made (ADR-040).
- **An answerer shows its device's name and certificate to whoever completes a cookie and a hello.**
- **Somebody on the way who copies a real finish can change its end**, and each such copy costs the answerer two X25519
  operations, until the handshake is ten seconds old. The same goes for a reply and the starter. Nothing bounds that rate
  but the way itself, and whoever is on the way can do worse.
- **A device at an address this machine doesn't know yet can be kept out** for as long as a neighbor in its network keeps
  asking for handshakes, or somebody with many networks does. One IPv6 /48 has enough of them.
- **A review by another session of the same model found twelve things**, which are mended here and in ADR-075. No independent
  expert has looked at it, and it is not for real data before one has.

## What was weighed and not chosen

- **A session key certified by the device key**, with the working key's certificate. It would have to be stored, or the
  device key would have to be used at every start, and with a security key that takes a touch.
- **The working key as the session key.** One secret for signing and for agreeing on keys, on two forms of one curve. It
  saves a certificate and ties two proofs of security together that were made apart.
- **Only the certificate's name in the proof.** It saves about 270 bytes, and leaves out the device that renewed its key.
- **Naming the device in the hello**, so that the answerer can refuse strangers early. It would name your device to
  everyone on the way.
- **An answer of "I don't speak version 1".** It would be unauthenticated, so nothing could be built on it, and anyone
  could send it.

## How it was tested

- **`KeyAgreementTests`**: a forged reply and a forged finish are refused and the real ones still taken, IDs that were
  changed, a proof for another key, other versions, a key that changes in the middle.
- **`SessionProofsTests`** takes away one thing at a time: a changed bit in every byte of a proof, another device's working
  key, a device key that signs for a session, a stranger's certificate, times that have run out or lie ahead, suspended,
  lifted, removed. **`HostileInputTests`** changes bytes in whole sessions, floods the half-open handshakes, and sends the
  first stage's greeting.
- **`InterferenceTests`** has the review's attacks: strangers with one address and with many, a neighbor in
  the same network, a device that takes every
  place, a proof that no longer stands, messages that are three days late, a link with 1.2 seconds of round trip, a cut right
  after the handshake, and 10 runs in which every message of three machines is sent again to any of them from any address.
- **Two brokers** with real signatures talk on the simulated platform while the power is cut, the gate is replaced and
  the days go by.
- **The system tests** ([ADR-070](ADR-070-the-system-tests.md)): two whole installations go through the demonstrator's four
  steps over it, on links that lose datagrams, with processes ended and the power cut.
- The three records against a second writer in Python, and 5.6 million inputs to `EncodingFuzz`, clean.

It ran in the container, under g++ 13.3. **Nothing had gone over a real socket then**; the system tests have since run
it over UDP on one machine ([ADR-070](ADR-070-the-system-tests.md)).
