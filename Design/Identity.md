# Identity, capabilities and trust

**Status:** first design, agreed with the owner on 2026-12-06, revised the same day after
walkthroughs 1 and 2 ([Walkthroughs.md](Walkthroughs.md)) and after the external architecture
review ([Reviews.md](Reviews.md)); its wording on the off-site backup and on nodes follows
walkthrough 3. It covers the scope set in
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
| **Principal** | *who*: something holding a key pair | you, your laptop, an agent |
| **Object** | *what*: content-addressed, versioned data | a document, a key-event log, the workspace |
| **Capability** | *may*: a principal may do something to an object, under conditions | "the Research agent may append to this notebook until Friday" |

Running something means a principal running a component that holds capabilities over objects. The
kernel, the Wasm runtime, the object store and the identity broker exist to enforce and move these
three things, and do nothing else.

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
  One can travel while the other stays somewhere safe. Root keys are used rarely: for recovery, for
  changes that shouldn't wait, and to undo what a thief did.
- **Every use of a root key needs its PIN** (FIDO2 user verification), and the security key's
  signature covers the hash of the **exact event** being authorized *(review)*. A signature made
  for one event can't be replayed to authorize another, and a found or stolen security key is
  useless without its PIN, which the key itself locks after a few wrong attempts.
- **Each device** has its own key pair, generated inside its TPM or secure enclave. The key is never
  exported and can only be used while the device is unlocked. Under QEMU, a virtual TPM stands in;
  that tests the software path only, not physical custody. The person's log delegates to the
  device: "this key acts for me".
