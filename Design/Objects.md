# Objects, sync and consistency

**Status:** first design, agreed with the owner on 2026-12-06, and revised the same day after
walkthroughs 1 and 2 ([Walkthroughs.md](Walkthroughs.md)). It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design): one person, their own devices, all of them
trusted for storage, plus an off-site backup that is trusted with nothing. It builds on [Identity.md](Identity.md) for principals, keys and capabilities.

Entries marked *(follows)* were not asked as separate questions. They are consequences of a decision
above them, written down so that they can be challenged.

## What an object is

There are no paths and no files. All state is objects, of two kinds:

- **Blobs** never change, and each is named by the hash of its content. A large blob is split into
  **chunks** at boundaries chosen by the content itself, so a small edit to a big file changes only
  a few chunks, and only those are synced.
- **Heads** are the mutable things you work with: a document, a notebook, the workspace, a
  key-event log. A head is a **history of signed changes**, each pointing to the one before it by
  hash. Its current value is whatever that history adds up to. Every past version stays reachable.

**Names replace paths.** A *petname map* is an object that maps human names to heads: "Thesis draft"
to a document. A folder is a petname map, and so is anything else that groups objects. Because it
is an object, it syncs and merges like everything else.

**An app is an object too** *(follows)*. A Wasm component is a blob, so it is stored, fetched by hash
and synced exactly like data.

## Encryption and keys

