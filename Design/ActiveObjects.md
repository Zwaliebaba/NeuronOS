# Active objects

**Status:** first design, drafted on 2026-12-06 from decisions the owner took that day: NeuronOS is a
closed world carried over UDP only; an object can be run, so that code on central and edge machines
delivers something; only the owner's own principals may call one; there is no failover yet; and a
node holds keys only for what is placed on it. It was checked by walkthrough 3
([Walkthroughs.md](Walkthroughs.md)). It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design), and builds on [Identity.md](Identity.md),
[Objects.md](Objects.md), [Execution.md](Execution.md) and [Failure.md](Failure.md).

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. Entries marked *(proposed)* are the drafter's answers to gaps that walkthrough 3 found.
They are **not yet agreed with the owner**, and are written down so that they can be challenged or
struck. Nothing marked *(proposed)* has been carried into another document.

## Why

NeuronOS is not only a place where your data lives. It also has to *deliver* something: code that
runs where it is needed, on a well-connected machine in a datacenter and on small machines near
where things happen, working together.

The usual shape for that is the microservice: a long-running process with a network address, found
through a directory, protected by a mesh that adds identity, authorization, retries and timeouts.
NeuronOS does not import that shape, because each of those additions is already a primitive here:
principals, capabilities, intents and deadlines. What is missing is only a way to **run an object**.

## What an active object is

