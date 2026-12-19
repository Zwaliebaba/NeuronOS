# Identity, capabilities and trust

**Status:** first design, agreed with the owner on 2026-12-06, revised the same day after
walkthroughs 1 and 2 ([Walkthroughs.md](Walkthroughs.md)) and after the external architecture
review; walkthrough 3 changed its wording on the off-site backup and on nodes, removed the
two-device path for changing your devices, and tightened the freshness rule. Walkthrough 4, run
over an independent review, settled where a device's authority comes from, how the changes of a
suspended or removed device are judged, and who inherits what a removed device decided. On
2026-12-19 the kernel was dropped: a device became an installation on a platform, and the platform
joined what is trusted ([Platform.md](Platform.md)). It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design): a research prototype for one person across their
own devices. Anything that only matters once other people are involved is listed under *Deferred*
rather than designed here.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. Entries marked *(review)* were adopted from the external architecture review. Both are
written down so that they can be challenged.

## The model

Everything in NeuronOS is built from three primitives:

| Primitive | Means | Example |
|---|---|---|
| **Principal** | *who*: something that holds a key pair, or that a device of yours signs for | you, your laptop, an agent |
| **Object** | *what*: content-addressed, versioned data | a document, a key-event log, the workspace |
| **Capability** | *may*: a principal may do something to an object, under conditions | "the Research agent may append to this notebook until Friday" |

Running something means a principal running a component that holds capabilities over objects. The
Wasm runtime, the object store and the identity broker exist to enforce and move these three
things, and do nothing else.

## Identities are self-certifying

There is no central authority, and none is needed to create, check or change an identity.

- **An identity is the hash of its first event.** The *inception event* contains the identity's
  first public keys and a commitment (a hash) to each one's next key. The identifier is the hash of
  that event, so anyone can check that an identifier and a key belong together without asking
  anyone.
- **Every later change is an event in the identity's key-event log**: adding a device, removing a
  device, rotating a key. Each event is signed and names, by hash, the events its signer had seen,
  so it can't be rewritten or dropped without showing.
- **Pre-rotation.** Each key commits to the hash of the key that will replace it. Someone who steals
  the current key still can't rotate the owner out, because they don't hold the committed next key.
