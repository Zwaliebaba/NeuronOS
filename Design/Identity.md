# Identity, capabilities and trust

**Status:** first design, agreed with the owner on 2026-12-06, and revised the same day after
walkthroughs 1 and 2 ([Walkthroughs.md](Walkthroughs.md)). It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design): a research prototype for one person across their
own devices. Anything that only matters once other people are involved is listed under *Deferred*
rather than designed here.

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
  first public key and a commitment (a hash) to its next key. The identifier is the hash of that
  event, so anyone can check that an identifier and a key belong together without asking anyone.
- **Every later change is an event in the identity's key-event log**: adding a device, removing a
  device, rotating a key. Each event is signed, carries the hash of the event before it, and so
  can't be rewritten or dropped without showing.
- **Pre-rotation.** Each event commits to the hash of the key that will sign the next one. Someone
  who steals the current key still can't rotate the owner out, because they don't hold the
  committed next key.
- **The log is an ordinary object**, synced across the owner's devices like any other. With one
  person there is nobody else to agree with, so no consensus and no ledger is involved.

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
  Each commits to its own next key (pre-rotation). If one is lost, the other removes it and adds a
  replacement. One can travel while the other stays somewhere safe. Root keys are used rarely: for
  recovery, for changes that shouldn't wait, and to undo what a thief did.
- **Each device** has its own key pair, generated inside its TPM or secure enclave. The key is never
  exported and can only be used while the device is unlocked. Under QEMU, a virtual TPM stands in.
  The person's log delegates to the device: "this key acts for me".
- **Agents and workloads** are principals that the person or a device delegates to, holding
  narrowed capabilities. Their keys may be short-lived.

### Device lifecycle

**Suspend fast, change slowly.** Devices can get stolen together — a laptop and a phone in one bag —
so no number of devices acting alone is allowed to take over your identity quickly. What a device
can do at once is only ever reversible:

| Event | Takes effect | Who signs it |
|---|---|---|
| **Suspend a device** (lost, stolen) | **At once** | **Any one** of your interactive devices. Suspension is reversible. |
| **Lift a suspension** | At once | A root key. |
| **Add a device** | At once | An interactive device together with a **root key**. |
| | After a **waiting period** | **Two** interactive devices, each confirmed by you on its own screen. |
| **Remove a device** (lost, stolen, retired) | At once | Any device together with a **root key**. |
| | After a **waiting period** | **Two** interactive devices, each confirmed by you on its own screen. |
| **Cancel a pending change** | At once | **Any** of your devices, **including a suspended one**, or a root key. |
| **Recover** (no device of yours left to use) | At once | A root key. |
| **Rotate a key** | At once | The key being rotated, revealing the key it committed to. |

- **A suspended device is cut off at once**: its capability tokens stop being renewed, it can't
  sign identity events, and the changes it makes are held for your review *(follows)*. Suspension is
  the urgent half of losing a device. It is what you do from the laptop the moment you notice the
  phone is gone, and it needs no security key.
- **The waiting period** is long enough for you to notice — 72 hours is the working figure, and the
  exact length is deferred. During it the change is shown as *pending* on every device, and any
  device may cancel it.
- **Cancelling is open to every device, even a suspended one** *(follows)*. A cancel can only stop a
  change, never make one, so it is safe to allow widely. That is what defeats the stolen bag: a
  thief holding your laptop and phone can suspend your server, but the server can still cancel the
  thief's pending removals and additions. Nothing permanent happens until you return with a root
  key, which lifts the server's suspension and removes the stolen devices at once.
- **Only a device you can confirm on co-signs.** A headless device, such as a server, never
  co-signs an identity event: it has no screen on which you could confirm, and a device that
  co-signed on request would let one compromised device act as two *(follows)*. A headless device
  can still cancel.
- **A headless device is paired by a code.** It shows a short pairing code on its console — the
  serial output, under QEMU — and you type that code into the interactive device approving it. The
  code proves that the machine asking to join is the one in front of you.
- **Carry one root security key when travelling**, and leave the other somewhere safe. With a
  laptop, a phone and a server, a stolen bag leaves you no interactive device, and only a root key
  lets a newly bought one join at once.

**Accepted limit:** removing a device stops *future* access. Every object it could read gets a new
key for versions written afterwards, and that key is never given to the removed device. Data the
device had already synced stays readable on it. No design can take back what a stolen device
already holds; hardware-backed keys and the device lock are what slow a thief down.

**Changes a suspended or removed device made, and that your other devices hadn't seen, are held for
your review.** If a removed device
comes back online — found again, or in a thief's hands — it may offer changes it signed before it
was removed. Your own offline edits and a thief's look the same, so they are neither merged nor
dropped: your devices hold them aside and show them to you to accept or discard.

### Concurrent identity events