- **An active object is a head bound to a component.** When it is created it names the component
  that runs it, by hash, and the typed interface that component exports. Like its consistency mode,
  the binding is declared at creation ([Objects.md](Objects.md#consistency)).
- **Calling it means exercising a capability on the object.** A caller holds the *invoke* right over
  the object ([Identity.md](Identity.md#capabilities)) and never names a machine. Which machine
  answers is worked out from the object.
- **It runs only while it is being called.** On a call, the Wasm runtime on a host starts an
  instance of the component — an **activation** — and stops it again when it is idle. There is no
  process to keep alive and nothing to deploy beyond the object and its component, which sync like
  everything else.
- **Its state is the object.** No state lives only in an instance
  ([Execution.md](Execution.md#instances)), so an activation that stops loses nothing, and the next
  one starts from the object's current value.
- **It belongs to exactly one task**, as every object does, and has that task's sensitivity
  ([Workspace.md](Workspace.md#sensitivity)).

**An active object is not a *service*.** In [AGENTS.md §2](../AGENTS.md#2-repository-shape) a service
is a user-space process of the operating system itself: the Wasm runtime, the object store, the
identity broker, a driver. An active object is something those services run. The two words are kept
apart, in prose and in names.

## Where it runs

**How an active object is activated follows from how it reconciles.** No new consistency rule is
needed: the three modes already say how many writers an object can have, and an activation is a
writer.

| Mode | Activations | During a partition | Suits |
|---|---|---|---|
| **Merge** | On any of its hosts, several at once | Every host keeps answering. Changes are *not yet synced* until the hosts meet. | The edge: work that must go on while cut off |
| **Decided by one device** | Exactly one, on its deciding device | A caller that can't reach that device gets *unreachable* | The center: anything that needs one order |
| **Single writer** | Exactly one, on the device that owns it | The same | A machine's own log or feed |

- **Several activations of a merge object are sibling instances**, which every component already
  has to tolerate ([Execution.md](Execution.md#instances)).
- **There is no failover.** An active object in one of the two one-place modes is tied to its
  machine, because that device is fixed
  ([Objects.md](Objects.md#the-deciding-device-is-fixed)). If the machine is lost, the object stays
  readable and frozen; once the machine has been removed with a root key, a new object carries on
  from that state elsewhere. A merge object loses only what its lost host had not yet synced.
- **An activation handles one call at a time, in the order they arrive** *(proposed)*. A component
  then never has to reason about two calls interleaving inside one activation, and a re-run with the
  recorded inputs gives the same result ([Execution.md](Execution.md#checking-results-by-re-running)).

**Center and edge are positions, not kinds of object.** Something delivered across both is several
active objects: merge objects on the edge machines that keep working alone, and one-place objects in
the center for what must be decided once. A call from one to the other is a call between machines,
with everything [Failure.md](Failure.md) says about one.

## Nodes

A **node** is a machine of yours that exists to host active objects.

- A **central** node sits somewhere well connected, such as a rented machine in a datacenter.
- An **edge** node sits near where things happen. It is expected to be cut off at times, and it may
  be somewhere a stranger can walk up to it.

A node is one of your devices ([Identity.md](Identity.md#principals)): it has its own hardware-backed
key and is delegated to in your key-event log. It is headless, so it never co-signs an identity event
and is paired with a code ([Identity.md](Identity.md#pairing-a-headless-device)).

**A node is cleared only for what is placed on it.** It is given the wrapped keys of the active
objects it hosts and of the objects those own, and of nothing else. A stolen edge node exposes that
work and no more. It can still store and pass on other chunks, which are ciphertext to it.

**A central node is scoped in the same way** *(follows)*. A central node that held everything would
be a trusted off-site copy in someone else's datacenter, which was decided against when the off-site
copy became a storage node that holds only ciphertext
([Objects.md](Objects.md#off-site-backup)).

| Role | Example | Keeps | Can read |
|---|---|---|---|
| **Home** | the server, the laptop | Everything | Everything |
| **Cache** | the phone | Recent and pinned objects | Everything it fetches |
| **Node** | a central or an edge machine | What is placed on it | Only what is placed on it |

## Hosting

*(proposed, as a whole)*

**Every active object has a hosting set: the machines that may activate it.** For a one-place object
that is its one device. For a merge object it is a list.

- **The hosting set is decided by the owning task's deciding device**, in order, with the task's
  sensitivity and export decisions ([Workspace.md](Workspace.md#tasks-not-apps)). Putting a node into
  a hosting set hands it object keys, and a machine that has been given keys can't be made to forget
  them. That is authority growing, so it is your explicit act and never a side effect.
- **Placement ranks machines inside the hosting set, and never adds one.** The device making a call
  picks the best reachable host by latency, cost and energy
  ([Execution.md](Execution.md#placement)). A device with an out-of-date view may pick a machine that
  has since left the set; that machine's broker refuses, and the call is *rejected*.
- **Taking a node out of a hosting set starts a new key epoch** for those objects at their next
  write, exactly as removing a device does ([Objects.md](Objects.md#encryption-and-keys)).
- **A sensitive task's objects may be hosted on a node**, because the node is yours — but only by
  this act. Sending anything to a machine that is *not* yours remains egress
  ([Execution.md](Execution.md#egress)).

## Authority

- **Only your own principals may call an active object**: your devices, your agents and your other
  active objects, each holding an invoke capability for it. There are no other owners and no
  anonymous callers. Calls from other people arrive with *more than one person*
  ([Identity.md](Identity.md#deferred)).
- **An active object is handed its authority when it is created.** Its creator delegates to it,
  narrowed, the capabilities it needs for the other objects it reads, writes or calls. An activation
  receives handles for exactly those and can reach nothing else (AGENTS.md R19).
- **An active object has no key; its host signs for it** *(proposed)*. A key that had to exist on
  every host could be copied from any of them. So a call made by an activation is signed by the
  host's own device key, and carries two things: the capability that was delegated to the object,
  and the hosting decision that lets this machine act for it. The receiving broker checks both.
  Suspending or removing the host ends the second; a revoker ends the first.
- **The audit trail names both.** The host's broker records each capability an activation uses, with
  the object and the machine that acted for it ([Workspace.md](Workspace.md#audit-trail)).

## Calls

**A call to an active object is treated as a call between machines, even when its host turns out to
be the machine you are on.** It takes a deadline and ends in one of the fixed outcomes
(AGENTS.md R20). The ones a caller meets:

| Outcome | Effect | When |
|---|---|---|
| **Done** | done | The activation answered. For a merge object, its changes may still be *not yet synced* to the other hosts, and the object shows that. |
| **Unreachable** | none | No host in the hosting set could be contacted. For a one-place object there is only one to try. |
| **Timed out** | unknown | The deadline passed with no answer. A retry under the same intent is safe within the object's retention. |
| **Rejected** | none | The caller's capability is invalid, or the machine reached is not a host. |
| **Not committed** | none | The activation needed an object decided by a device it could not reach. |

- **A write is an intent** (AGENTS.md R22). The activation commits its change to the object and its
  record of the intent in one durable step. Both are part of the object, so a host that restarts
  still recognizes the intent, and so does a sibling once it has synced.
- **A call made while serving another passes on what is left of the deadline.**
- **Work that could not be finished is shown, not queued out of sight.** An edge object whose call to
  the center failed keeps that intent in its own state, where you see it as pending on the object,
  and retries it within the horizon ([Failure.md](Failure.md#showing-it-to-you)).

## A closed world

Every caller and every host is a machine running NeuronOS, reached in its own protocol over UDP
([Vision.md](Vision.md#scope-of-the-first-design)). Nothing else can call an active object, and an
active object can call nothing else.

A hotel, a bank or a cloud AI model is therefore **not reachable in the first design**. Where a
scenario needs one, it is a **mock**: a NeuronOS machine labelled as an outside system or as
untrusted compute, behaving as that party would. The rules for outside systems and untrusted compute
are unchanged and are exercised against the mocks
([Failure.md](Failure.md#outside-systems)).

## The demonstrator

*(proposed)* The two QEMU guests of the first prototype are enough: one stands in as the center and
one as the edge.

1. A merge active object is hosted on both, and an object decided by the central guest on that one.
2. The network between them is cut.
3. The edge guest keeps answering calls to the merge object, shown as *not yet synced*. Its call to
   the central object ends as *unreachable*, and the intent stays pending on the edge object.
4. The network returns. The merge object reconciles, and the pending intent completes once.

## Questions for the owner

Walkthrough 3 found these and did not close them. Each needs your decision.

1. **Nodes and identity changes.** A two-device addition becomes final only when *every* device has
   acknowledged it ([Identity.md](Identity.md#device-lifecycle)). Edge nodes are expected to be cut
   off, so with nodes in the log that path will rarely finish, and a stolen node can cancel your
   pending changes for as long as it likes. Should a node take no part in identity changes — no
   acknowledgment asked of it, no right to cancel — and be added and removed with a root key only?
2. **A busy activation.** One call at a time means calls can wait. The fixed outcome set has no kind
   for "busy, nothing happened, try later", so today a caller can only time out with the effect
   *unknown*, when it was in fact *none*.
3. **How long an edge may serve alone.** The bound is one token lifetime, unless a device that can
   renew tokens is on the edge's side of the cut. The freshness rule
   ([Identity.md](Identity.md#when-a-suspension-bites)) is met by syncing the key-event log with *any*
   other device of yours, which includes a device that has itself been suspended and is not saying
   so.
4. **Ciphertext and the egress rule.** AGENTS.md R23 says no bytes derived from your objects leave
   your devices except through the egress check, and a sensitive task's objects never leave at all.
   The off-site copy sends the ciphertext of everything, sensitive tasks included, to a machine that
   is not yours. Either ciphertext for a storage node is a named exception, or the check passes it
   under a rule of its own.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Failover.** Moving a one-place active object to another machine without making a new object. It
  needs the fencing rule that quorum consensus needs, and is deferred with it
  ([Objects.md](Objects.md#deferred)).
- **Running without being called.** Timers, and reacting to a change in another object. In the first
  design an active object runs only when something calls it.
- **Upgrades.** Binding an existing active object to a new version of its component.
- **Other callers.** Other people's principals, with *more than one person*.
- **Enrolling many nodes.** Pairing codes and a root key per node are fine for a handful.
- **Idle and limits.** When an idle activation is stopped, and the resource ceilings on one
  ([Execution.md](Execution.md#instances)).
- **The interface in WIT.** How an active object's exports are written, and how a caller's handle to
  one looks.
- **Reaching anything that is not NeuronOS.** Not part of this design.
