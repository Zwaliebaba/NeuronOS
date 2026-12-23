# ADR-125 — A broker without an identity

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23.

## Context

The identity broker read its device keys when it started and ended where the store held none
([ADR-050](ADR-050-the-identity-broker.md)). So a machine could become a device only by a tool that wrote keys into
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
  peer to it. It takes no message from them either
  ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md), the closed lists).
- **The one thing it does is join.** What joining is comes with the packages that need it: by a pairing code, or by a
  backup. Each ends with the broker holding a log that adds this machine's keys, and then it keeps device keys and
  starts again as a device. This ADR builds the start and nothing of the joining.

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
- What happens to the machine's keys when it becomes a device is decided with the joining: the record is to be
  forgotten in the commit that keeps the device keys.

## How it was tested

`Tests/BrokerCoreTests/KnownMachineTests`: a broker with an empty store makes keys and keeps them over a power cut; it
refuses the runtime and the store; a machine it knows makes a session with it and is taken nothing from; nobody else
makes one; keys that don't read are not replaced. `Tests/SystemTests/NewMachineTests`: a whole installation with an
empty store starts with the real launcher, store, gate and runtime, stays up, stops when asked, and has the same
keys after a restart and a power cut; beside the demonstrator's two installations it changes nothing. On Linux with g++
and the sanitizers only: no Windows build has run it yet.