- **Every object has its own key.** The key is wrapped (encrypted) separately for each device or
  agent allowed to read it. **Holding the wrapped key is the read capability** described in
  [Identity.md](Identity.md#capabilities).
- **Every object key is also wrapped for your recovery key.** The recovery key is itself stored
  encrypted so that either root security key can unlock it; FIDO2 security keys can derive a secret
  for this. It is what lets a new device read your objects after every old device is gone
  ([Identity.md](Identity.md#recovery-from-total-loss)). When a root security key is replaced, the
  recovery key is unlocked with the surviving one and re-locked for the new one *(follows)*.
- **Chunks are stored encrypted, and named by the hash of their ciphertext** *(follows)*. Any
  device, including one that later does not hold the key, can then check that what it stores and
  sends is intact.
- **No deduplication across objects** *(follows)*. The same content in two objects is encrypted
  under two keys and stored twice. Deduplicating across keys would reveal which objects share
  content, and with all storage trusted the space saved isn't worth designing for.
- **After a device is removed**, every object it could read gets a new key for versions written
  from then on, as [Identity.md](Identity.md#device-lifecycle) requires. The new key is made at
  each object's next write, so a removal costs nothing up front *(follows)*.
- **Untrusted compute is given content, never keys.** An object's key opens every version written
  under it, past and future, which is far more than a machine doing one piece of work needs. A
  machine you don't trust receives exactly the content its work needs, over an encrypted
  connection. Its results come back through the call, and a device of yours writes them into your
  objects.

Your own devices are trusted storage, so per-object keys are not needed against them. They were
chosen because they make reading a capability, and because sharing with other people or using
untrusted storage then needs no redesign. The off-site backup is the first place that pays off: it
is untrusted storage, and it needed no new encryption ([Off-site backup](#off-site-backup)).

## Where data lives

The vision's thesis is that the machine is a cache, and devices take one of two roles:

| Role | Example | Keeps |
|---|---|---|
| **Home** | the server, the laptop | Everything: a full copy of every object |
| **Cache** | the phone | Recently used objects, plus everything **pinned** to keep offline |

- **Every unfinished task is pinned on every device.** Its objects and the app components it uses
  are kept on each device, within that device's storage limit, so a task started on the laptop is
  already on the phone when the train loses signal. Large blobs arrive in the background on an
  unmetered connection. A finished task falls back to ordinary caching. Tasks are described in
  [Workspace.md](Workspace.md#tasks-not-apps).
- A cache device that needs an object it doesn't hold fetches it **by hash from any reachable
  device**.
- If no device holding it is reachable, the request fails with a visible **"not available
  offline"**. It never hangs, and it never pretends the object doesn't exist (AGENTS.md R20).
- There is at least one home device, and the design assumes two, so that losing one device loses
  no data.

## Off-site backup

Home devices hold full copies, but they can all be in one house. So your objects are also backed up
to **ordinary cloud storage, which is trusted with nothing**:

- **What it holds:** encrypted chunks, named by the hash of their ciphertext; your signed key-event
  log; and your recovery key, still locked for the root security keys. Nothing in it is readable
  without a root security key.
- **What it can't do:** read the backup, or change it without that showing. Every chunk is checked
  against its name, and the key-event log against its signatures and hash links.
- **What it can do:** lose the backup, withhold it, or serve an older copy. An older copy shows as
  older, because its key-event log and heads end earlier, but it is still all you have. That is the
  limit of a backup on storage you don't control, and the reason it is a backup and not a home
  device.
- **Who writes it:** your home devices push what is new to it as they sync *(follows)*. It is not
  a device: it holds no key, signs nothing, and takes no part in sync between your devices.

The backup is the one place where the first design trusts storage with nothing
([Identity.md](Identity.md#trust-and-threats)).

## Sync

Every device is yours and trusted, so devices sync **peer to peer**, with no server in charge:

1. Two devices compare which version each holds of each head.
2. Each sends the changes the other is missing.
3. Each fetches the blobs and chunks it lacks, by hash.

Content addressing keeps this cheap and safe. Nothing already present is sent twice, an interrupted
transfer resumes where it stopped, and a corrupted chunk is caught because its hash doesn't match.

## Consistency

**Every head declares, when it is created, how it reconciles, and the choice never changes**
*(follows)*. Changing it means making a new object. This is the vision's "the OS exposes the
consistency choice".

| Mode | For | Writes | During a partition |
|---|---|---|---|
| **Merge (CRDT)** — the default | documents, notes, lists, petname maps, the workspace | Any device, at any time | Always succeed locally; shown as *not yet synced* until devices meet |
| **Decided by one device** | a shared budget, a one-device-at-a-time lock | Ordered by the head's **deciding device** | Fail visibly as *not committed* when the deciding device is unreachable. Never queued silently. |
| **Single writer** | a sensor log, a device's own settings | Only the one device that owns it | Always succeed on the owner; others see them when they sync |

**One object is an exception: your key-event log.** Conflicts in it are a security question, so it
has its own merge rule, in which a device's removal overrides whatever that device signed
concurrently ([Identity.md](Identity.md#concurrent-identity-events)).

**Changes signed by a device that has since been suspended or removed, and that your other devices
hadn't seen, are held for your review** in every mode, rather than merged or dropped
([Identity.md](Identity.md#device-lifecycle)).

**The deciding device** orders every write to a head in the second mode. That head is unavailable
for writing while its deciding device is away. Reassigning it to another device — because the old
one was lost, for example — follows the same rule as removing a device: two of your devices
co-sign, or the root key does *(follows)*. Full quorum consensus between devices (Raft-style), which
survives one device being away, is deferred.

**Bookings and payments with the outside world are not consensus among your devices.** An airline or
a bank is someone else's system. Its answer is a remote result that stays *not confirmed* until the
other side confirms it (AGENTS.md R20), whichever mode the object holding it uses.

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

- **Algorithms.** The hash, the chunking algorithm and its parameters, and the encryption and
  key-wrapping schemes (ADRs, written in-house to AGENTS.md R15).
- **Encodings and formats.** The format of changes, heads and chunks.
- **The sync protocol** on the wire, and how devices find each other (shared with Identity).
- **History.** How long old versions are kept, and how unreachable chunks are collected — on your
  devices and in the backup.
- **The backup in detail.** Which cloud storage, how often it is written, and how a restore is
  checked for completeness.
- **Pinning beyond unfinished tasks.** Pinning anything else, cache size limits, and what gives way
  when an unfinished task doesn't fit.
- **Exact CRDT semantics.** The algorithm behind each type, and how concurrent register values are
  shown to you.
- **App-supplied merge functions**, if the fixed set proves too small.
- **Quorum consensus** among devices.
