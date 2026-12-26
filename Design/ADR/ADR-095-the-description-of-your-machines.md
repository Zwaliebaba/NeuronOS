# ADR-095 — The description of your machines, and what you choose about placement

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P31).

## Context

[Execution.md](../Execution.md#placement) has each device read a shared description of your machines, a merged object
that holds measurements only. It also gives you weights and overrides, and has an override recorded. None of the three
had a form.

## Decision

### The description

**It is a merge object of its own, type 12**, that belongs to no task. So it is on your home and cache devices and on no
node, like the workspace ([ADR-087](ADR-087-the-workspace-as-merge-objects.md)). `WorkspaceCore/Machines.h` reads and
writes it. It is one flat map. A key is a byte, the machine's name, and for two kinds something more:

| Key | Value |
|---|---|
| 1 hardware, machine, kind (1 GPU) | 1 there, 0 not there |
| 2 memory, machine | the most one instance may have, in bytes |
| 3 region, machine | 1 to 32 lower-case letters, digits and hyphens |
| 4 latency, from, to | microseconds, there and back |
| 5 cost, machine | millionths of a cent for an hour |
| 6 energy, machine | 1 mains, 2 battery, 3 battery low |

Numbers are eight bytes, little-endian.

**There is no entry for a role or a place**, and the type that reading gives has no field for one. Both come from the
key-event log and are handed to placement beside the measurements. So a device that writes the description can make
itself look fast and cheap, and can't make itself trusted. A test writes every entry in favor of a rented node, and the
node is still left out of sensitive work.

**The region is an exception to look at.** It is a constraint, and it stands on what any home or cache device of yours
wrote. A wrong region lets placement plan work where it may not go. The egress check has to decide that by itself.

**What two devices wrote apart and differs is unknown** until one writes it again, and unknown fails a constraint. This
is the one place where [ADR-087](ADR-087-the-workspace-as-merge-objects.md) shows both and this does not: a person can
pick one of two names, and a scheduler can't pick one of two regions.

**A latency is written again only when it has doubled or halved**, and by one device for one machine at most once an
hour. The object keeps every version. Up to 2 ms all are alike, so machines beside each other write nothing. It is
measured by the encrypted session with one of your devices, evened out over its last round trips. A session
that only showed that the other is there measured nothing yet. A node writes none.

### What you choose

**Your choices are in the workspace, not in the description**, which holds measurements only
(`WorkspaceCore/PlacementChoices.h`). They take three kinds of key there:

| Key | Value |
|---|---|
| 9 | the object that describes your machines |
| 10 machine for an object, object | the machine you chose |
| 11 weights, energy state (0 for all others) | four numbers of two bytes: data, latency, cost, energy, each at most 1000 |

Kind 12 is not one of them: it is what you typed back from paper ([ADR-107](ADR-107-how-neuroncore-asks-you.md)).

**That is the record of an override**: every version of the workspace stays, signed by the device that made it. What is
not recorded is each placement that followed from it.

- **Two machines chosen apart are both shown, and neither counts** until you choose again.
- **Different weights set apart give way to the default.**
- **Of two descriptions made apart, every device reads the one with the lower name.** What is only in the other is not
  read. The runtime creates an empty description right after the first workspace and lists it there
  (`WorkspaceHost`), so that this stays rare. Where that is cut off, or the workspace is older, whoever first describes a
  machine makes one.
- **A workspace or description that a node made counts for nothing**, as with every object of the workspace.

## What this forecloses

- **A node ranks without a description**, a choice or your weights, because it holds neither object.
- **Measuring energy and cost is deferred** by Execution.md. You type them in on the page of a machine, and nothing notices when
  its plug is pulled ([ADR-107](ADR-107-how-neuroncore-asks-you.md)).
- **Entries of a removed device stay.** They name nothing that is ever offered again.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, through the stand-in test framework.
`WorkspaceCoreTests`: each entry written and read, values that don't read, and two copies that wrote apart and then met.
`PlacementCoreTests`: the ranking over a description, and the node that praises itself. Both work on bytes in memory; no
store and no second device took part. `SystemTests`: the first task at one of two simulated installations makes one description, and
both hold it.