Your devices can each append to your key-event log while apart, so the log is a history that may
branch, not a single chain. Each event names the latest events its signer had seen, and devices
merge branches when they meet. That makes the key-event log the one object whose consistency is
none of the three modes in [Objects.md](Objects.md#consistency): it has its own merge rule.

**A removal overrides.** When a device is removed, every event that device signed which the
removers had not yet seen is void. A device that is lost can therefore never undo its own removal,
or add a device of its own choosing, by racing the removal. Concurrent events that don't conflict —
two devices added on two branches, for example — simply merge.

**A cancel overrides the change it cancels**, whichever branch each was on *(follows)*. A pending
change becomes permanent only when its waiting period has passed on a branch that has not seen a
cancel for it.

## Recovery from total loss

If every device is gone — a fire at home while your bag is stolen — a surviving root key is enough
to get everything back:

1. **On a new device, a root key restores your identity.** The key-event log is fetched from the
   off-site backup ([Objects.md](Objects.md#off-site-backup)). It is signed and hash-linked, so a
   backup that was altered or cut short shows. The root key then adds the new device, and removes
   every lost one.
2. **The root key unlocks your recovery key.** Every object key is also wrapped for that recovery
   key ([Objects.md](Objects.md#encryption-and-keys)), so the new device can unwrap every object
   key in the backup.
3. **The new device restores your objects from the backup**, becomes a home device, and starts
   wrapping keys for itself.

What you lose is whatever never reached the backup.

## Capabilities

A capability names an object, the rights over it and its caveats: conditions such as an expiry, a
budget or a sensitivity limit. Delegation only ever **narrows**: a delegated capability can lose
rights or gain caveats, never the reverse.

| Right | How it is held | How it is checked | How it is revoked |
|---|---|---|---|
| **Read** an object | The object's decryption key, wrapped for each allowed principal | Without the key there is nothing to read | New versions get a new key that is not wrapped for the revoked holder |
| **Write** an object | A signed write capability | Every change is signed, and replicas reject a change whose signer holds no valid write capability | Removal from the key-event log, or expiry |
| **Invoke** a service or run a component | Across machines, a signed token naming issuer, holder, target, rights, caveats, expiry and the chain it was delegated through. On one machine, an unforgeable kernel handle. | The identity broker checks the chain and turns it into a local handle | Expiry without renewal, or switching off a *revoker* object in the chain |

Tokens are short-lived and renewed automatically by your devices. **Revoking a token means it stops
being renewed**, and the revoker is the kill switch for when waiting for expiry is too slow.

## Trust and threats

The first design defends against:

- **A lost or stolen device, including several stolen together.** Hardware-backed device keys, the
  device lock, immediate suspension by any one device, waiting periods that any device can cancel,
  and new keys for data written after removal.
- **Losing every device.** Two root security keys, an off-site backup and a recovery key bring back
  both your identity and your data ([Recovery from total loss](#recovery-from-total-loss)).
- **Untrusted storage, for the off-site backup only.** The backup's cloud storage holds only
  ciphertext named by hash, and a signed key-event log. It can lose your backup, withhold it or
  serve an old copy, but it cannot read it or change it without that showing
  ([Objects.md](Objects.md#off-site-backup)).
- **Untrusted compute** (edge or cloud machines that are not yours):
  - *Integrity:* every result carries a trust level ([Failure.md](Failure.md#trust-levels)), and a
    result can be checked by re-running it on a device of yours.
  - *Confidentiality:* every task has a sensitivity, which its objects inherit, and the placement
    scheduler never sends sensitive data to a machine you don't trust
    ([Workspace.md](Workspace.md#sensitivity)). Untrusted compute is assumed to see everything it
    is given, and it is **given content, never keys** ([Objects.md](Objects.md#encryption-and-keys)).

The first design does **not** defend against:

- **Untrusted storage, other than the backup.** Every machine that holds your objects for use is
  yours and trusted. There, encryption protects against a stolen device's disk and against
  eavesdropping on the network, not against your own storage.
- **Malicious apps and agents.** They are **trusted for now**. Capabilities, isolation, budgets
  and the audit trail all exist, so their *structure* is in place, but budgets are tracked and
  reported rather than enforced, and isolation is not hardened against deliberate attacks such as
  side channels. Hardening later means enforcing what is already there, not redesigning it.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Algorithms.** The signature scheme, the hash and the key-wrapping scheme. These are ADRs, and
  the code is written in-house to AGENTS.md R15.
- **Encodings.** The exact format of key events and capability tokens.
- **Finding your devices.** How your devices find and reach each other on the network: local
  discovery, and a relay on a device of yours that is reachable from anywhere.
- **Expiry and renewal.** Token lifetimes and renewal intervals.
- **The waiting period.** Its exact length (72 hours is the working figure), and whether some
  changes wait longer than others.
- **Undoing a thief's changes.** Changes a stolen device made and your devices had already merged,
  before it was suspended, can be undone from history. Whether recovery offers to roll back
  everything a device did after a chosen moment is deferred.
- **Agents during recovery.** What happens to agents' delegations when your identity is recovered.
- **More than one person.** Sharing with other people, global human-readable names, witnesses for
  key-event logs, and payments.
