# ADR-125 — A broker without an identity

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23.

## Context

The identity broker read its device keys when it started and ended where the store held none
([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)). So a machine could become a device only by a tool that wrote keys into
its store beforehand, and those keys were known to the tool. A device that joins by a pairing code, and a machine you
restore your backup to, start with an empty store ([ADR-076](ADR-076-the-owners-door.md), "Pairing by code";
Design/Objects.md, "Off-site backup").

## Decision

**A store without device keys is that of a machine that is no device of anyone's yet, and the broker starts on it.**

- **It makes the machine's keys itself**, the first time: one to sign with and one to unwrap with, from the platform's
  generator (AGENTS.md R15). They are the keys the machine will ask to be added with, so no tool and no other machine
  ever holds them.
- **They are durable before anyone is shown them**, as the broker's kept value 5. A machine that came back with other
  keys would be another machine to whoever was told these. Keys that are there and don't read stop the start, and are
  not replaced.
- **It signs one thing**: the certificate of its session key ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)).
  `BrokerCore/MachineSigner` has no other function. No key event, no change, no call.
- **It answers the runtime and the object store with nothing.** Every call is *rejected* with detail 242, *no identity*,
  and is not read: there is nothing to check it against. So no app runs to any effect, nothing is committed for one, and
  sync has no scope.
- **It makes sessions only with machines it was told the keys of.** It has no log, so no device of any household is a
  peer to it. It takes no message from them either ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md), the
  closed lists), unless its person made it a storage node ([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)).
- **The one thing it does is join**, by a pairing code (below) or from a backup
  ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md)). Each ends with the broker holding a log that adds
  this machine's keys, and then it keeps device keys and starts again as a device.

### Joining by a code

*The messages and what each side checks are in [ADR-076](ADR-076-the-owners-door.md), "Pairing by code". This is what
the machine without an identity does (`BrokerCore/Joiner`).*

- **One call of the runtime is read: what the person asks** (call 10). It is answered only at the desk for pairing,
  with two requests: join at this address with this number, and here is the second number. The desk for backup is
  answered as well, since ADR-082 and ADR-083. Every other desk and every other call is refused as before.
- **Nothing of a join is kept.** It lasts five minutes and lives in memory. After a restart the machine waits to be
  asked again. Asked again while one runs, it begins anew.
- **It asks whoever answers at the typed address**, and only that address, with its machine keys as the proof.
- **What it is handed, it judges by itself**, from the inception event whose name the code was of. It takes the events
  only if one that counts adds a device with exactly its signing and unwrapping keys.
- **Suspensions are left out, and what rests on one.** A suspension is an item of its signer's signing chain, and the
  store takes it only with that chain. Those events come with the first sync. The log is judged without them, as it
  will be at each start until then.
- **The devices that those suspensions name are kept beside the log** (findings 14 and 17), in broker kept value 9,
  written by the same commit, with the name of the device that handed the log over. None of them is an accepted
  device here, whatever the events say: no session, no sync, nothing that counts for freshness. Otherwise the new
  device would take a stolen device for one of yours, which is the one thing a suspension is for.
- **The list ends, and is forgotten, after a round of sync that has read the log of the device that told it to its
  end.** Then this device holds the suspensions themselves and their lifts. A round with another device of yours does
  not end it: that one may have been off since before the suspension and hold none of it. The device that told is the
  one whose keys the code was of, and the machine joins only if the log it was handed names those keys as an accepted
  device.
- The names are not checked against signatures, which need certificates that come by sync too. A name that is there
  wrongly keeps one device out until that round, and only the device you sat at could have put it there. A device
  that was suspended and lifted before the pairing is kept out for that long as well. **If the device that told is
  removed before such a round, the names stay withheld at the new device for good**: remove those devices, or remove
  the new one and add it again at another device.
- **It makes its first working key** from the platform's generator, and the certificate is signed by the keys the
  machine was added with. So `BrokerCore/MachineSigner` now signs a second thing: this one certificate. It is in force
  for 365 days, as the fixture tool's are.
- **The last commit makes it a device** (finding 19). One commit of the store holds 64 entries, and an event with its
  signatures is two. So the events go in parts of at most 30, in the order in which each rests on those before it.
  The last part holds the rest of the events, the certificate, the keys as a device's (kept value 1), the list of
  devices it was told are suspended, and the machine's keys forgotten (kept value 5). So no start finds keys without
  a log. A start may find events and no keys: that is a machine that is no device yet, and it serves nothing. Then
  the broker ends with status 3 and the launcher starts it again, as after a lift.
- **A second try goes on from what an earlier one left.** Before it keeps anything, the machine reads which key
  events its store holds, and keeps none of them twice. If one of them is not in the log it was handed, it is of
  another identity, or the log has dropped it as spent since, and the machine gives up: its store has to be erased
  first. That is found only after a root key
  has added the machine, since nothing says earlier which identity it will be.
- **If the store does not say that it kept the commit**, the broker ends all the same, and the next start goes by what
  the store holds: a device, or the machine it was.

