# Execution and placement

**Status:** first design, agreed with the owner; last changed 2026-12-19. It covers the scope set
in [Vision.md](Vision.md#scope-of-the-first-design), and builds on [Identity.md](Identity.md) for
principals, capabilities and trust, on [Objects.md](Objects.md) for state, on
[Platform.md](Platform.md) for what keeps instances apart, and on [Components.md](Components.md)
for what an app is made of.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## Components

- **An app is one or more components of P-code**, compiled from C by NeuronCore's own compiler
  ([Components.md](Components.md)). A component is stored and synced with the app
  it is part of. Its identity is the hash of the component itself ([Objects.md](Objects.md#what-an-object-is)).
- **An app comes with a manifest** naming its publisher, its version, the hash of each of its
  components — one build for each version of P-code it is published for — and the links between
  them. The publisher signs the manifest. What a component asks
  for is in the component itself, and so is covered by its hash
  ([Components.md](Components.md#the-component-file)).
- **The signature is checked, and the component is verified, before it runs.** Apps are trusted
  for now ([Identity.md](Identity.md#trust-and-threats)), and for now the only accepted publisher is
  you. An app you didn't write runs once you **countersign** it, which is how you say you trust it.
  Your signature is the one on the version of the app's object that you write
  ([ADR-096](ADR/ADR-096-publishing-an-app.md)).
  Accepting other publishers' signatures directly is a later extension. Verifying means checking
  that the component is well-formed P-code that uses only what the runtime supports; a malformed
  one is refused, not run. The runtime trusts no compiler
  ([Components.md](Components.md#p-code)).
- **Its typed interface is its request for authority.** An interface is a C header, and the
  interfaces a component imports list what it needs ([Components.md](Components.md#interfaces)).
  Starting it means handing it a capability for each of them, and it can reach nothing it wasn't
  handed (AGENTS.md R19). An import names what it *asks* for; what it *receives* is decided when
  it starts, and may be narrower.

## Instances

An **instance** is a component, the capabilities it was handed, and the machine it runs on.

- **Each instance runs in its own process**, so the platform, and not the runtime alone, keeps
  instances apart. The process is confined: it holds no socket, can open no file and holds no key,
  and reaches everything through the one channel it was handed
  ([Platform.md](Platform.md#confinement)). Several instances inside one process may come later,
  where measurements show it is worth it; that would be a new decision, because the egress check
  rests on this one.
- **No state lives only in an instance.** Everything an app needs to keep is written to objects.
- **An instance holds one component, or several joined by fused links** *(follows)*. An app whose
  components are joined by splittable links runs as several instances, each placed on its own
  ([Components.md](Components.md#components-and-links)).
- **Moving an instance means restarting it elsewhere.** The instance stops on one machine and starts
  fresh on another, and its state is already wherever its objects are. There is no live migration.
- **Work done since the instance's last object write is lost on a move.** Apps write their progress
  to objects as they go, and a long computation records checkpoints.
- **When an app's work is unreachable, the device you are on starts its own.** If your phone is
  offline and the task's work is running on the laptop, the phone starts a second work instance
  locally. The task's objects are already there, because unfinished tasks are pinned everywhere
  ([Objects.md](Objects.md#where-data-lives)). The two instances write the same objects, merge
  objects reconcile their changes when the devices meet, and an object decided by one device fails
  as *not committed* on the side that can't reach its deciding device.
- **Every app must therefore tolerate a sibling instance** running on another device at the same
  time, writing the same objects. Because no state lives only in an instance, this is the same
  discipline that makes moving an instance possible, not a new one.
- **An instance can be started by a call.** An object bound to a component is an *active object*:
  calling it starts an instance on one of its hosts, and the instance stops when idle
  ([ActiveObjects.md](ActiveObjects.md)).
- **Siblings can't both cause the same outside effect.** An effect outside your devices
  is dispatched only through the task's effects journal, on one deciding device, under one intent
  ID ([Workspace.md](Workspace.md#the-effects-journal)). A sibling that can't reach that device gets
  *not committed*, not a second booking.

**Resource ceilings come before less-trusted apps.** Because apps are trusted, the first design does
not limit an instance's CPU time, memory, I/O or host calls. Running any app you don't fully trust
needs those ceilings first, together with a check that a handle from one instance can't be used by
another. P-code already counts an instance's steps, and can pause it when a budget runs out
([Components.md](Components.md#the-p-code-machine)); what is not yet decided is the budget.

## Machines

| Machine | Trusted | Holds data | Example |
|---|---|---|---|
| **Your home and cache devices** | Yes | Home: everything. Cache: recent and pinned objects. | laptop, phone, server |
| **Your nodes** | With what is placed on them. A rented one, never with a sensitive task. | Only the active objects placed on them and what those own | a central machine in a datacenter, an edge machine at a site |
| **Untrusted compute** | No | Only what passed the egress check for its work | somebody else's machine |
| **A storage node** | No | Ciphertext only | the off-site backup |
| **A relay** | No | Nothing. It passes on traffic it can't read. | a machine that forwards between two of yours that can't reach each other directly |

**Every machine in this table runs NeuronCore**, on a platform that has a port, and is reached in
its protocol over UDP. Which platform a machine has is not visible to the others and plays no part
in placement *(follows)*. Nothing else is reachable in the first design
([Vision.md](Vision.md#scope-of-the-first-design)).

Untrusted compute sees everything it is given, so [egress](#egress) decides what it may be given at
all. What it is given is content, never an object's key
([Objects.md](Objects.md#encryption-and-keys)). Every untrusted machine declares the **region** it
runs in, so residency can be checked.

## Placement

**The device you start an app on decides where it runs.** There is no central scheduler, so
placement works offline and has no single point of failure. To decide, each device reads a shared
description of your machines: their hardware, region, measured latency, cost and current energy
state. That description is itself a merged object, synced across your devices.

**What a machine *is* does not come from that description** *(follows)*. Whether a machine is yours,
its role, and whether a node is on your premises or rented are root-signed facts in your key-event
log ([Identity.md](Identity.md#device-lifecycle)). The merged description holds measurements only,
so a device that can write it can't promote itself.

A placement is made in two steps:

1. **Hard constraints filter the candidate machines:**
   - Work on sensitive data stays on your devices
     ([Workspace.md](Workspace.md#sensitivity)), and never goes to a rented node.
   - If the task restricts where its data may go, the machine's region must be allowed.
   - The machine can reach the objects the instance needs.
   - The machine is cleared for those objects: a node only for what was placed on it
     ([ActiveObjects.md](ActiveObjects.md#nodes)).
   - The machine has any hardware the component requires, such as a GPU.
   - The capabilities the instance needs are valid there.
2. **The remaining candidates are ranked** by latency, cost and energy, with weights you set.
   Weights can depend on the situation: a phone on battery weights energy more heavily.

**"Run where the data is"** is the default ranking, and it settles most cases by itself.

**Every placement explains itself**, for example "ran on server: the data lives there, and the phone
is on battery". You can override any placement, and the override is recorded.

How the constraints are judged, the weights and what an explanation holds are in
[ADR-094](ADR/ADR-094-how-placement-chooses-and-says-why.md), and the description of your machines in
[ADR-095](ADR/ADR-095-the-description-of-your-machines.md); neither is reviewed yet.

**Placement is a plan, not the protection.** A device may place work using a view of your tasks
that is out of date. What actually stops sensitive data leaving is the egress check, made at the
moment data is sent.

## Egress

**Every byte that leaves your devices passes an egress check, on the device sending it, at the
moment it is sent.** That covers content sent to untrusted compute, prompts sent to a cloud model,
data sent to an outside system, and anything derived from your objects — summaries, results, logs
and diagnostics. The identity broker makes the check, and no other path out exists (AGENTS.md R23).

In the first design a cloud model and an outside system are **mocks**: NeuronCore machines labelled
as untrusted compute or as an outside system, because nothing else is reachable
([ActiveObjects.md](ActiveObjects.md#a-closed-world)). The check is the same for a mock as it would
be for the real thing.

- **Each object belongs to exactly one task, and has that task's sensitivity.** Another
  task may refer to it, but can't change how sensitive it is. That gives every object one
  sensitivity, decided in one place.
- **Anything derived from your objects is at least as sensitive as the most sensitive thing it was
  derived from** — a summary of a sensitive note is sensitive, and so is a log line quoting it.
- **The check goes by the instance, not by the bytes.** The broker can't see where bytes came from,
  so it doesn't try. **An instance is as sensitive as the most sensitive thing it was handed when it
  started**, and everything it sends carries that label. The runtime sets the label from the
  capabilities it hands over; the app can't lower it. An instance that was handed one sensitive
  object can send nothing off your devices, whatever else it holds.
- **An instance is handed objects of one task: the one it was started in.** A reference to another
  task's object opens in that task, and an instance calls only active objects of its own task. A
  handle received after the start is for the same task, or the call is *rejected*. Without this,
  an instance holding a sensitive object could write what it read into an object of a task that is
  not sensitive, and a later instance could send it out with every check passing. Holding two
  tasks' objects in one instance is deferred with the two rules it needs: no write right on a less
  protected task, and an export decision from every task held.
- **Objects that belong to no task have rules of their own** *(follows)*. Your key-event log may be
  shown to any machine that has to check a capability of yours, since it holds no content. A
  component goes wherever its work is placed, since it is the program and not your data. The
  workspace, the description of your machines and each device's audit log never leave.
- **Data leaves only with an export decision from the owning task's deciding device.** The task's
  sensitivity, which data may leave, for which destination and region, and which fields, are
  decided there, in order ([Workspace.md](Workspace.md#sensitivity)). A device with an out-of-date
  view can't act on it, because it must obtain the decision first; if the deciding device is
  unreachable, the send fails as *not committed*. How a decision is recorded and asked for is in
  [ADR-089](ADR/ADR-089-export-decisions-approvals-of-effects-and-amounts.md) (not yet reviewed).
- **The check sends only what was decided**: the fields that were approved, to the destination that
  was named, in a region that is allowed. It can check fields because whatever leaves does so
  through a typed interface, not as a stream of bytes.
- **The off-site backup passes the same check, under a rule of its own.** It may go only to the
  storage nodes you named, and only as ciphertext, signed metadata and the locked recovery key
  ([Objects.md](Objects.md#off-site-backup)). It needs no export decision from a task, because
  nothing readable is sent. This is the one way the bytes of a sensitive task leave your devices,
  and they leave unreadable.

## Calls between machines

**A call to a service on another machine uses the same typed interface as a local call.** What
differs is that a call which may leave the machine is never allowed to look local (AGENTS.md R20):

- It takes a deadline.
- It can return the failure kinds that only remote calls have: timed out, unreachable, not trusted.
- Its result carries evidence of how it was produced when it was computed on untrusted compute.

The capability the call exercises travels with it as a token bound to the caller's key, which the
identity broker on the receiving machine checks ([Identity.md](Identity.md#capabilities)). The
failure vocabulary is in [Failure.md](Failure.md).

## Checking results by re-running

A result from untrusted compute can be checked by running the same component on the same inputs on a
device of yours and comparing. That only works if execution is deterministic, so **a component
whose results are to be checked must run deterministically**:

- It is given no wall-clock time and no randomness, or only values recorded and replayed with its
  inputs.
- Every answer it got from a host call is recorded with the result, so the re-run is given exactly
  the same ones.
- P-code itself leaves nothing open: every instruction has one defined result, and there are no
  threads inside an instance ([Components.md](Components.md#p-code)).
- **A re-run causes no outside effects.** It runs with no capability for any, so checking
  a result can never book a second hotel.

Results from untrusted compute are **proposals**: a device of yours checks them against the caller's
policy and only then commits them ([Failure.md](Failure.md#evidence-for-results)). How a check runs is
in [ADR-092](ADR/ADR-092-evidence-and-what-each-policy-checks.md) (not yet reviewed).

## The runtime

**The runtime is an interpreter first.** It is smaller, easier to get right in-house
(AGENTS.md R14), and easy to make deterministic. Translating P-code into the machine's own
instructions is added later where measurements show speed matters, and is an ADR with those
measurements in it ([Components.md](Components.md#p-code)).

The runtime is a service ([AGENTS.md §2](../AGENTS.md#2-repository-shape)): an ordinary process
on the platform, written in C++ that is the same on every platform
([Platform.md](Platform.md#building-for-a-platform)). Its interpreter runs in each instance's
process, and the service keeps what a fault there must not reach: the handles, their protocol
states and the instance's label ([Platform.md](Platform.md#what-neuroncore-is-on-a-machine)).

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **More interfaces for NeuronCore to offer** to components. The first ones are there
  ([Components.md](Components.md#deferred)).
- **Resource ceilings** for CPU, memory, I/O and host calls — required before running any app you
  don't fully trust.
- **An instance that holds two tasks' objects**, with the two rules it needs ([Egress](#egress)).
- **Measurement.** How latency, cost and energy are measured, and how often.
- **Untrusted compute.** How it is found and paid for. It is a machine you add by hand, and a mock
  ([ADR-093](ADR/ADR-093-machines-that-are-not-yours.md)). How a region is named and how far a
  machine's word for it goes is there too.
- **Translating P-code to the machine's own instructions**, and when it is worth having.
- **Accelerators.** GPU and other accelerator access.