- **A node** is a device that exists to host active objects, in a datacenter or at the edge. It is
  headless, and it is given keys only for what is placed on it
  ([ActiveObjects.md](ActiveObjects.md#nodes)).
- **Agents and workloads** are principals that the person or a device delegates to, holding
  narrowed capabilities. Their keys may be short-lived.

**Accepted limit of two equal root keys:** whoever holds either key *and* its PIN has full
authority. Two equal keys were chosen for resilience against loss; the PIN is what protects against
theft.

### Device lifecycle

**Suspend fast, change slowly.** Devices can get stolen together — a laptop and a phone in one bag —
so no number of devices acting alone may take over your identity quickly. And **authority may only
grow once a change is final, while it may shrink provisionally**: a device that has been given
object keys can't be made to forget them, but a device that was wrongly suspended or removed can
simply be reinstated.

| Event | Who signs it | Takes effect |
|---|---|---|
| **Suspend a device** (lost, stolen) | **Any one** of your interactive devices | On each device as soon as it learns of it. Reversible. |
| **Lift a suspension** | A root key | On each device as soon as it learns of it |
| **Add a device** | An interactive device together with a **root key** | At once |
| | **Two** interactive devices, each confirmed by you on its own screen | Only when **final**: see below |
| **Remove a device** (lost, stolen, retired) | Any device together with a **root key** | At once |
| | **Two** interactive devices, each confirmed by you on its own screen | Provisionally, when its waiting period ends. A cancel reverses it. |
| **Cancel a pending change** | **Any** of your devices, **including a suspended one**, or a root key | As soon as it is seen, on every branch |
| **Recover** (no device of yours left to use) | A root key | See [Recovery from total loss](#recovery-from-total-loss) |
| **Rotate a key** | The key being rotated, revealing the key it committed to | At once |

- **When a two-device addition becomes final.** The waiting period has passed, **and every device of
  yours — including suspended ones — has signed that it has seen the addition**, and none has
  cancelled it. Until then the new device receives **no object keys and no capabilities**. A device
  that is lost can't acknowledge, so while one is missing a two-device addition never becomes
  final; adding a device then takes a root key. This is what makes a cancel that is still on its way
  impossible to overtake *(review)*.
- **A two-device removal is provisional.** It only takes authority away, so it may take effect on a
  branch when its waiting period ends there. If a cancel from another branch arrives later, the
  device is reinstated and given new key wraps. Nothing was disclosed in between *(review)*.
- **The waiting period** is long enough for you to notice — 72 hours is the working figure, and the
  exact length is deferred. During it the change is shown as *pending* on every device that knows
  of it, and any device may cancel it.
- **Cancelling is open to every device, even a suspended one.** A cancel can only stop a change,
  never make one, so it is safe to allow widely. That is what defeats the stolen bag: a thief
  holding your laptop and phone can suspend your server, but the server can still cancel the
  thief's pending changes, and the thief's additions can never become final without the server's
  acknowledgment. Nothing permanent happens until you return with a root key.
- **Only a device you can confirm on co-signs.** A headless device, such as a server, never
  co-signs an identity event: it has no screen on which you could confirm, and a device that
  co-signed on request would let one compromised device act as two. A headless device can still
  acknowledge and cancel.
- **Carry one root security key when travelling**, and leave the other somewhere safe. With a
  laptop, a phone and a server, a stolen bag leaves you no interactive device, and only a root key
  lets a newly bought one join at once.

### When a suspension bites

A suspension can't take effect on a device that hasn't heard of it yet. So "at once" means: **on each
device, from the moment that device learns of it** — it then rejects the suspended device's tokens
immediately, even unexpired ones. Before that, the exposure is bounded by two rules *(review)*:

- **Every capability token expires**, and the token lifetime is the longest a device that hasn't
  heard of a suspension can go on honouring the suspended device's tokens.
- **A device renews tokens, and accepts privileged calls from another device, only while its view
  of your key-event log is fresh**: it has synced the log with another of your devices within one
  token lifetime. A device that has been isolated longer than that stops accepting privileged calls
  — identity events, key wraps, external effects — until it has caught up. Your own work on it
  carries on; it is calls from *other* devices it stops trusting.

Expiry is checked against the receiving device's clock, and token lifetimes are long compared with
the clock skew between your devices *(review)*. How time is kept trustworthy is deferred.

### Pairing a headless device

A headless device shows a short **pairing code** on its console — the serial output, under QEMU —
and you type that code into the interactive device approving it. The code is **derived from the
joining device's public key and this pairing session** *(review)*, so it proves that the machine
asking to join is the one in front of you and can't be reused for another key or another session.
The approving device shows which key it is admitting. A code expires after a few minutes and allows
only a few attempts.

### Held for review

**Changes a suspended or removed device made, and that your other devices hadn't seen, are held for
your review.** If a removed device comes back online — found again, or in a thief's hands — it may
offer changes it signed before it was removed. Your own offline edits and a thief's look the same,
so they are neither merged nor dropped: your devices hold them aside and show them to you to accept
or discard.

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
3. **A removal voids.** When a device is removed, every event that device signed which the removal's
   signers had not seen is void.
4. **Void spreads to what depends on it** *(review)*. An event whose authority came from a void event is void
   too: a device added by a void event, and everything that device signed. An event that merely
   *saw* a void event is unaffected.
5. **A cancel overrides the change it cancels**, whichever branch each was on.
6. **Additions wait for finality; removals and suspensions are provisional**, as set out in the
   [device lifecycle](#device-lifecycle).
7. **The two root keys can conflict** *(review)*. If they sign contradictory events concurrently — each removing
   the other, say — **both events are void, and your identity is shown as *contested***. Nothing that
   needs root authority proceeds while it is contested; ordinary work on your devices carries on.
   Two equal keys mean the protocol cannot decide between them, and that is the accepted cost of
   choosing them. It only arises if someone else has a root key and its PIN.

These rules are written to be turned into a small formal state machine, checked against every
ordering of adds, cancels and removals across partitioned devices. That specification is the next
design step ([Vision.md](Vision.md#open-topics)).

## Recovery from total loss

If every device is gone — a fire at home while your bag is stolen — a surviving root key is enough to
get everything back, **provided the backup can be shown to be current**:

1. **On a new device, a root key restores your identity.** The key-event log is fetched from the
   off-site backup ([Objects.md](Objects.md#off-site-backup)). Its signatures and hash links show
   whether it was altered, but **not whether it is the latest**: a storage node could serve an old,
   authentic copy. So the backup's signed manifest is compared with the **independent checkpoint**,
   kept on a second storage node.
2. **If the backup is verified as current up to the checkpoint**, the root key adds the new device,
   removes every lost one, and unlocks your **recovery key**. Every object key is also wrapped for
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
| **Write** an object | A signed write capability | Every change is signed, and replicas reject a change whose signer holds no valid write capability | Suspension, removal or expiry |
| **Invoke** a service or run a component | Across machines, a signed token naming issuer, holder, target, rights, caveats, expiry and the chain it was delegated through. On one machine, an unforgeable kernel handle. | The identity broker checks the chain and turns it into a local handle | Expiry without renewal, suspension of the holder, or switching off a *revoker* object in the chain |

**A token is bound to its holder** *(review)*. It names the holder's key, and every call that
presents it is signed by that key, covering the target machine, the operation and the request. A
token copied from one call can't be replayed elsewhere, against another target or for another
operation.

**A local handle is exactly as wide as the token it came from.** The broker gives it the token's
rights, caveats and expiry, and ties it to the broker's current view of your identity. It dies when
the token expires, when the holder is suspended or removed, and when the broker or the service
holding it restarts *(review)*.

Tokens are short-lived and renewed automatically by your devices. **Revoking a token means it stops
being renewed**, and the revoker is the kill switch for when waiting for expiry is too slow.

## Trust and threats

The first design defends against:

- **A lost or stolen device, including several stolen together.** Hardware-backed device keys, the
  device lock, suspension by any one device, waiting periods that any device can cancel, finality
  before authority grows, and a new key epoch after removal.
- **Losing every device.** Two root security keys, an off-site backup with an independent
  checkpoint, and a recovery key bring back both your identity and your data
  ([Recovery from total loss](#recovery-from-total-loss)).
- **A lost or stolen node.** A node holds keys only for what was placed on it, so it exposes that
  work and nothing else ([ActiveObjects.md](ActiveObjects.md#nodes)). It is suspended and removed
  like any other device.
- **Untrusted storage, for the off-site backup only.** The backup's storage node holds only
  ciphertext, signed metadata and the locked recovery key. It can lose your backup, withhold it or
  serve an old copy, but it cannot read it, change it without that showing, or pass off an old copy
  as current while the checkpoint is reachable ([Objects.md](Objects.md#off-site-backup)).
- **Untrusted compute** (edge or cloud machines that are not yours):
  - *Integrity:* every result carries evidence of how it was produced, and is a proposal until a
    device of yours checks and commits it ([Failure.md](Failure.md#evidence-for-results)).
  - *Confidentiality:* sensitivity is enforced where data leaves your devices
    ([Execution.md](Execution.md#egress)). Untrusted compute is assumed to see everything it is
    given, and it is **given content, never keys** ([Objects.md](Objects.md#encryption-and-keys)).

The first design does **not** defend against:

- **Untrusted storage, other than the backup.** Every machine that holds your objects for use is
  yours, and is trusted with what it holds. There, encryption protects against a stolen device's
  disk and against eavesdropping on the network, not against your own storage.
- **Malicious apps and agents.** They are **trusted for now**. Capabilities, isolation, budgets
  and the audit trail all exist, so their *structure* is in place, but budgets are tracked and
  reported rather than enforced, and isolation is not hardened against deliberate attacks such as
  side channels ([Execution.md](Execution.md#instances)). Hardening later means enforcing what is
  already there, not redesigning it.
- **A stolen root key together with its PIN** ([Principals](#principals)).

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **The formal state machine** for identity events, and its checked counterexamples. This is the
  next design step.
- **Algorithms.** The signature scheme, the hash and the key-wrapping scheme. These are ADRs, and
  the code is written in-house to AGENTS.md R15.
- **Encodings.** The exact format of key events, acknowledgments and capability tokens.
- **Security-key profile.** Which authenticators are supported, how a root key signs an event
  (WebAuthn assertion or a raw CTAP signature), and how the recovery secret is derived (the CTAP
  `hmac-secret` extension or WebAuthn PRF). These depend on the hardware and are checked on each
  supported combination.
- **Finding your devices, and the session between them** — see *Networking* in
  [Vision.md](Vision.md#open-topics).
- **Time and lifetimes.** Token lifetimes, renewal intervals, the freshness bound, and how clocks are
  kept trustworthy.
- **The waiting period.** Its exact length (72 hours is the working figure), and whether some
  changes wait longer than others.
- **Undoing a thief's changes.** Changes a stolen device made and your devices had already merged,
  before it was suspended, can be undone from history. Whether recovery offers to roll back
  everything a device did after a chosen moment is deferred.
- **Agents during recovery.** What happens to agents' delegations when your identity is recovered.
- **More than one person.** Sharing with other people, accepting an invitation, recognizing a
  contact, withdrawing a grant across owners, global human-readable names, witnesses for key-event
  logs, isolation between owners, and payments.
