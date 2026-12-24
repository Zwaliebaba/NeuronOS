# Objects, sync and consistency

**Status:** first design, agreed with the owner; last changed 2026-12-23, when the owner decided how
long old versions are kept. It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design): one person, their own devices, all of them trusted
for storage, plus an off-site backup that is trusted with nothing. It builds on
[Identity.md](Identity.md) for principals, keys and capabilities.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## What an object is

There are no paths and no files. All state is objects, of two kinds:

- **Blobs** never change. A large blob is split into **chunks** at boundaries chosen by the content
  itself, so a small edit to a big file changes only a few chunks, and only those are synced.
- **Heads** are the mutable things you work with: a document, a notebook, the workspace, a
  key-event log. A head is a **history of signed changes**, each naming by hash the changes it
  follows. Each change is also a link on its signer's chain — it carries the signer's running
  number and the hash of the signer's link numbered one below
  ([Identity.md](Identity.md#device-lifecycle)) — and cites the position in your key-event log
  that its signer knew. Those two are what let every device judge it the same way
  ([Identity.md](Identity.md#held-for-review)). Its current value is whatever that history adds up
  to. A past version stays reachable for 90 days *(owner, 2026-12-23)*. Dropping older
  ones is not built, so for now all of them stay.

**A hash is BLAKE2b with a 32-byte result** (RFC 7693), wherever something is named by one: a blob,
a chunk, a change, a component, an interface. It is written here and checked against the
specification's own test vectors (AGENTS.md R15), and recorded in [ADR-003](ADR/ADR-003-blake2b.md).

**A hash says what kind of thing it names** *(owner's decision, 2026-12-19)*. What is hashed is
never the bare bytes of a thing. It is a **kind** — a fixed number of bytes, from one list —
followed by those bytes. A blob, a chunk, a change, a manifest, a key event, an epoch's record, a
component and an interface each have a kind of their own, so the hash of one is never the hash of
another, whatever its bytes are (AGENTS.md R28).

- **A signature is made over such a hash, and over nothing else** *(follows)*. A signature made
  for one kind of thing can then never be passed off as a signature on another: a chunk whose
  bytes happen to read as a key event is still hashed as a chunk.
- **The kind goes in front of the bytes** *(follows)*. BLAKE2b has a field of its own for this
  purpose, and it is not used: the function written here does not have it
  ([ADR-003](ADR/ADR-003-blake2b.md)), and bytes in front work the same with any hash that may
  replace this one.
- **The kind is not the encoding's version** *(follows)*. The version stays inside the thing and
  changes with the encoding. The kind says what the thing is and never changes.
- **A kind is four bytes: a number, little-endian** *(owner's decision, 2026-12-19)*. The list is
  below, zero is never a kind, and a number once given is never changed and never used again. A
  new kind of thing takes the next number
  ([ADR-008](ADR/ADR-008-a-hash-and-its-kind.md)).

| Kind | Number |
|---|---|
| Blob | 1 |
| Chunk | 2 |
| Change | 3 |
| Manifest | 4 |
| Key event | 5 |
| Epoch's record | 6 |
| Component | 7 |
| Interface | 8 |
| Key group | 9 |
| Working-key certificate | 10 |
| Token | 11 |
| Hosting decision | 12 |
| Call | 13 |
| Intent | 14 |
| Request | 15 |
| Chain link | 16 |
| Key grant | 20 |
| Wrap context | 21 |
| Session certificate | 22 |
| App manifest | 23 |
| Pairing commitment | 24 |
| Pairing code | 25 |
| Pairing confirmation | 26 |
| Approval | 28 |
| Withdrawal | 29 |
| Machine's session certificate | 42 |
| Backup permit | 46 |
| Backup record | 47 |
| Backup head | 48 |
| Agent delegation | 56 |

Kinds 9 to 16 came with the encodings ([ADR-043](ADR/ADR-043-the-canonical-encodings.md)), and 20
and 21 with the keys of an epoch ([ADR-049](ADR/ADR-049-epochs-grants-and-chunks.md)). 22 came with
the session between devices ([ADR-074](ADR/ADR-074-who-is-at-each-end-of-a-session.md)), 23 with
publishing an app ([ADR-096](ADR/ADR-096-publishing-an-app.md)), 24 to 26 with pairing
([ADR-076](ADR/ADR-076-the-owners-door.md)), 28 and 29 with approvals
([ADR-086](ADR/ADR-086-where-what-you-decide-about-a-task-lives.md)), 42 with machines that are no
devices ([ADR-124](ADR/ADR-124-a-session-with-a-machine-known-by-its-key.md)), 46 to 48 with the
backup ([ADR-082](ADR/ADR-082-the-storage-node-and-who-may-use-it.md),
[ADR-083](ADR/ADR-083-the-backup-and-coming-back-from-total-loss.md)), and 56 with agents
([ADR-090](ADR/ADR-090-agents-and-what-stops-them.md)). `Crypto/HashKind.h` holds the
list. A number that is missing here may be kept for something still to be built
([BuildPlan.md](BuildPlan.md)).

**Every version has a manifest.** It is signed, and it binds together everything needed
to read that version and nothing else: the object it belongs to, the version, the object's type, the
encoding version, and the chunks in order, each with its address and the **key epoch** and writer it
was encrypted under *(follows)*. A version reuses the unchanged chunks of earlier ones, which other
devices may have written under earlier epochs, so the epoch and the writer belong to the chunk, not
to the version. A device reads a version only through its manifest, so it can't be handed chunks
from one version as if they were another's.

**Encodings are versioned.** Every manifest, change and chunk states the version of the encoding it
uses. A device that meets a version it doesn't support says so — *unsupported version* — rather than
guessing, and canonical encodings are checked to be byte-identical on x86_64 and arm64 before any
wire compatibility is claimed.

**Names replace paths.** A *petname map* is an object that maps human names to heads: "Thesis draft"
to a document. A folder is a petname map, and so is anything else that groups objects. Because it
is an object, it syncs and merges like everything else.

**An app is an object too, but its identity doesn't depend on storage.** Each version
of an app's object holds a manifest and the components it names, and writing one is publishing the
app ([ADR-096](ADR/ADR-096-publishing-an-app.md)). A component's identity, though, is the **hash of
the component itself**, unencrypted, and that hash is in the manifest its publisher signs. How the bytes happen to be encrypted for
storage on a particular device never changes which app it is.

## Encryption and keys

- **Every object has its own key, and keys come in epochs.** Each version is encrypted under one
  **key epoch** of its object. **Holding an epoch's wrapped key is the read capability** described
  in [Identity.md](Identity.md#capabilities).
- **An epoch is named by what made it, not by a count.** An epoch is one signed record: the object,
  the device that made it, the position in your key-event log and the hosting decisions its
  readers were worked out from, and a fresh key — never derived from another epoch's — wrapped
  once for each of those readers and once for the recovery key. The epoch's name is the hash of
  that record, and the record is judged like a change: its signer was a device of yours at the
  position it cites, and it is on its signer's chain at or below any cut. Two devices that start
  an epoch while apart make two epochs. Both stand, and each chunk says which one it was encrypted
  under.
- **A device writes under an epoch only if the log position that epoch's record cites contains
  every removal, every exit from the object's hosting set and every rotation of the recovery key
  that the device knows of.** Otherwise it starts a new epoch, at that write. So removing a device,
  taking a machine out of a hosting set ([ActiveObjects.md](ActiveObjects.md#hosting)) and
  rotating the recovery key each cost nothing up front: every object concerned moves to a new
  epoch lazily, at its next write ([Identity.md](Identity.md#held-for-review)).
- **A key is wrapped for a device, to a key in that device's hardware.** Each device has a second
  hardware key, for unwrapping, named beside its signing key in the root-signed event that added
  it. That is what protects a stolen device's disk. An agent or an active object has no key
  ([Identity.md](Identity.md#principals)), so nothing is wrapped for it: it reads through a handle
  on a machine that holds the wrapped key, and its read is ended by expiry or a revoker, not by a
  new epoch.
- **Every object key is also wrapped for your recovery key, which is a key pair.** Every device
  holds its public half, which is all that wrapping needs, so no root key has to be present when a
  device writes. Its private half is stored encrypted so that either root security key can unlock
  it, and no device keeps it unlocked. It is what lets a new device read your objects after every
  old device is gone ([Identity.md](Identity.md#recovery-from-total-loss)). When a root security
  key is replaced, the private half is unlocked with the surviving one and re-locked for the new
  one.
- **Chunks are stored encrypted, and named by the hash of their ciphertext.** Any device, including
  one that does not hold the key, can then check that what it stores and sends is intact.
- **Several devices can write one object at once without ever reusing a nonce.** Each
  writer encrypts under its own subkey, derived from the object's key for that epoch and the
  writer's device identity. Two devices writing the same object concurrently therefore never encrypt
  under the same key and nonce, which is the one mistake that breaks the encryption outright. The
  exact construction is an ADR, and what it has to give against one device repeating itself is
  under [What the algorithms must give](#what-the-algorithms-must-give).
- **No deduplication across objects.** The same content in two objects is encrypted under two keys
  and stored twice. Deduplicating across keys would reveal which objects share content, and the
  space saved isn't worth designing for.
- **Untrusted compute is given content, never keys.** An object's key opens every version in its
  epoch, which is far more than a machine doing one piece of work needs. A machine you don't trust
  receives exactly the content its work needs, over an encrypted connection, and only after the
  egress check ([Execution.md](Execution.md#egress)). Its results come back through the call, and a
  device of yours writes them into your objects.

Your own devices are trusted storage, so per-object keys are not needed against them. They were
chosen because they make reading a capability, and because sharing with other people or using
untrusted storage then needs no redesign. The off-site backup is the first place that pays off: it
is untrusted storage, and it needed no new encryption ([Off-site backup](#off-site-backup)).

### What the algorithms must give

This section was accepted by the owner on 2026-12-22. It comes from a review of the designs
(2026-12-19) and chooses no algorithm. It says what the ADRs that choose them
([Deferred](#deferred)) have to meet. Each point follows from something already decided in this
document, and none can be put right once data has left your devices.

- **Every wrap of an object's key holds against a quantum computer, and so does the recovery
  key's.** An epoch's record goes to the off-site backup with every wrap in it, and stays there
  for as long as the backup does, on a machine that is trusted with nothing. Whoever keeps a copy
  can wait. A wrap made with elliptic curves or RSA alone can be opened by a large enough quantum
  computer, years later, from what the storage node already holds. A new epoch does not help,
  because the old record is still there. So each wrap is made with two schemes together — one of
  today's, and one believed to hold against a quantum computer — and opening it takes breaking
  both.
- **An epoch is as weak as its weakest wrap** *(follows)*. One reader whose wrap uses a scheme of
  today's alone opens every version in that epoch.
- **The recovery key can be such a pair from the start** *(follows)*. Its private half is software,
  locked by a secret from a root security key, so no hardware limits the choice.
- **A device's unwrapping key becomes two** *(follows)*. Key hardware unwraps only with the schemes
  it was built for, and those are today's. So a device has its hardware key and, beside it, a
  second key in software that the hardware seals. The first keeps a copied disk useless, and the
  second holds against a quantum computer. Both are named in the root-signed event that adds the
  device ([Identity.md](Identity.md#keys-signatures-and-algorithms)).
- **Encrypting never depends on a number the device has to remember.** A store can be put back to
  an earlier state: by the platform's own backup, or from a copied disk
  ([Platform.md](Platform.md#deferred)). A device that counts its nonces would then use one a
  second time under the same subkey, which breaks the encryption outright. Per-writer subkeys keep
  two devices apart and do nothing for one device against its own past. So a nonce is worked out
  from what is being encrypted, under the writer's subkey, or is random and long enough never to
  repeat. The same chunk encrypted twice by one writer in one epoch then gives the same
  ciphertext, which shows only that it is the same chunk.
- **A cache device is wrapped for what it keeps, not for everything.** An epoch's record wraps its
  key for every home device, for the recovery key, and for each cache device that keeps the
  object: one of an unfinished task is kept on all of them ([Where data lives](#where-data-lives)).
  For anything else, a cache device is given its wrap when it fetches the object. A home device
  hands it over, which is a privileged call ([Identity.md](Identity.md#when-a-suspension-bites)),
  and the wrap is a record of its own, judged like a change. A stolen phone then opens what it had
  been given and nothing else, as a node does ([ActiveObjects.md](ActiveObjects.md#nodes)).
- **Why that matters** *(follows)*: a removed device keeps the key of every epoch it was wrapped
  for, ciphertext is not secret — a relay carries it and a storage node holds it — and a new epoch
  begins only at an object's next write. A cache device wrapped for everything could, after its
  removal, still open every version that existed when it was removed, wherever it found the
  ciphertext, and not only what it had synced ([Identity.md](Identity.md#held-for-review)).

### What encryption doesn't hide

Encryption hides content, not everything about it. Whoever stores or carries your
objects can still see:

| Who | Can see |
|---|---|
| **A relay** carrying traffic between your devices | Which of your devices talk, when, and how much |
| **A storage node** holding the off-site backup | How many chunks you have and their sizes, when they change, the number of devices and root keys in your key-event log, of what kind each thing is that a device signed and in which order ([ADR-129](ADR/ADR-129-a-link-says-what-kind-of-item-it-is.md)), and when you back up |
| **Untrusted compute** | Everything it was given to work on, by design |

Content, names and the structure inside objects stay hidden from all three.

**Sizes can name content.** If chunks were cut in the same places for everybody, a file that somebody
else also has, such as a published document, would show in the run of its chunk sizes that you hold it, with
nothing decrypted. So a secret of the object decides where a blob is cut, and its size is padded to one of
a few. How large it is, roughly, still shows, and so does the exact size of content small enough for one chunk
([ADR-081](ADR/ADR-081-how-large-content-is-cut.md)).

## Durability

**A write is accepted only once it will survive a crash.** The object store keeps its data in
byte stores that only grow: a record is appended and flushed, and after a crash it is either there
whole or absent ([Platform.md](Platform.md#the-platform-contract)). A device makes a local write
durable in a fixed order:

1. The **chunks** it needs, each a record of its own.
2. The new version's **manifest**, which names those chunks, a record too.
3. **One record** that holds the **change**, which refers to the manifest; and the record of the
   **intent** the write belongs to, where it belongs to one
   ([Failure.md](Failure.md#intents-and-safe-retries)).

That last record is the one durable step. Only then does the write count as accepted locally,
and only then is it shown as *not yet synced*. **The head has no record of its own**: an object's
heads are the changes that no other change follows, so a head moves with the change that moves it
([ADR-054](ADR/ADR-054-what-the-object-store-keeps.md)). A crash at any point leaves the previous
head intact, no change ever refers to a chunk that isn't stored, and an effect and its intent
record are both there or both absent. Chunks stay records of their own so that an interrupted
transfer resumes where it stopped. Sync follows the same rule: a device sends a change only
together with whatever its manifest needs.

**A durable write that fails is a crash of that store.** The object store never repeats the flush
and carries on. Its process ends without answering, and the one that is started in its place opens
the store as it would after any crash
([ADR-055](ADR/ADR-055-when-the-object-store-answers.md)).

## Where data lives

The vision's thesis is that the machine is a cache, and devices take one of three roles:

| Role | Example | Keeps |
|---|---|---|
| **Home** | the server, the laptop | Everything: a full copy of every object |
| **Cache** | the phone | Recently used objects, plus everything **pinned** to keep offline |
| **Node** | a central or an edge machine | Only the active objects placed on it and what they own ([ActiveObjects.md](ActiveObjects.md#nodes)) |

- **Every unfinished task is pinned on every home and cache device.** Its objects and the app
  components it uses are kept on each of them, so a task started on the laptop is already on the
  phone when the train loses signal. Large blobs arrive in the background on an unmetered
  connection. A finished task falls back to ordinary caching. Tasks are described in
  [Workspace.md](Workspace.md#tasks-not-apps).
- **"Ready offline" means verified, not hoped.** A task is shown as *ready offline* on a
  device only once every object and component it needs is stored there and checked against its
  manifest. Until then it shows how far along it is.
- **Pinning has a budget.** Each device has a storage budget for pinning. A task that doesn't fit is
  shown as *not ready offline* on that device, plainly, rather than half-pinned in silence.
- **A cache device drops only what a home device has shown that it holds.** What was used longest ago goes first, and
  never what is pinned ([ADR-117](ADR/ADR-117-what-a-cache-device-keeps.md)).
- A cache device that needs an object it doesn't hold fetches it **by hash from any reachable
  device**.
- If no device holding it is reachable, the request fails with a visible **"not available
  offline"**. It never hangs, and it never pretends the object doesn't exist
  ([Failure.md](Failure.md#outcomes)).
- There is at least one home device, and the design assumes two, so that losing one device loses no
  data.

## Off-site backup

Home devices hold full copies, but they can all be in one house. So your objects are also backed up
to a **storage node somewhere else, which is trusted with nothing**. A storage node is a machine
that runs NeuronCore and speaks its protocol, so no other protocol is needed to reach it
([Vision.md](Vision.md#scope-of-the-first-design)). It can be a machine you rent or one somebody
else runs; it is trusted the same either way.

- **What it holds:** encrypted chunks, named by the hash of their ciphertext; the manifests and
  signed changes; your signed key-event log and each device's signing chain; your recovery key,
  still locked for the root security keys; and the **backup manifests** described below. No
  content in it is readable without a root security key.
- **What it can't do:** read the backup, or change it without that showing. Every chunk is checked
  against its name, every version against its manifest, and the key-event log against its
  signatures.
- **What it can do:** lose the backup, withhold it, or serve an older copy.

### Backup manifests and the checkpoint

Signatures prove that what arrived is authentic, **not that it is the latest**. An old, authentic
backup and a current one look the same from the inside. Two things close that gap:

- **A chain of backup manifests per home device.** Each home device, after pushing what is new,
  adds a signed backup manifest to **its own chain**: a **generation number** that only ever
  increases in that chain, the hash of the manifest before it, the frontier of your key-event log,
  and the head of every object as that device knows it. A manifest is published only after
  everything it refers to has been stored in the backup and checked, so a manifest never promises
  what isn't there. One chain has one writer, so two home devices that back up while apart can't
  overwrite each other's record.
- **An independent checkpoint.** The latest generation and hash of **each chain** are also stored
  on a **second storage node, run independently of the first** *(follows)*. It holds only those
  small records. Passing off an old backup as current would take both acting together.
- **A restore judges the signers, then takes the union.** The checkpoint node can't tell which
  machines are yours, so it keeps what it is given. The restoring device reads your key-event log
  and the signing chains first, and ignores every manifest above a device's cut
  ([Identity.md](Identity.md#device-lifecycle)). A backup manifest is a link on its device's
  signing chain like any change, so a stolen laptop that was removed can't make your backup look
  out of date by publishing a large number, whatever number it writes. What remains is combined:
  for each object, the heads from every remaining chain, reconciled by the object's own mode.

A restore compares the backup with the checkpoint. The outcomes are shown to you, with the backup's
age:

| Outcome | Meaning | What happens |
|---|---|---|
| **Verified** | Complete, and every chain as recent as its checkpoint | Normal recovery |
| **Stale** | Complete, but a chain is older than its checkpoint | Read-only recovery |
| **Incomplete** | A manifest refers to something missing or corrupt, or cites a part of your key-event log that the backup doesn't hold | Read-only recovery of what is intact |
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
Changing it means making a new object. This is the vision's "NeuronCore exposes the consistency
choice". There are three modes, a fourth that is deferred, and one exception:

| Mode | For | Rule | During a partition |
|---|---|---|---|
| **Merge (CRDT)** — the default | documents, notes, lists, petname maps, the workspace | Replicas that have the same admissible changes have the same value | Writes always succeed locally; shown as *not yet synced* until devices meet |
| **Decided by one device** | a lock, a budget, a task's export decisions | One **deciding device** puts every write in order | Writes fail visibly as *not committed* while the deciding device is unreachable. Never queued silently. |
| **Single writer** | a sensor log, a device's own settings, a device's audit log | Only the one device that owns it writes, and it can keep writing while isolated | Others see its writes when they sync |
| **Quorum** — *deferred* | — | A majority of devices agrees on one order, surviving one being away | — |

**The exception is your key-event log.** Conflicts in it are a security question, so it has its own
rules ([Identity.md](Identity.md#concurrent-identity-events)).

**Changes that a suspended or removed device signed above its cut are held for your review** in
every mode, rather than merged or dropped. What your other devices built on them depends on the
mode: in a merge object a held change stays in the history and counts for nothing, and in an
object decided by one device what was put in order after it is held with it
([Identity.md](Identity.md#held-for-review)).

### The deciding device is fixed

**An object's deciding device changes only when a root key removes it, and the same goes for a
single writer.** Handing the role to another device while the old one is only cut off,
not gone, would let both put writes in order, and two callers could each be told they hold the same
lock or the last unit of the same budget.

If a deciding device is lost:

1. Its objects stay readable, frozen at the last state each of your other devices holds.
2. You **remove that device with a root key**. The removal states a cut and **names an heir**: one
   device of yours that takes over everything the removed device decided, and everything only it
   wrote. It also says where the heir **starts**: the last link up to which the heir holds every
   item, which is never above the cut ([Identity.md](Identity.md#device-lifecycle)).
3. **The same objects carry on under the heir, from its start.** References to them and
   capabilities for them stay valid. An intent that was never sent runs under the heir as it would
   have before. An intent that was sent to the removed device and not answered is not run again as
   new: the heir answers it from the removed device's record where it holds one, and as *needs
   checking* otherwise ([Failure.md](Failure.md#intents-and-safe-retries)).
4. Anything the removed device decided above the heir's start — which a device that was cut off
   with it may still hold — is held for your review, even where it is below the cut.
5. **Accepting such a decision does not put it back into the order.** The heir decides it again,
   as a new write after its own and under the intent it was first made with. One that the heir has
   already carried out under that intent is recognized as the same, and one that no longer fits
   ends as *conflict*. For an object only the removed device wrote, the heir appends the accepted
   entries. Raising the cut alone would admit the old decision at a position the heir has already
   used, and one lock would have two holders.

**A *done* can be taken back in three cases**
([ADR-032](ADR/ADR-032-the-rules-for-authority-and-commitment.md), finding 3). From a removed
deciding device, above its heir's start. From a deciding device whose store was put back to an
earlier state, by a backup or a copied disk, and which then decided one place a second time: both
entries are held until a cut names one branch. And from the losing one of two heirs that were
named while apart, for what it decided as heir. Each is shown as *held for review* on the object
until it is decided. And a
*done* from a deciding device that is then lost, for a write no other device holds, is lost with
it.

The removal is what fences the old device off, and the one heir it names is what keeps the order
single: every device that has the removal agrees who decides now, and where a device was removed
twice one rule picks the heir ([Identity.md](Identity.md#device-lifecycle)). **This is not
failover.** Nothing changes hands by itself or because a device is merely unreachable; it takes
your act with a root key. A deciding device that can move without being removed, and quorum
consensus, need a fencing rule of their own, and are deferred together.

**Bookings and payments with the outside world are not consensus among your devices.** An airline or
a bank is someone else's system and is the authority over its own effects. Its answer is a remote
result that stays *not confirmed* until the other side confirms it
([Failure.md](Failure.md#outside-systems)).

## CRDT types

**NeuronCore provides a fixed set of CRDT types, and apps build their data out of them.** Every
device then merges with the same well-tested code, and two devices can't disagree because of a buggy
app-supplied merge.

- **Register** — a single value. Concurrent writes keep both values until one is chosen, so nothing
  is silently lost.
- **Counter** — increments and decrements from any device.
- **Set** — add and remove, where a remove only removes what it saw.
- **Map** — keys to any of these types, nested.
- **Sequence** — an ordered list, including text.

**A change to a merge object is an operation, not a new snapshot**, and a version's stored form is
its operations. A snapshot written on top of held content would contain that content, and the two
could not be told apart afterwards.

**Each type says what a held change leaves behind.** A held change stays in the history and counts
for nothing ([Identity.md](Identity.md#held-for-review)), and the value is a function of the
changes and of your key-event log:

- **Register** — a write replaces everything in its past, held or not. A held write is not shown.
- **Counter** — a held increment or decrement is not counted.
- **Set** — a held add is not in the set. A remove that saw only held adds does nothing until they
  are accepted.
- **Map** — a value created by a held change stays invisible, with everything written inside it.
- **Sequence** — what a held change inserted is not shown, but stays in place as an invisible
  anchor, as a removed element does, so that later insertions keep their place. What it removed
  is still there.

What this can't separate is meaning: a reply you wrote to a thief's paragraph stays, and the review
shows it beside the held text.

Merge code is replicated logic and follows AGENTS.md R21: deterministic, with no floating point, no
wall-clock time and one canonical encoding.

**The algorithm behind each type is in [ADR-048](ADR/ADR-048-the-merge-types.md).** An object keeps
the operations it was given and computes its value from them when it is read, so the order in which
changes arrive can't change the value.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Algorithms**, by now all decided: where a blob is cut is
  [ADR-081](ADR/ADR-081-how-large-content-is-cut.md). The encryption, which also commits
  to its key, is [ADR-038](ADR/ADR-038-encrypting-what-is-stored.md), and the key wrapping
  [ADR-039](ADR/ADR-039-wrapping-a-key.md).
- **Encodings and formats**, by now all decided: changes and manifests
  ([ADR-043](ADR/ADR-043-the-canonical-encodings.md)), epochs and chunks
  ([ADR-049](ADR/ADR-049-epochs-grants-and-chunks.md)), and backup manifests
  ([ADR-083](ADR/ADR-083-the-backup-and-coming-back-from-total-loss.md)). A head has no record of
  its own ([Durability](#durability)).
- **How devices find each other** (*Networking* in [Vision.md](Vision.md#open-topics)). What they then
  say to sync is [ADR-062](ADR/ADR-062-what-object-stores-say-to-each-other.md).
- **History.** Old versions are kept for 90 days, and then they are gone for good *(owner, 2026-12-23)*. Still
  open: what that means for a merge object, whose value is all of its operations, when history can be pruned while
  keeping the snapshots and decoders still needed, and how unreachable chunks are collected — on your devices
  and in the backup.
- **The backup in detail.** Who runs the two storage nodes, and checking later that a node still has
  what it had. Who may read and write on one, a new device that is not yet in your key-event log
  included, is [ADR-082](ADR/ADR-082-the-storage-node-and-who-may-use-it.md), and how a backup is
  written and read back [ADR-083](ADR/ADR-083-the-backup-and-coming-back-from-total-loss.md).
- **Key epochs in detail.** How long the records of old epochs are kept.
- **Pinning beyond unfinished tasks.** The pinning budget, and what gives way when it is full, are
  [ADR-117](ADR/ADR-117-what-a-cache-device-keeps.md).
- **How concurrent register values are shown to you.** The algorithm behind each type is decided
  ([ADR-048](ADR/ADR-048-the-merge-types.md)), and so are the bytes of a change's operations
  ([ADR-053](ADR/ADR-053-the-content-of-a-change.md)).
- **App-supplied merge functions**, if the fixed set proves too small.
- **Moving a deciding device, and quorum consensus**, together with the fencing rule both need.
