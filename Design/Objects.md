# Objects, sync and consistency

**Status:** first design, agreed with the owner on 2026-12-06, revised the same day after
walkthroughs 1 and 2 ([Walkthroughs.md](Walkthroughs.md)), after the external architecture
review, and again when the off-site backup moved from cloud storage to a storage node
([Walkthroughs.md](Walkthroughs.md), walkthrough 3). It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design): one person, their own devices, all of them
trusted for storage, plus an off-site backup that is trusted with nothing. It builds on
[Identity.md](Identity.md) for principals, keys and capabilities.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. Entries marked *(review)* were adopted from the external architecture review. Both are
written down so that they can be challenged.

## What an object is

There are no paths and no files. All state is objects, of two kinds:

- **Blobs** never change. A large blob is split into **chunks** at boundaries chosen by the content
  itself, so a small edit to a big file changes only a few chunks, and only those are synced.
- **Heads** are the mutable things you work with: a document, a notebook, the workspace, a
  key-event log. A head is a **history of signed changes**, each naming by hash the changes it
  follows. Its current value is whatever that history adds up to. Every past version stays
  reachable until history is pruned (deferred).

**Every version has a manifest** *(review)*. It is signed, and it binds together everything needed
to read that version and nothing else: the object it belongs to, the version, the object's type,
the **key epoch** it is encrypted under, the encoding version, and the chunks in order with their
addresses. A device reads a version only through its manifest, so it can't be handed chunks from
one version as if they were another's.

**Encodings are versioned.** Every manifest, change and chunk states the version of the encoding it
uses. A device that meets a version it doesn't support says so — *unsupported version* — rather than
guessing, and canonical encodings are checked to be byte-identical on x86_64 and arm64 before any
wire compatibility is claimed *(review)*.

**Names replace paths.** A *petname map* is an object that maps human names to heads: "Thesis draft"
to a document. A folder is a petname map, and so is anything else that groups objects. Because it
is an object, it syncs and merges like everything else.

**An app is an object too, but its identity doesn't depend on storage** *(review)*. A Wasm component
is stored and synced like any blob. Its identity, though, is the **hash of the component itself**,
unencrypted, and that hash is what its publisher signs. How the bytes happen to be encrypted for
storage on a particular device never changes which app it is.

## Encryption and keys