The rest of the installation starts as always. The launcher starts the same services, and each finds a broker that
refuses it.

**The keys lie open in the store**, as a device's do in this stage (ADR-050): the record says its sealing is *Open*.
They are fixture-grade until key hardware seals them.

## Alternatives

- **Let a tool write the keys.** That is what there was. The keys are then known outside the machine.
- **A program of its own for joining.** Two programs would hold the right to the gate and to the kept values, and the
  launcher would have to know which to start. The broker is already the one process that holds keys.
- **Serve the runtime what needs no identity.** Nothing does: every answer rests on the log.
- **Keep the machine's keys in memory until it has joined.** A power cut in the middle of a pairing would make it
  another machine, with a code the person has already read.

## What this forecloses, and what is open

- **A machine with an empty store looks like a working installation that does nothing.** The broker says on the console
  that it is no device yet. A screen has to say it too.
- **Nobody can tell a new machine from one whose store was emptied.** A device whose store is deleted starts as a
  stranger with new keys, and its old place in the log is lost with its keys. That was so before, and now it starts
  instead of ending.
- The machine's own clock has no time floor: nothing signed has reached it.
- **The joining runs between whole installations with the real object store**, simulated, since 2026-12-23
  (`Tests/SystemTests/JoinedMachineTests`), with a stand-in for the screen. It was never run on two machines.
- **A machine that joined keeps the address the person typed for the pairing**, as where the device that added it
  is, and finds the others through that device ([ADR-140](ADR-140-where-your-devices-are.md)). Before that an
  installation knew one address for all its other devices, and three did not all reach each other.
- **One way at a time.** While a join is under way the backup desk refuses to begin a recovery, and while a recovery
  is under way and has not failed the pairing desk refuses to join, both with *busy*. Each would keep a log and this
  machine's keys as a device's, and the store would hold parts of both. A recovery that was begun and neither failed
  nor finished holds the pairing desk until the installation starts again.
- **Where a root key signed for the machine's keys before the second number is typed, the screen may get no answer to
  that number**: the machine is a device at once, and its broker has started again. The screen has to ask what the
  machine is, and not wait for the answer.
- **Until it has synced with the device you sat at, the new device knows who is suspended only by name**, as that
  device told it. It
  takes none of them for a peer. It does not know of a suspension made after the log was read for it, as no device
  does before a sync. More than 256 suspended devices, and it does not join.
- The new device's store holds no certificate but its own. It learns the others from session proofs and by sync.

## How it was tested

`Tests/BrokerCoreTests/KnownMachineTests`: a broker with an empty store makes keys and keeps them over a power cut; it
refuses the runtime and the store; a machine it knows makes a session with it and is taken nothing from; nobody else
makes one; keys that don't read are not replaced. `Tests/BrokerCoreTests/JoinTests`, between whole
brokers: a machine with an empty store joins by a code, starts again as a device and carries a sync message to the
device that added it; somebody in the middle with keys of its own gets a code that does not match, and the machine
asks it for nothing; the log of another identity is not taken and the log of the named one is; nobody opens a pairing for
keys it does not hold; a flood of strangers during a pairing stops neither the pairing nor a device's session; without
the number no pairing begins; a machine dials only when asked, and both sides stop after five minutes; only a device
somebody sits at opens a pairing. From the attack review of this package (`/review/p46-findings.md`, findings 13
to 16): whoever answers in the approving device's place after both numbers were typed is asked for nothing; a new
device is no peer of a device it was told is suspended, and forgets the list after a sync with the device that told it, and after no other; a device suspended
during its pairing approves nothing more; an event that the store drops between two parts leaves no gap in what is
handed over. `Tests/SystemTests/NewMachineTests`: a whole installation with an
empty store starts with the real launcher, store, gate and runtime, stays up, stops when asked, and has the same
keys after a restart and a power cut; beside the demonstrator's two installations it changes nothing. On Linux with g++
and the sanitizers only: no Windows build has run it yet.

`Tests/SystemTests/JoinedMachineTests`, between whole simulated installations with the real stores, gates and brokers,
and the fixture's root key as the holder of the root key: after the demonstrator has run, a machine with an empty store
joins the center by a code as a home device somebody sits at; before a root key has signed it holds nothing of the
identity; then every change the center held comes to it by sync, and the certificate it signed goes to the center;
after a restart of each, an event that a root key signs at the one reaches the other, both ways, which also shows that
the new device's view of the log counts as fresh. With the link between the two cut after the joining, the test fails.
With a log longer than one commit holds, the power is cut at the new machine when the first part is kept, when the
record with its keys is first in its store, and when it has said that it is a device: each time it starts as nobody's
machine with the keys it had, or as the device, and where it is nobody's a second pairing makes it the device without a
second signature of the root key. One run, one seed, on Linux.

The joining machine and the machine that comes back from a backup keep a log by the same code since then
(`BrokerCore/Adopting`).