- **The log is an object**, synced across the owner's devices. With one person there is nobody else
  to agree with, so no ledger is involved, but the log has its own merge rule
  ([Concurrent identity events](#concurrent-identity-events)).

**No blockchain.** The vision first placed identities in a blockchain. What the owner wanted from it
was *no central authority*, and self-certifying identifiers give that on their own, without the
cost, latency and publicity of a shared ledger. If a public anchor is ever wanted, a key-event log
can publish its latest hash to one. That is an extension, not part of this design.

## Principals

```
You (person)            identifier = hash of the inception event
│                       root keys: two hardware security keys, either one acts alone
├── Laptop (device)     own key, generated in hardware, never leaves the device
├── Phone  (device)     own key, generated in hardware
├── Server (device)     own key, generated in hardware
└── Agent "Research"    delegated by you: narrow capabilities, budget, short lifetime
```

- **The person** is the identity that owns everything. It has **two root keys, each on its own
  hardware security key** (FIDO2/USB). A security key can't copy its key to another, so the two are
  different keys, and **they are equal**: either one can do anything a root key can do, on its own.
  Each commits to its own next key. If one is lost, the other removes it and adds a replacement.
  One can travel while the other stays somewhere safe. Root keys are used whenever the set of your
  devices changes, for recovery, and to undo what a thief did.
- **Every use of a root key needs its PIN** (FIDO2 user verification), and the security key's
  signature covers the hash of the **exact event** being authorized *(review)*. A signature made
  for one event can't be replayed to authorize another, and a found or stolen security key is
  useless without its PIN, which the key itself locks after a few wrong attempts.
- **Each device** has its own key pair, generated inside its TPM or secure enclave, which NeuronOS
  reaches through its port ([Platform.md](Platform.md#the-platform-contract)). The key is never
  exported and can only be used while the device is unlocked. In the prototype a software key
  stands in; that tests the software path only, not physical custody. The person's log delegates
  to the device: "this key acts for me". A device is one installation of NeuronOS, under one
  account on one machine ([Platform.md](Platform.md#what-neuronos-is-on-a-machine)).
- **A device does its everyday signing with a working key.** Hardware signs slowly, far too slowly
  to sign every change and every call. So the hardware key signs only a certificate for a
  short-lived **working key**, held in software while the device is unlocked, and the working key
  signs everything else. A signature counts when its working key was certified by a device of
  yours. How long a working key lives is deferred.
- **A node** is a device that exists to host active objects, in a datacenter or at the edge. It is
  headless, and it is given keys only for what is placed on it
  ([ActiveObjects.md](ActiveObjects.md#nodes)). Nobody is there to unlock it, so it unlocks itself
  when it starts.
- **Agents and workloads** are principals that the person or a device delegates to, holding
  narrowed capabilities. **They hold no key that travels between machines** *(follows)*: the machine
  running one signs for it with its own working key and presents the delegation, which is the rule
  for an active object ([ActiveObjects.md](ActiveObjects.md#authority)). A key that had to follow
  an agent from machine to machine could be copied from any of them.

**Accepted limit of two equal root keys:** whoever holds either key *and* its PIN has full
authority. Two equal keys were chosen for resilience against loss; the PIN is what protects against
theft.

### Device lifecycle

**Any device can suspend; only a root key can change.** Devices can get stolen together — a laptop
and a phone in one bag — so no number of devices acting alone may change which devices are yours. A
suspension only takes authority away and can be undone, so it is open to any device you can confirm
on. Everything else takes a root key.

| Event | Who signs it | Takes effect |
|---|---|---|
| **Suspend a device** (lost, stolen) | **Any one** of your interactive devices | On each device as soon as it learns of it. Reversible. |
| **Lift a suspension** | A root key | On each device as soon as it learns of it |
| **Add a device** | A root key. The event says what kind of device it is. | On each device as soon as it learns of it |
| **Remove a device** (lost, stolen, retired) | A root key. The event states a cut and names an heir. | On each device as soon as it learns of it |
| **Recover** (no device of yours left to use) | A root key | See [Recovery from total loss](#recovery-from-total-loss) |
| **Rotate a key** | The key being rotated, revealing the key it committed to | On each device as soon as it learns of it |

*Changed 2026-12-06:* a device could also be added or removed by two interactive devices together,
after a waiting period that any device could cancel, and an addition became final only once every
device had acknowledged it. That path is removed. With nodes in the key-event log it would rarely
have finished, because an edge node that is cut off can't acknowledge, and a stolen node could have
cancelled your changes for as long as it liked ([Walkthroughs.md](Walkthroughs.md), gap V). What it
bought was adding a device without a security key at hand. What it cost was the waiting period, the
acknowledgments, finality, cancels and most of the cases the formal state machine had to cover.

- **The event that adds a device says what kind of device it is** *(follows)*: its role — home,
  cache or node ([Objects.md](Objects.md#where-data-lives)) — whether it is interactive, and for a
  node whether it stands **on your premises or is rented**. These facts decide who is given keys
  and who may suspend, so they are root-signed entries in your key-event log. They are not kept in
  a merged description that any device, including a node cleared for almost nothing, could rewrite.
- **A removal or a suspension states a cut.** Every device numbers what it signs, counting upwards.
  The event that suspends or removes a device says "accept this device's work up to number *n*",
  where *n* is the last its signer had seen. What happens above the cut is under
  [Held for review](#held-for-review).
- **A removal names an heir.** For everything the removed device decided, and everything only it
  wrote, the removal names one device of yours that takes over from the cut
  ([Objects.md](Objects.md#the-deciding-device-is-fixed)). There is still no failover: nothing
  changes hands until you remove the old device with a root key.
- **A headless device never suspends another.** A server or a node has no screen on which you could
  confirm, and a device that suspended on request would let anyone who compromised it switch off
  the rest.
- **The stolen bag.** A thief holding your laptop and phone can suspend your other devices, and
  nothing more: they can't add a device, remove one, or lift a suspension. When you return with a
  root key you lift the suspensions and remove what was stolen.
- **Carry one root security key when travelling**, and leave the other somewhere safe. Without one
  you can't add a newly bought device until you are back with the other.

### When a suspension bites

A suspension can't take effect on a device that hasn't heard of it yet. So "at once" means: **on each
device, from the moment that device learns of it** — it then refuses the suspended device's calls
and holds its work above the cut. What happens before that depends on the kind of authority:

- **A device's own work rests on membership, not on a clock.** A change or a call signed by a device
  is judged from your key-event log alone: was the signer a device of yours at the log position it
  cites, and is its number at or below any cut. A device's own authority does not expire, so a
  laptop that was offline for three weeks comes back with valid work.
- **Delegated authority expires.** A delegation to an agent or to an active object, a hosting
  decision and an export decision are tokens with an expiry
  ([Capabilities](#capabilities)). Each is renewed by the device that issued it, and only while that
  device's own view of your key-event log is fresh.
- **A privileged call needs a fresh receiver.** A call is *privileged* when it grows authority or
  can't be undone: handing over a wrapped key, a hosting or export decision, an outside effect. A
  device accepts one from another device only while its view of your key-event log is **fresh**: it
  has synced the log, within the freshness period, with a device **other than the one making the
  call**. A suspended device that hides its own suspension can then not vouch for itself.
- **With only two devices, the caller counts.** If your key-event log holds no third device, a sync
  with the caller keeps the receiver fresh. Nobody else exists who could know more, and without
  this the two could never hand each other anything.
- **A suspension is always accepted**, however stale the device receiving it. It only takes
  authority away.
- **An ordinary call is not privileged.** The receiver judges it against the log as it knows it. A
  suspended device can therefore still make ordinary calls to a device that hasn't heard; the
  changes those cause are above the cut, and are held as soon as the news arrives.

**Accepted limit:** two devices can keep each other fresh. Two stolen devices can vouch for each
other to a third, and two honest devices cut off together stay "fresh" while sharing the same old
view. Closing that takes more than one witness, and is deferred with the other questions of time.

Expiry and freshness are checked against the receiving device's clock, and both periods are long
compared with the clock skew between your devices *(review)*. A device never accepts a time earlier
than the latest signed time it has already seen *(follows)*, so setting a clock back does not bring
an expired token back. How time is kept trustworthy beyond that is deferred.

### Pairing a headless device

A headless device shows a short **pairing code** on its console, and you type that code into the
interactive device approving it. The code is **derived from the joining device's public key and
this pairing session** *(review)*, so it proves that the machine asking to join is the one in front
of you and can't be reused for another key or another session.
The approving device shows which key it is admitting. A code expires after a few minutes and allows
only a few attempts.

### Held for review

**Work a suspended or removed device signed above its cut is held for your review.** If a removed
device comes back online — found again, or in a thief's hands — it may offer changes it signed
before it was removed. Your own offline edits and a thief's look the same, so they are neither
merged nor dropped: your devices hold them aside and show them to you to accept or discard.

- **Held is decided by the number, not by who saw what.** A change is held when its signer's number
  is above the cut. Every device that has the same key-event log holds the same changes, whichever
  of them it had already received (AGENTS.md R25).
- **What was built on a held change is held with it** *(follows)*. A device that hadn't heard of
  the cut may have merged such a change and written on top of it. Its own changes that name the
  held one wait with it, and are released or discarded with it.
- **Where two cuts exist, the lower applies** *(follows)*: of every suspension that still stands,
  and of the removal.
- **Your decision is an event too** *(follows)*. Accepting held work raises the cut to a number you
  choose, and takes a root key, because it gives back authority that a suspension or a removal took
  away. Discarding needs no event: the work stays above the cut.

**Accepted limit:** removing a device stops *future* access. Every object it could read gets a new
key epoch for versions written afterwards ([Objects.md](Objects.md#encryption-and-keys)), and the
removed device is never given it. Data the device had already synced stays readable on it. No
design can take back what a stolen device already holds; hardware-backed keys and the device lock
are what slow a thief down.

### Concurrent identity events

Your devices can each append to your key-event log while apart, so the log is a history that may
branch, not a single chain. Devices merge branches when they meet. That makes the key-event log the
one object whose consistency is none of the modes in [Objects.md](Objects.md#consistency): it has
its own rules, and **every device that holds the same events derives the same result from them**
(AGENTS.md R21).

1. **Authority comes from the past.** Each event names the events its signer had seen. Who was a
   member, and with which rights, is worked out from those events only.
2. **An event counts** if its signers had the authority to sign it, according to that past, and it
   hasn't been voided.
3. **A removal voids.** When a device is removed, every event that device signed above the
   removal's cut is void.
4. **Void spreads to what depends on it** *(review)*. An event whose authority came from a void event is void
   too: a device added by a void event, and everything that device signed. An event that merely
   *saw* a void event is unaffected.
5. **A lift ends only the suspensions it had seen** *(follows)*. A suspension signed on another
   branch, which the root key had not seen when it lifted, still stands.
6. **The two root keys can conflict** *(review)*. If they sign contradictory events concurrently — each removing
   the other, say — **both events are void, and your identity is shown as *contested***. Nothing that
   needs root authority proceeds while it is contested; ordinary work on your devices carries on.
   Two equal keys mean the protocol cannot decide between them, and that is the accepted cost of
   choosing them. It only arises if someone else has a root key and its PIN.

These rules are written to be turned into a small formal state machine, checked against every
ordering of adds, suspensions, lifts and removals across partitioned devices. That specification
is the next design step ([Vision.md](Vision.md#open-topics)).

## Recovery from total loss

If every device is gone — a fire at home while your bag is stolen — a surviving root key is enough to
get everything back, **provided the backup can be shown to be current**:

1. **On a new device, a root key restores your identity.** The key-event log is fetched from the
   off-site backup ([Objects.md](Objects.md#off-site-backup)). Its signatures and hash links show
   whether it was altered, but **not whether it is the latest**: a storage node could serve an old,
   authentic copy. So the backup's signed manifest is compared with the **independent checkpoint**,
   kept on a second storage node.
2. **If the backup is verified as current up to the checkpoint**, the root key adds the new device,
   removes every lost one — naming the new device as their heir — and unlocks your **recovery
   key**. Every object key is also wrapped for
   that recovery key ([Objects.md](Objects.md#encryption-and-keys)), so the new device can read every
   object in the backup, and it becomes a home device.
3. **If the backup is older than the checkpoint, incomplete, or its freshness can't be established**
   — because the checkpoint can't be reached — you get a **read-only recovery**. You can read
   everything the backup holds, and you are shown how old it is. But nothing resumes until you
   explicitly decide to continue from it: no sync, no adding devices beyond the recovering one, no
   capability tokens, no external effects *(review)*. An old backup can describe devices or a root
   key you have since removed, and acting on it automatically would bring them back.

What you lose is whatever never reached the backup. You need to know, without any device, where
your backup and your checkpoint are kept and how to reach them: the address and the key of each
storage node.

### A disclosed recovery key

Losing a root key and having your recovery key disclosed are different events, with different
remedies *(review)*:

- **A lost root key** is removed by the other one, and a replacement is added. The recovery key is
  re-locked for the replacement.
- **A recovery key that may have been disclosed** — because a root key and its PIN were both stolen,
  say — is **rotated**: a new recovery key, and a new key epoch for every object, so new versions are
  wrapped only for the new one. Backups taken before the rotation stay readable to whoever has the
  old recovery key, which is the accepted limit.

## Capabilities

A capability names an object, the rights over it and its caveats: conditions such as an expiry, a
budget or a sensitivity limit. Delegation only ever **narrows**: a delegated capability can lose
rights or gain caveats, never the reverse.

| Right | How it is held | How it is checked | How it is revoked |
|---|---|---|---|
| **Read** an object | The object's key for the current epoch, wrapped for each allowed principal | Without the key there is nothing to read | A new epoch whose key is not wrapped for the revoked holder |
| **Write** an object | For a device, membership in your key-event log. For an agent or an active object, a signed delegation that expires. | Every change is signed, numbered by its signer, and cites the log position its signer knew. Replicas admit it if the signer had the authority there and is not above a cut. | A suspension or a removal, by its cut. For a delegation, also expiry or a revoker. |
| **Invoke** a service or run a component | Across machines, a signed token naming issuer, holder, target, rights, caveats, expiry and the chain it was delegated through. On one machine, a handle: an IPC channel that only the process it was handed to holds ([Platform.md](Platform.md#confinement)). | The identity broker checks the chain and turns it into a local handle | Expiry without renewal, suspension of the holder, or switching off a *revoker* object in the chain |

**A token is bound to its holder** *(review)*. It names the holder — a device, or an agent or active
object that a device signs for — and every call that presents it is signed by that device's working
key, covering the target machine, the operation and the request. A
token copied from one call can't be replayed elsewhere, against another target or for another
operation.

**A local handle is exactly as wide as the token it came from.** The broker gives it the token's
rights, caveats and expiry, and ties it to the broker's current view of your identity. It dies when
the token expires, when the holder is suspended or removed, and when the broker or the service
holding it restarts *(review)*.

Tokens are short-lived, and each is renewed automatically by the device that issued it. **Revoking
a token means it stops being renewed**, and the revoker is the kill switch for when waiting for
expiry is too slow.

## Trust and threats

The first design defends against:

- **A lost or stolen device, including several stolen together.** Hardware-backed device keys, the
  device lock, suspension by any one interactive device, a cut above which a device's work is
  held, a root key for every change to which devices are yours, and a new key epoch after removal.
- **Losing every device.** Two root security keys, an off-site backup with an independent
  checkpoint, and a recovery key bring back both your identity and your data
  ([Recovery from total loss](#recovery-from-total-loss)).
- **A lost or stolen node.** A node holds keys only for what was placed on it, so it exposes that
  work and nothing else ([ActiveObjects.md](ActiveObjects.md#nodes)). It is suspended and removed
  like any other device. A node unlocks itself when it starts, so until it is suspended it works
  for whoever holds it, which is the accepted limit.
- **Untrusted storage, for the off-site backup only.** The backup's storage node holds only
  ciphertext, signed metadata and the locked recovery key. It can lose your backup, withhold it or
  serve an old copy, but it cannot read it, change it without that showing, or pass off an old copy
  as current while the checkpoint is reachable ([Objects.md](Objects.md#off-site-backup)).
- **Untrusted compute** (machines that are not yours):
  - *Integrity:* every result carries evidence of how it was produced, and is a proposal until a
    device of yours checks and commits it ([Failure.md](Failure.md#evidence-for-results)).
  - *Confidentiality:* sensitivity is enforced where data leaves your devices
    ([Execution.md](Execution.md#egress)). Untrusted compute is assumed to see everything it is
    given, and it is **given content, never keys** ([Objects.md](Objects.md#encryption-and-keys)).

The first design does **not** defend against:

- **The platform.** The operating system underneath, whoever administers the machine, and other
  programs running under your account on it are trusted. Everything above that rests on
  cryptography still holds on a machine whose platform is honest; none of it holds on one whose
  platform is not ([Platform.md](Platform.md#what-is-trusted)).
- **Untrusted storage, other than the backup.** Every machine that holds your objects for use is
  yours, and is trusted with what it holds. There, encryption protects against a stolen device's
  disk and against eavesdropping on the network, not against your own storage.
- **Malicious apps and agents.** They are **trusted for now**. Capabilities, isolation, budgets
  and the audit trail all exist, so their *structure* is in place, but budgets are tracked and
  reported rather than enforced, and isolation is not hardened against deliberate attacks such as
  side channels ([Execution.md](Execution.md#instances)). Hardening later means enforcing what is
  already there, not redesigning it.
- **The operator of a rented node.** Whoever runs the machine can read its memory, and with it the
  keys of everything placed there. A sensitive task is therefore never placed on a rented node
  ([ActiveObjects.md](ActiveObjects.md#hosting)); for anything else you place there, this is the
  accepted limit.
- **A stolen root key together with its PIN** ([Principals](#principals)).

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **The formal state machine** for identity events, and its checked counterexamples. This is the
  next design step.
- **Algorithms.** The signature scheme, the hash and the key-wrapping scheme. These are ADRs, and
  the code is written in-house to AGENTS.md R15. The choice is not free: a security key and a TPM
  each sign only with the schemes, and over the formats, that they were built for.
- **Working keys.** How long one lives, how its certificate is written, and what a device does with
  the old one.
- **Leaving a contested identity.** What you do when your two root keys have conflicted, and
  exactly which pairs of events count as contradictory. Until this is designed, a contested
  identity stays contested.
- **Encodings.** The exact format of key events and capability tokens.
- **Security-key profile.** Which authenticators are supported, how a root key signs an event
  (WebAuthn assertion or a raw CTAP signature), and how the recovery secret is derived (the CTAP
  `hmac-secret` extension or WebAuthn PRF). These depend on the hardware and are checked on each
  supported combination.
- **Finding your devices, and the session between them** — see *Networking* in
  [Vision.md](Vision.md#open-topics).
- **Time and lifetimes.** Token lifetimes, renewal intervals, the freshness period, how clocks are
  kept trustworthy, and a freshness rule that holds against two devices vouching for each other.
- **Undoing a thief's changes.** Changes a stolen device made and your devices had already merged,
  before it was suspended, can be undone from history. Whether recovery offers to roll back
  everything a device did after a chosen moment is deferred.
- **Agents during recovery.** What happens to agents' delegations when your identity is recovered.
- **More than one person.** Sharing with other people, accepting an invitation, recognizing a
  contact, withdrawing a grant across owners, global human-readable names, witnesses for key-event
  logs, isolation between owners, and payments.