- **Every object has its own key, and keys come in epochs.** An object's current key belongs to a
  numbered **key epoch**. A new epoch starts after a device is removed or the recovery key is
  rotated, and versions written from then on use it. The key is wrapped (encrypted) separately for
  each device or agent allowed to read it. **Holding the wrapped key is the read capability**
  described in [Identity.md](Identity.md#capabilities).
- **Every object key is also wrapped for your recovery key.** The recovery key is itself stored
  encrypted so that either root security key can unlock it. It is what lets a new device read your
  objects after every old device is gone ([Identity.md](Identity.md#recovery-from-total-loss)). When
  a root security key is replaced, the recovery key is unlocked with the surviving one and re-locked
  for the new one.
- **Chunks are stored encrypted, and named by the hash of their ciphertext.** Any device, including
  one that does not hold the key, can then check that what it stores and sends is intact.
- **Several devices can write one object at once without ever reusing a nonce** *(review)*. Each
  writer encrypts under its own subkey, derived from the object's key for that epoch and the
  writer's device identity. Two devices writing the same object concurrently therefore never encrypt
  under the same key and nonce, which is the one mistake that breaks the encryption outright. The
  exact construction is an ADR.
- **No deduplication across objects.** The same content in two objects is encrypted under two keys
  and stored twice. Deduplicating across keys would reveal which objects share content, and the
  space saved isn't worth designing for.
- **A removal starts a new epoch lazily.** Every object the removed device could read moves to a new
  key epoch at its next write, so a removal costs nothing up front
  ([Identity.md](Identity.md#held-for-review)).
- **Untrusted compute is given content, never keys.** An object's key opens every version in its
  epoch, which is far more than a machine doing one piece of work needs. A machine you don't trust
  receives exactly the content its work needs, over an encrypted connection, and only after the
  egress check ([Execution.md](Execution.md#egress)). Its results come back through the call, and a
  device of yours writes them into your objects.

Your own devices are trusted storage, so per-object keys are not needed against them. They were
chosen because they make reading a capability, and because sharing with other people or using
untrusted storage then needs no redesign. The off-site backup is the first place that pays off: it
is untrusted storage, and it needed no new encryption ([Off-site backup](#off-site-backup)).

### What encryption doesn't hide

Encryption hides content, not everything about it *(review)*. Whoever stores or carries your
objects can still see:

| Who | Can see |
|---|---|
| **A relay** carrying traffic between your devices | Which of your devices talk, when, and how much |
| **A storage node** holding the off-site backup | How many chunks you have and their sizes, when they change, the number of devices and root keys in your key-event log, and when you back up |
| **Untrusted compute** | Everything it was given to work on, by design |

Content, names and the structure inside objects stay hidden from all three.

## Durability

**A write is accepted only once it will survive a crash** *(review)*. A device makes a local write
durable in a fixed order:

1. The **chunks** it needs.
2. The **change**, which refers to the chunks through the new version's manifest.
3. The **head**, which moves to the new change.

Only then does the write count as accepted locally, and only then is it shown as *not yet synced*. A
crash at any point leaves the previous head intact, and no change ever refers to a chunk that isn't
stored. Sync follows the same rule: a device sends a change only together with whatever its manifest
needs.

## Where data lives

The vision's thesis is that the machine is a cache, and devices take one of two roles:

| Role | Example | Keeps |
|---|---|---|
| **Home** | the server, the laptop | Everything: a full copy of every object |
| **Cache** | the phone | Recently used objects, plus everything **pinned** to keep offline |
| **Node** | a central or an edge machine | Only the active objects placed on it and what they own ([ActiveObjects.md](ActiveObjects.md#nodes)) |

- **Every unfinished task is pinned on every device.** Its objects and the app components it uses
  are kept on each device, so a task started on the laptop is already on the phone when the train
  loses signal. Large blobs arrive in the background on an unmetered connection. A finished task
  falls back to ordinary caching. Tasks are described in [Workspace.md](Workspace.md#tasks-not-apps).
- **"Ready offline" means verified, not hoped** *(review)*. A task is shown as *ready offline* on a
  device only once every object and component it needs is stored there and checked against its
  manifest. Until then it shows how far along it is.
- **Pinning has a budget.** Each device has a storage budget for pinning. A task that doesn't fit is
  shown as *not ready offline* on that device, plainly, rather than half-pinned in silence.
- A cache device that needs an object it doesn't hold fetches it **by hash from any reachable
  device**.
- If no device holding it is reachable, the request fails with a visible **"not available
  offline"**. It never hangs, and it never pretends the object doesn't exist (AGENTS.md R20).
- There is at least one home device, and the design assumes two, so that losing one device loses no
  data.

## Off-site backup

Home devices hold full copies, but they can all be in one house. So your objects are also backed up
to a **storage node somewhere else, which is trusted with nothing**. A storage node is a machine that
runs NeuronOS and speaks its protocol, so no other protocol is needed to reach it
([Vision.md](Vision.md#scope-of-the-first-design)). It can be a machine you rent or one somebody
else runs; it is trusted the same either way.

*Changed 2026-12-06:* this first said "ordinary cloud storage". Cloud storage is only reachable over
HTTPS, which NeuronOS does not speak.

- **What it holds:** encrypted chunks, named by the hash of their ciphertext; the manifests and
  signed changes; your signed key-event log; your recovery key, still locked for the root security
  keys; and the **backup manifests** described below. Nothing in it is readable without a root
  security key.
- **What it can't do:** read the backup, or change it without that showing. Every chunk is checked
  against its name, every version against its manifest, and the key-event log against its
  signatures.
- **What it can do:** lose the backup, withhold it, or serve an older copy.

### Backup manifests and the checkpoint

Signatures prove that what arrived is authentic, **not that it is the latest**. An old, authentic
backup and a current one look the same from the inside. Two things close that gap *(review)*:

- **A backup manifest.** Each home device, after pushing what is new, publishes a signed backup
  manifest: a **generation number** that only ever increases, the frontier of your key-event log,
  and the head of every object. A manifest is published only after everything it refers to has been
  stored in the backup and checked, so a manifest never promises what isn't there.
- **An independent checkpoint.** The latest backup manifest's generation and hash are also stored
  on a **second storage node, run independently of the first** *(follows)*. It holds only that small
  record. Passing off an old backup as current would take both acting together.

A restore compares the backup with the checkpoint. The outcomes are shown to you, with the backup's
age:

| Outcome | Meaning | What happens |
|---|---|---|
| **Verified** | Complete, and as recent as the checkpoint | Normal recovery |
| **Stale** | Complete, but older than the checkpoint | Read-only recovery |
| **Incomplete** | The manifest refers to something missing or corrupt | Read-only recovery of what is intact |
| **Freshness unknown** | The checkpoint can't be reached | Read-only recovery |

Read-only recovery is described in [Identity.md](Identity.md#recovery-from-total-loss).

**Who writes it:** your home devices push what is new as they sync, through the egress check
([Execution.md](Execution.md#egress)). **A storage node is not a device
of yours**: it is not in your key-event log, holds none of your keys and no capability, and takes no
part in sync between your devices. It has a key of its own only so that your devices know which
machine they are talking to *(follows)*, and you keep that key with its address. It is the one
place where the first design trusts storage with nothing
([Identity.md](Identity.md#trust-and-threats)).

## Sync

Every device is yours and trusted, so devices sync **peer to peer**, with no server in charge:

1. Two devices compare which version each holds of each head.
2. Each sends the changes the other is missing, each with what its manifest needs.
3. Each fetches the blobs and chunks it lacks, by hash.

Content addressing keeps this cheap and safe. Nothing already present is sent twice, an interrupted
transfer resumes where it stopped, a corrupted chunk is caught because its hash doesn't match, and
a change that arrives twice or out of order is applied once.

## Consistency

**Every head declares, when it is created, how it reconciles, and the choice never changes.**
Changing it means making a new object. This is the vision's "the OS exposes the consistency choice".
There are three modes, a fourth that is deferred, and one exception:

| Mode | For | Rule | During a partition |
|---|---|---|---|
| **Merge (CRDT)** — the default | documents, notes, lists, petname maps, the workspace | Replicas that have the same admissible changes have the same value | Writes always succeed locally; shown as *not yet synced* until devices meet |
| **Decided by one device** | a lock, a budget, a task's export decisions | One fixed **deciding device** puts every write in order | Writes fail visibly as *not committed* while the deciding device is unreachable. Never queued silently. |
| **Single writer** | a sensor log, a device's own settings, a device's audit log | Only the one device that owns it writes, and it can keep writing while isolated | Others see its writes when they sync |
| **Quorum** — *deferred* | — | A majority of devices agrees on one order, surviving one being away | — |

**The exception is your key-event log.** Conflicts in it are a security question, so it has its own
rules ([Identity.md](Identity.md#concurrent-identity-events)).

**Changes signed by a device that has since been suspended or removed, and that your other devices
hadn't seen, are held for your review** in every mode, rather than merged or dropped
([Identity.md](Identity.md#held-for-review)).

### The deciding device is fixed

**In the first design, an object's deciding device never changes, and neither does a single
writer** *(review)*. Handing the role to another device while the old one is only cut off, not gone,
would let both put writes in order, and two callers could each be told they hold the same lock or
the last unit of the same budget.

If a deciding device is lost:

1. Its objects stay readable, frozen at the last state your other devices had seen committed.
2. Once that device has been **removed with a root key** — so that anything it signs afterwards is
   rejected everywhere — a **new object** can carry on from that state, with a new deciding device.

Removing the old device is what fences it off: the new object starts only when the old one can no
longer act. The same applies to a single writer. A deciding device that can move without a new
object, and quorum consensus, need a proper fencing rule first, and are deferred together.

**Bookings and payments with the outside world are not consensus among your devices.** An airline or
a bank is someone else's system and is the authority over its own effects. Its answer is a remote
result that stays *not confirmed* until the other side confirms it
([Failure.md](Failure.md#outside-systems)).

## CRDT types

**The OS provides a fixed set of CRDT types, and apps build their data out of them.** Every device
then merges with the same well-tested code, and two devices can't disagree because of a buggy
app-supplied merge.

- **Register** — a single value. Concurrent writes keep both values until one is chosen, so nothing
  is silently lost.
- **Counter** — increments and decrements from any device.
- **Set** — add and remove, where a remove only removes what it saw.
- **Map** — keys to any of these types, nested.
- **Sequence** — an ordered list, including text.

Merge code is replicated logic and follows AGENTS.md R21: deterministic, with no floating point, no
wall-clock time and one canonical encoding.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Algorithms.** The hash, the chunking algorithm and its parameters, the encryption construction
  with its per-writer subkeys, and the key-wrapping scheme (ADRs, written in-house to AGENTS.md
  R15).
- **Encodings and formats.** The exact format of manifests, changes, heads, chunks and backup
  manifests.
- **The sync protocol** on the wire, and how devices find each other (*Networking* in
  [Vision.md](Vision.md#open-topics)).
- **History.** How long old versions are kept, when history can be pruned while keeping the
  snapshots and decoders still needed, and how unreachable chunks are collected — on your devices
  and in the backup.
- **The backup in detail.** Who runs the two storage nodes, how often each is written, and whether a
  storage node signs a receipt for what it accepts.
- **Pinning beyond unfinished tasks.** Pinning anything else, the size of the pinning budget, and what
  gives way when it is full.
- **Exact CRDT semantics.** The algorithm behind each type, and how concurrent register values are
  shown to you.
- **App-supplied merge functions**, if the fixed set proves too small.
- **Moving a deciding device, and quorum consensus**, together with the fencing rule both need.
