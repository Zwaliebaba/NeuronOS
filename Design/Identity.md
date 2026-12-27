# Identity, capabilities and trust

**Status:** first design, agreed with the owner; last changed 2026-12-23, when the owner decided
what a touch of a security key is needed for. It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design): a research prototype for one person across their
own devices. Anything that only matters once other people are involved is listed under *Deferred*
rather than designed here.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## The model

Everything in NeuronCore is built from three primitives:

| Primitive | Means | Example |
|---|---|---|
| **Principal** | *who*: something that holds a key pair, or that a device of yours signs for | you, your laptop, an agent |
| **Object** | *what*: content-addressed, versioned data | a document, a key-event log, the workspace |
| **Capability** | *may*: a principal may do something to an object, under conditions | "the Research agent may append to this notebook until Friday" |

Running something means a principal running a component that holds capabilities over objects. The
runtime, the object store and the identity broker exist to enforce and move these three things,
and do nothing else.

## Identities are self-certifying

There is no central authority, and none is needed to create, check or change an identity.

- **An identity is the hash of its first event.** The *inception event* contains the identity's
  first public keys, and the commitment to its fallback key ([The fallback key](#the-fallback-key)).
  The identifier is the hash of that event, so anyone can check that an identifier and a key belong
  together without asking anyone.
- **Every later change is an event in the identity's key-event log**: adding a device, suspending
  one, removing one, replacing a root key. Each event is signed and names, by hash, the events its
  authority rests on, so it can't be rewritten or dropped without showing.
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
  If one is lost, the other removes it and adds a replacement. One can travel while the other
  stays somewhere safe. Root keys are used whenever the set of your devices changes, for recovery,
  and to undo what a thief did.
- **No root key commits to a successor.** A security key makes its keys inside itself and can't
  take one in, so a next key committed to in advance would sit in the same hardware and be lost or
  stolen with it. A root key is replaced by the other root key, and otherwise only by a switch
  ([The fallback key](#the-fallback-key)), which is the one commitment the identity makes in
  advance and is kept outside any hardware.
- **Every use of a root key needs its PIN** (FIDO2 user verification), except to give a sensitive
  approval, which is the next point. The security key's
  signature covers the hash of the **exact event** being authorized. A signature made
  for one event can't be replayed to authorize another, and a found or stolen security key is
  useless for changing your identity without its PIN, which the key itself locks after a few wrong
  attempts.
- **A sensitive approval needs a touch of a security key, and every other approval a click** *(owner,
  2026-12-23)*. Which approvals are sensitive is listed in
  [ADR-041](ADR/ADR-041-a-touch-for-sensitive-approvals.md). A touch of a root key without its PIN
  gives such an approval, together with a device of yours, and never counts for a key event *(owner,
  2026-12-23)*. Whoever has both your unlocked device and your key can therefore give one. An approval
  ends when the root key that gave it is removed *(owner, 2026-12-23)*.
- **Each device** has its own keys, generated inside its TPM or secure enclave, which NeuronCore
  reaches through its port ([Platform.md](Platform.md#the-platform-contract)): one that signs, and
  one that unwraps the object keys wrapped for the device
  ([Objects.md](Objects.md#encryption-and-keys)). Neither is ever exported, and each can only be
  used while the device is unlocked. What unlocks a device, and what a locked one still does, is
  designed in [ADR-144](ADR/ADR-144-unlocking-a-device.md) and not built. In the prototype software keys stand in; that tests the
  software path only, not physical custody. The person's log delegates to the device: "this key
  acts for me". A device is one installation of NeuronCore, under one account on one machine
  ([Platform.md](Platform.md#what-neuroncore-is-on-a-machine)).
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
| **Lift a suspension** | A root key. The event says what it accepts. | On each device as soon as it learns of it |
| **Add a device** | A root key. The event says what kind of device it is. | On each device as soon as it learns of it |
| **Remove a device** (lost, stolen, retired) | A root key. The event states a cut, and names an heir and where it starts. | On each device as soon as it learns of it |
| **Name an heir** (for a removed device that has no heir, or whose line of heirs ends at a removed device or in a circle) | A root key. The event names the heir and where it starts. | On each device as soon as it learns of it |
| **Replace a root key** | The other root key, which removes the old key and adds the new one | On each device as soon as it learns of it |
| **Switch** (root signatures can be forged, or the fallback key was copied) | The fallback key and a root key, together | See [The fallback key](#the-fallback-key) |
| **Lower the time floor** | A root key. The event states a time. | See [When a suspension bites](#when-a-suspension-bites) |
| **Recover** (no device of yours left to use) | A root key | See [Recovery from total loss](#recovery-from-total-loss) |

- **The event that adds a device says what kind of device it is** *(follows)*: its role — home,
  cache or node ([Objects.md](Objects.md#where-data-lives)) — whether it is interactive, and for a
  node whether it stands **on your premises or is rented**. These facts decide who is given keys
  and who may suspend, so they are root-signed entries in your key-event log. They are not kept in
  a merged description that any device, including a node cleared for almost nothing, could rewrite.
- **Every device chains what it signs.** Each item that leaves a lasting trace — a key event, a
  change, the first send of an intent — carries a number, counting upwards by one, and the hash of
  the **link** numbered one below it. A link is a hash over the device, the number, the link before
  it, the item's kind and the item's own hash ([ADR-043](ADR/ADR-043-the-canonical-encodings.md),
  [ADR-129](ADR/ADR-129-a-link-says-what-kind-of-item-it-is.md)). The identity broker makes the
  number durable before the item leaves the device. Each device keeps every other device's **signing
  chain** as far as it holds it without a gap: a number, a kind and two hashes per item, synced with
  your key-event log to every device, including one that does not hold the objects. Calls are not
  chained: a device that knows of a suspension refuses the suspended device's calls outright.
- **A chain can be checked without its items** *(follows)*. A device that passes a chain on may be
  the thief's. From the items' hashes alone a receiver works out each link, up to the one that was
  signed or that a cut names. Were the signature over the item's own hash, only a holder of the
  item could tell which one it follows, and a stolen device could show later work as standing below
  a cut.
- **A removal or a suspension states a cut, and a cut names a link.** The event that suspends or
  removes a device says "accept this device's work up to number *n*, the link with hash *h*": the
  end of that device's chain as the event's signer holds it without a gap. An item is at or below
  the cut only if the chain leads back to it from that link. A number alone would be written by the
  very device the cut is aimed at; with the link, a stolen device can sign nothing new below a
  cut, whatever number it writes. What happens above the cut is under
  [Held for review](#held-for-review).
- **Two links with one number are a fork, and a fork holds nothing by itself.** It is shown on that
  device as *forked*: its store was put back to an earlier state, or its key is in two places. A
  cut names one link, and what is not on the chain behind that link is above the cut. A device that
  holds two branches when it suspends names the one it held first; a root key may name the other.
  If a fork held work by itself, whoever held a device's key could set aside everything that device
  ever signed by signing a second item numbered 2.
- **A removal names an heir, and says where the heir starts.** For everything the removed device
  decided, and everything only it wrote, the removal names one device of yours that takes over
  ([Objects.md](Objects.md#the-deciding-device-is-fixed)). The **start** is the last link up to
  which the heir holds every item, and is never above the cut: the cut is what the removal's
  signer had seen, and the heir may hold less. If the heir can't be reached when you remove the
  device, the removal names none. The device's objects then stay frozen, and a later root-signed
  event names the heir and its start. There is still no failover: nothing changes hands until you
  remove the old device with a root key.
- **Removing a device twice is not a conflict.** You may remove a stolen device on the road and
  again at home, on devices that have not met. The lower cut applies, as for any two cuts. Where
  two events name different heirs, the one with the lower start stands, and of two equal starts the
  one whose event has the lower hash. What the other heir decided as heir is held for your review.
- **A headless device never suspends another.** A server or a node has no screen on which you could
  confirm, and a device that suspended on request would let anyone who compromised it switch off
  the rest.
- **The stolen bag.** A thief holding your laptop and phone can suspend your other devices, with
  any cut, and nothing more: they can't add a device, remove one, or lift a suspension. When you
  return with a root key you lift the suspensions, accepting everything those devices signed, and
  remove what was stolen.
- **Carry one root security key when travelling**, and leave the other somewhere safe. Without one
  you can't add a newly bought device, or give a sensitive approval, until you are back with the other.
- **Replace a lost security key at once.** With both gone, nothing can change your identity any more
  and no sensitive approval can be given
  ([ADR-041](ADR/ADR-041-a-touch-for-sensitive-approvals.md#without-a-key)).

### When a suspension bites

A suspension can't take effect on a device that hasn't heard of it yet. So "at once" means: **on
each device, from the moment that device learns of it** — it then refuses the suspended device's
calls and holds its work above the cut. What happens before that depends on the kind of authority:

- **A device's own work rests on membership, not on a clock.** A change or a call signed by a device
  is judged from your key-event log alone: is the signer, which the item names by the event that
  added it, a device of yours, and is the item on its signer's chain at or below any cut. A device's own authority does
  not expire, so a laptop that was offline for three weeks comes back with valid work.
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
  suspended device can therefore still make ordinary calls to a device that hasn't heard. The
  changes it signs itself are above the cut, and are held as soon as the news arrives. A change
  that another device signed while serving its call — a host, or a deciding device — is on that
  device's chain and is not held: the audit trail names the caller, and the change can be undone
  from history ([Deferred](#deferred)).

**Accepted limit:** two devices can keep each other fresh. Two stolen devices can vouch for each
other to a third, and two honest devices cut off together stay "fresh" while sharing the same old
view. Closing that takes more than one witness, and is deferred with the other questions of time.

Expiry and freshness are checked against the receiving device's clock, and both periods are long
compared with the clock skew between your devices.

**A device keeps a time floor**, and never takes the time to be earlier than it. The floor is the
later of two things: the latest time, signed by a device of yours, that it has accepted, and the
latest reading of its own clock that it has made durable. Setting a clock back therefore does not
bring an expired token back, whether or not anything was signed in between.

- **A signed time raises the floor only if it is no more than the freshness period ahead of the
  device's own clock.** Anything signed with a later time is refused and moves nothing: a call that
  carries it ends as *rejected*, and the device that signed it is shown as having a *wrong clock*.
  Without this bound, one device with a clock years ahead would end every delegation on every
  device that heard from it.
- **A time signed by a machine that is not yours never moves the floor.**
- **A root key can lower the floor.** An event in your key-event log states a time, and a device
  that learns of it sets its floor no later than that. It is the way back after a floor was raised
  by a clock that was wrong by less than the bound.

How time is kept trustworthy beyond that is deferred.

### Pairing a headless device

A headless device shows a short **pairing code** on its console, and you type that code into the
interactive device approving it. The code is **derived from the joining device's public key and this
pairing session**, so it proves that the machine asking to join is the one in front of you and can't
be reused for another key or another session. The approving device shows which key it is admitting.
A code expires after a few minutes and allows only a few attempts.

It takes three things typed. First the approving device shows a **number**, and you type it at the new
machine with that device's address: it says which pairing is meant, and is no secret. Then you type
the new machine's code at the approving device. Then the approving device shows a **second number**,
and you type that at the new machine. The code tells your device that the machine is the one in front
of you. The second number tells the machine that it joined you, and no one who answered in your
device's place: it takes no key events before it has that number
([ADR-076](ADR/ADR-076-the-owners-door.md), "Pairing by code").

### Held for review

**Work a suspended or removed device signed above its cut is held for your review.** If a removed
device comes back online — found again, or in a thief's hands — it may offer changes it signed
before it was removed. Your own offline edits and a thief's look the same, so they are neither
merged nor dropped: your devices hold them aside and show them to you to accept or discard.

- **Held is decided by the chain, not by who saw what.** A change is held when it is not on its
  signer's chain at or below the cut. Every device that has the same key-event log and the same
  chains holds the same changes, whichever of them it had already received (AGENTS.md R25).
- **In a merge object, a held change is kept and counts for nothing.** It stays in the history, so
  that the changes naming it still have what they follow, but it adds nothing to the value: what it
  inserted is not shown, what it removed is still there, what it added is not counted. Changes by
  your other devices that follow it are admitted as usual. Accepting the held change makes it
  count; discarding leaves it as it is. A change that merely *followed* a held one is unaffected,
  as an event that merely saw a void event is. Each CRDT type says what this means for it
  ([Objects.md](Objects.md#crdt-types)).
- **In an object decided by one device, what was put in order after a held write is held with it**,
  because there the later values were computed from the earlier ones.
- **Where two cuts exist, the lower applies** *(follows)*: of every suspension that still stands,
  and of the removal.
- **A lift says what it accepts.** Either everything the device signed while it was suspended, for
  a device that never left your hands, or its work up to a link at or above the suspension's cut;
  the safe answer, which is to accept nothing, is the one you get by not choosing. The device's
  work counts again under a working key whose certificate names the lift
  ([ADR-033](ADR/ADR-033-frontiers-in-layers.md)): that key was certified after the lift, and so
  was everything signed under it, so a working key copied while the device was away signs nothing
  that counts. What lies between stays held, to be accepted by a later root-key event or
  left.
- **Held does not wait for the working key.** A device that was taken over can sign a change that
  names a working key nobody certified, or one of its own that never signed that far. Such a change
  can't count, and above a cut it is held like any other, because being held gives it nothing. Only
  where a key certified after a lift could still make it count does it wait for that key
  ([ADR-050](ADR/ADR-050-what-the-broker-checks-and-signs.md#a-change-above-a-cut-is-held-whatever-working-key-it-names)).
- **Your decision is an event too** *(follows)*. Accepting held work raises the cut to a link you
  choose, and takes a root key, because it gives back authority that a suspension or a removal took
  away. Discarding needs no event: the work stays above the cut. For an object that has passed to
  an heir, accepting does not put an old decision back in its place: the heir decides it again
  ([Objects.md](Objects.md#the-deciding-device-is-fixed)).
- **What only takes authority away is never held.** Switching off a revoker, marking a task
  sensitive, withdrawing an approval and taking a machine out of a hosting set are in force from
  the moment a device learns of them, above a cut or not, for the reason a suspension is always
  accepted. Such a change applies wherever it stands in the order: it names what it withdraws, and
  applying it late or twice changes nothing. A thief can therefore withdraw approvals and mark
  tasks sensitive on your other devices, which costs you an afternoon and no data.

**Accepted limit:** removing a device stops *future* access. Every object it could read gets a new
key epoch for versions written afterwards ([Objects.md](Objects.md#encryption-and-keys)), and the
removed device is never given it. Every version in an epoch whose key the device was given stays
readable to whoever holds the device and can use its key: what it had already synced, and also
anything else in those epochs whose ciphertext they can get, since ciphertext is not secret. That
is why a cache device is to be wrapped only for what it keeps
([Objects.md](Objects.md#what-the-algorithms-must-give)). No design can take back what a stolen
device already holds; hardware-backed keys and the device lock are what slow a thief down.

### Concurrent identity events

Your devices can each append to your key-event log while apart, so the log is a history that may
branch, not a single chain. Devices merge branches when they meet. That makes the key-event log the
one object whose consistency is none of the modes in [Objects.md](Objects.md#consistency): it has
its own rules, and **every device that holds the same events derives the same result from them**
(AGENTS.md R21).

1. **Authority comes from what an event rests on.** Each event names, by hash, the few events its
   authority rests on: the one that made its signing key a root key, the additions of the devices
   it names, and for a switch the event that committed to the fallback key. A suspension rests on
   the additions of the device that signs it and of the device it suspends. Who was a member, and
   with which rights, is worked out from those events and what they rest on, and from nothing
   else. An event is not judged until what it rests on is held.
2. **An event counts** if its signers had the authority to sign it, according to what it rests on,
   and it hasn't been voided.
3. **A removal voids what it does not name.** Beside what it rests on, an event signed by a root
   key names the other events its signer had seen. That reaches no further: having seen an event
   is not having seen what that event had seen. A name of an event that is not held is not there.
   When a root key is removed, every key event it signed that the removal does not name is void.
   When a device is removed, every suspension it signed is void, except those the removal says
   it keeps. An honest event that a key signed while apart, and that its removal does not name,
   is void with the rest and is signed again. **A cut never holds a key event**: a suspension
   takes nothing from the suspended device's own key events, and only a removal voids them. A
   device is removed with a removal, and never by leaving its addition unnamed.
4. **Void spreads to what depends on it.** An event whose authority came from a void event is void
   too: a device added by a void event, and everything that device signed. An event that merely
   *names* a void event is unaffected. A switch is the exception: its authority is the fallback
   key's, and it is void only with the event that committed to that key (rule 7).
5. **A lift ends only the suspensions it reaches.** A suspension carries its signer's count of
   what it has signed, and a lift says, for each device, up to which count it reaches. A
   suspension signed on another branch, after the ones the root key had seen when it lifted,
   still stands.
6. **The two root keys can conflict.** If they sign contradictory events concurrently — each
   removing the other, say — **both events are void, and your identity is shown as *contested***.
   Nothing that needs root authority proceeds while it is contested; ordinary work on your devices
   carries on. Two equal keys mean the protocol cannot decide between them, and that is the accepted
   cost of choosing them. It only arises if someone else has a root key and its PIN. That includes a
   root key that was removed long ago: whoever holds it can sign a removal of the other key that
   rests on an old past, and the log cannot tell that from two keys signing while apart
   ([ADR-032](ADR/ADR-032-the-rules-for-authority-and-commitment.md), finding 1). So a
   removed security key is destroyed, not put away. While your identity is contested, nothing that
   rests on root authority counts unless both contradictory events name it, with one
   exception: a removal of a device or of a root key stays in force for what it voids, so that
   contesting your identity brings nothing back. Such a removal names no heir and changes no root
   key while it is only kept. The switch to the fallback key ends the contest and what was only
   kept, and you then remove again what is to stay removed. Two removals of one device are not
   contradictory ([Device lifecycle](#device-lifecycle)). Of two replacements of one root key the
   one with the lower hash stands, whatever either names, and the other stays in the log, so that
   every device works out which one stands from the same events
   ([ADR-151](ADR/ADR-151-one-answer-for-the-replacements-of-a-root-key.md)).
7. **A switch voids what it does not name** *(with [The fallback key](#the-fallback-key))*.
   Every event that rests on root authority, that the switch does not name and that does not rest
   on the switch, is void, as in rule 3, and void spreads as in rule 4. Naming a switch is not
   being after it, since anyone who has seen a switch can name it: only resting on it is. Two
   switches of which neither names the other or rests on it are contradictory, as in rule 6.
   **Nothing but a switch voids a switch**
   ([ADR-149](ADR/ADR-149-a-switch-stands-on-the-fallback-key.md)). Whether the root key that
   signed it was one is judged once, in the events the switch rests on. What a root key signs
   later, or says it signed earlier, takes nothing from it: not a replacement that voids the
   event which made the signing key a root key, and not a contest of that event. So a switch
   ends a contest whichever of your root keys signs it, and a key that a switch ended can't
   contest your identity again.
8. **No flood blocks the event that ends it**
   ([ADR-033](ADR/ADR-033-frontiers-in-layers.md)). Key events are judged in four layers, each
   with its own ceiling: the inception and the switches; the replacements of root keys;
   everything else a root key signs; the suspensions. A layer that is over its ceiling is not
   judged, and the layers above it are, so the removal of a device is judged whatever that device
   has signed, the replacement of a root key whatever that key has signed, and the switch
   whatever either root key has signed. One device has at most 64 suspensions in force. What is
   void for good can be dropped, and every device that drops it ends with the same events.

These rules are written as functions that keep no state (`Rules`,
[ADR-032](ADR/ADR-032-the-rules-for-authority-and-commitment.md)): who counts, what is void, who is
a member, where a cut and an heir's start are, what is admitted and what is held are each computed
from a log and a store, with no clock and no I/O. A harness runs those same functions against every
ordering of adds, suspensions, lifts and removals across partitioned devices, up to a stated bound.

## The fallback key

**The inception event commits to a fallback key** *(owner's decision, 2026-12-19)*. How the key is
used, which is the rest of this section, was accepted by the owner on 2026-12-22. It adds a rule to
the ones that are written as code ([Concurrent identity events](#concurrent-identity-events), rule
7).

**Why.** A root key lives in a security key, which signs with elliptic curves and with nothing
else ([Deferred](#deferred)). Its public key is in your key-event log, and the log is shown to any
machine that has to check a capability of yours ([Execution.md](Execution.md#egress)). A large
enough quantum computer works a private key out from its public key. From the day one exists,
whoever has it can sign as your root key — add a device, replace the other root key — and nothing
in the log tells those events from yours. Your identifier is the hash of the inception event, so a
remedy that is not in that event from the start can never be added to it.

- **The inception event holds the hash of the fallback key's public key, and not the key.** Until
  the key is used, nothing in the log gives a quantum computer anything to work from.
- **The fallback key signs with a scheme that rests on a hash function alone.** It is meant to be
  used once (below), but two root keys apart can each sign a contradictory switch, so the scheme
  survives signing twice. It is SLH-DSA-SHA2-128s, on SHA-256
  ([ADR-031](ADR/ADR-031-the-fallback-keys-signature.md)).
- **It is made in software when the identity is, written down, and kept by no device.** It belongs
  where the second root security key is: somewhere safe. It has no PIN.
- **Alone it authorizes nothing.** It signs one kind of event, the **switch**, and a switch counts
  only if a root key has signed it too: a key that was a root key in the events the switch rests
  on. A found copy of the fallback key is useless without a root security key and its PIN. A
  quantum computer that can forge a root key's signature still does not have the fallback key.
- **A switch names the root keys from then on, and a new commitment.** The root keys may be new
  ones, of a scheme that holds, or the same as before. The fallback key that signed the switch is
  spent.
- **A switch voids what it had not seen.** Every event that rests on root authority and is not in
  the past the switch names is void, as after a removal, and void spreads as it does there. This is
  how forged root events are undone: you sign the switch from the last state of your log that you
  know to be yours.
- **It is a way back, not a shield** *(follows)*. Until you switch, a forged root event counts, and
  a device added by one is handed keys. The switch gives the identity back. What was read in
  between stays read.

**Accepted limits:**

- **The fallback key together with any security key that was ever a root key of yours, and its
  PIN, can switch** — from a past in which that security key still counted. A removed root key is
  therefore harmless only while the fallback key is safe. Two such switches, the thief's and
  yours, leave the identity *contested*. The same holds for every key that a replacement of yours
  ever named, also one that never came to count
  ([ADR-149](ADR/ADR-149-a-switch-stands-on-the-fallback-key.md)). Destroy such a security key.
  Whoever had a root key of yours in hand can have named a key of their own, and replacing the
  root key does not end that: only a switch does.
- **A fallback key that is lost can't be replaced.** Only a switch changes the commitment, and a
  switch needs the key. The identity carries on without one. If a root key could set a new
  commitment by itself, so could whoever had forged that root key.
- **A fallback key that may have been copied is spent on purpose**: you switch, naming the same
  root keys and a new commitment.

**The alternative that was not chosen** is a fallback key that switches alone. It is simpler, and
it would also bring an identity back after both root security keys are lost. But the key has no
PIN and is written down, so whoever found it would own the identity.

## Keys, signatures and algorithms

The algorithms themselves are ADRs ([Deferred](#deferred)). What is decided here is what every
format has to allow, so that an algorithm can be replaced without replacing your identity
*(owner's decision, 2026-12-19)*.

- **Every key and every signature says which algorithm it is.** No format takes one for granted,
  and none fixes the size of a key or of a signature: each is an algorithm, a length and the bytes.
  An algorithm a device does not know is *unsupported version*
  ([Failure.md](Failure.md#outcomes)), and never a guess (AGENTS.md R28).
- **Ceilings are set for the largest algorithm that may come, not for today's** *(follows)*. A size
  that came from another machine is checked against a ceiling before anything is allocated for it
  (AGENTS.md R16). An elliptic-curve signature has 64 bytes. The schemes believed to hold against a
  quantum computer have signatures from about 2.5 KiB up to tens of kibibytes, and some have public
  keys of 1 to 2.5 KiB. A ceiling that fits only today's would have to be raised on every device
  before the first such key could be added.
- **A principal can have more than one key for one purpose, and the event that names them says
  what a signature needs** *(follows)*: any one of them, as with your two root keys, or all of them
  together, which is how two schemes are used side by side so that forging takes breaking both.
- **Which algorithms count is in your key-event log, and is never negotiated** *(follows)*. A
  root-signed event states the algorithms your devices accept. Two machines never agree between
  themselves on something weaker than the log says (AGENTS.md R25), and an event that withdraws an
  algorithm only takes authority away.
- **Key hardware does not move with the rest.** A security key and a TPM sign and unwrap only with
  what they were built for. That is why the root keys get a [fallback key](#the-fallback-key). A
  device's two hardware keys can each be given a second key in software beside them, sealed by the
  hardware: one for unwrapping ([Objects.md](Objects.md#what-the-algorithms-must-give)), and one
  that a working key's certificate then needs as well as the hardware key's signature.

### What a signature covers

This section was accepted by the owner on 2026-12-22. It shapes the format of every
change, and the rules that admit one, so it was settled before those are written as code.

- **A signature is made over one link of a signing chain, and covers every item behind that link
  that was made under the same working key.** Each item names the hash of the link before it
  ([Device lifecycle](#device-lifecycle)) and the working-key certificate it was made under, so
  one signature on a later link vouches for all of them. A device signs the last item of what it
  sends together, and does not have to sign each.
- **An item is signed when a device holds it with a signature that covers it.** Sync sends the two
  together, as it sends a change with what its manifest needs
  ([Objects.md](Objects.md#durability)). A device keeps the latest signature it holds for each
  working key of each device.
- **Why:** a merge object's history is a great many small changes
  ([Objects.md](Objects.md#crdt-types)). At 64 bytes, a signature for each is nothing. At several
  kibibytes, the signatures would outweigh the changes many times over.
- **Nothing else changes** *(follows)*. A cut still names a link, a fork is still two links with
  one number, and a stolen working key signs what it could sign before, no more.
- **A key event carries a signature of its own.** A suspension has to be accepted alone, by a
  device that holds nothing else of the suspended device's chain
  ([When a suspension bites](#when-a-suspension-bites)).
- **A call is still signed, one by one** ([Capabilities](#capabilities)). The alternative was to
  let the session vouch for a call, which is smaller. Signing each call keeps the check of a
  capability apart from the session, and the session is the newest cryptography in the design and
  is written here (AGENTS.md R15): a fault in it then does not let a call be forged. A call leaves
  no lasting trace, so forging one means breaking its working key while that key is still in use.
  A working key can therefore sign with a small scheme of today's for as long as the session it
  travels in holds against a quantum computer ([Vision.md](Vision.md#open-topics)).

## Recovery from total loss

If every device is gone — a fire at home while your bag is stolen — a surviving root key is enough
to get everything back, **provided the backup can be shown to be current**:

1. **On a new device, a root key restores your identity.** The key-event log is fetched from the
   off-site backup ([Objects.md](Objects.md#off-site-backup)). Its signatures and hash links show
   whether it was altered, but **not whether it is the latest**: a storage node could serve an old,
   authentic copy. So the backup's signed manifest is compared with the **independent checkpoint**,
   kept on a second storage node.
2. **If the backup is verified as current up to the checkpoint**, the root key adds the new device,
   removes every lost one — naming the new device as their heir — and unlocks the private half of
   your **recovery key**. Every object key is also wrapped for that recovery key
   ([Objects.md](Objects.md#encryption-and-keys)), so the new device can read every object in the
   backup, and it becomes a home device.
3. **If the backup is older than the checkpoint, incomplete, or its freshness can't be established**
   — because the checkpoint can't be reached — you get a **read-only recovery**. You can read
   everything the backup holds, and you are shown how old it is. But nothing resumes until you
   explicitly decide to continue from it: no sync, no adding devices beyond the recovering one, no
   capability tokens, no external effects. An old backup can describe devices or a root
   key you have since removed, and acting on it automatically would bring them back.

What you lose is whatever never reached the backup. You need to have, without any device, what you
once wrote down *(owner's decision, 2026-12-24)*: **one number for your identity**, 25 characters,
and for each of the two storage nodes **its address and a number**, 20 characters. The numbers are
no secret and let nobody in. They show that what answers is your node, and that the identity it
holds is yours ([ADR-131](ADR/ADR-131-introducing-a-storage-node.md)).

### A disclosed recovery key

Losing a root key and having your recovery key disclosed are different events, with different
remedies:

- **A lost root key** is removed by the other one, and a replacement is added. The recovery key is
  re-locked for the replacement.
- **A recovery key that may have been disclosed** — because a root key and its PIN were both stolen,
  say — is **rotated**: a new recovery key, and a new key epoch for every object, so new versions
  are wrapped only for the new one. Backups taken before the rotation stay readable to whoever has
  the old recovery key, which is the accepted limit.

## Capabilities

A capability names an object, the rights over it and its caveats: conditions such as an expiry, a
budget or a sensitivity limit. Delegation only ever **narrows**: a delegated capability can lose
rights or gain caveats, never the reverse.

| Right | How it is held | How it is checked | How it is revoked |
|---|---|---|---|
| **Read** an object | For a device, the object's key for an epoch, wrapped for that device. An agent or an active object has no key: it reads through a handle, on a machine that holds the wrapped key. | Without the key there is nothing to read | For a device, a new epoch whose key is not wrapped for it. For an agent or an active object, expiry or a revoker. |
| **Write** an object | For a device, membership in your key-event log. For an agent or an active object, a signed delegation that expires. | Every change is signed, is a link on its signer's chain, and names its signer by the event that added it. Replicas admit it if the signer is a device of yours and the change is on the chain at or below any cut. | A suspension or a removal, by its cut. For a delegation, also expiry or a revoker. |
| **Invoke** a service or run a component | Across machines, a signed token naming issuer, holder, target, rights, caveats, expiry and the chain it was delegated through. On one machine, a handle: an entry in a table the runtime keeps for one instance, reachable only over the one channel that instance was handed ([Platform.md](Platform.md#what-neuroncore-is-on-a-machine)). | The identity broker checks the chain, and the runtime turns it into a local handle | Expiry without renewal, suspension of the holder, or switching off a *revoker* object in the chain |

**A token is bound to its holder.** It names the holder — a device, or an agent or active object
that a device signs for — and every call that presents it is signed by that device's working key,
covering the target machine, the operation and the request. A token copied from one call can't be
replayed elsewhere, against another target or for another operation.

**A local handle is exactly as wide as the token it came from.** The runtime gives it the token's
rights, caveats and expiry as the broker checked them, tied to the broker's current view of your
identity. It dies when the token expires, when the holder is suspended or removed, and when the
broker or the runtime restarts.

**A call names its token by hash, and the token travels beside it only when the receiver may not have
it.** The formats of key events, certificates, tokens and calls are
[ADR-043](ADR/ADR-043-the-canonical-encodings.md).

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
- **A quantum computer, later on, for what is stored and for the identity itself.** Every wrap of an
  object's key is to hold against one ([Objects.md](Objects.md#what-the-algorithms-must-give)), and
  the fallback key gives the identity back after root signatures have been forged ([The fallback
  key](#the-fallback-key)). What it reads or forges before you switch is not defended against.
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

- **Algorithms.** The signature schemes, the hash and the key-wrapping scheme. These are ADRs, and
  the code is written in-house to AGENTS.md R15. The choice is not free: a security key and a TPM
  each sign only with the schemes, and over the formats, that they were built for. What every
  choice has to fit is under [Keys, signatures and algorithms](#keys-signatures-and-algorithms).
  A working key signs with Ed25519, and so does a software key that stands in for a device's
  hardware key ([ADR-030](ADR/ADR-030-ed25519.md)). The fallback key signs with SLH-DSA
  ([ADR-031](ADR/ADR-031-the-fallback-keys-signature.md)). A TPM's ECDSA on P-256 is checked, and
  how a hardware key's output is written is fixed ([ADR-102](ADR/ADR-102-checking-ecdsa-on-p-256.md),
  [ADR-103](ADR/ADR-103-how-a-p-256-key-and-signature-are-written.md)). So is what a security
  key's signature carries ([ADR-104](ADR/ADR-104-what-a-security-key-signs.md)), which no real key
  has signed yet. Still open there: the list of algorithms the first key-event log accepts.
- **Working keys.** How long one lives, and what a device does with the old one. Unlocking a device
  is no reason for a new one ([ADR-144](ADR/ADR-144-unlocking-a-device.md)).
- **Leaving a contested identity without the fallback key.** The switch ends a contest ([Concurrent
  identity events](#concurrent-identity-events), rule 6). Without that key a contested identity
  stays contested. Which pairs of events count as contradictory is in
  [ADR-032](ADR/ADR-032-the-rules-for-authority-and-commitment.md).
- **Security-key profile.** Which authenticators are supported, which name its keys are made for,
  and how the recovery secret is derived (the CTAP `hmac-secret` extension or WebAuthn PRF). That it
  comes from the security key, and not from a code on paper, is decided *(owner, 2026-12-23)*. So is
  that the port asks through Windows's WebAuthn *(owner, 2026-12-24;
  [ADR-145](ADR/ADR-145-reaching-a-security-key-through-windows.md))*. The rest depends on the
  hardware and is checked on each supported combination. Two things to hold to when it is taken up.
  The recovery secret must be the one a security key gives only after its PIN: `hmac-secret` has a
  second one that it gives without, and with that one a found security key and a copy of the backup
  would be enough to read everything. And a security key has no display: it signs the event that the
  device it is plugged into shows you, which rests on that device's platform being honest
  ([Platform.md](Platform.md#what-is-trusted)).
- **Finding your devices** — see *Networking* in [Vision.md](Vision.md#open-topics). The session between
  them is [ADR-052](ADR/ADR-052-datagrams-and-the-session.md) and
  [ADR-074](ADR/ADR-074-who-is-at-each-end-of-a-session.md).
- **Machines that are not in your key-event log.** A storage node knows you by
  [ADR-082](ADR/ADR-082-the-storage-node-and-who-may-use-it.md). Untrusted compute and a mock learn only
  your device's keys and check no capability
  ([ADR-093](ADR/ADR-093-machines-that-are-not-yours.md)). An account with a real provider is open.
- **Time and lifetimes.** Token lifetimes and renewal intervals, how clocks are kept trustworthy,
  and a freshness rule that holds against two devices vouching for each other. The freshness period
  is one day, and a device makes its clock's reading durable at most a minute behind
  ([ADR-050](ADR/ADR-050-what-the-broker-checks-and-signs.md)).
- **Undoing a thief's changes.** Changes a stolen device made and your devices had already merged,
  before it was suspended, can be undone from history. Whether recovery offers to roll back
  everything a device did after a chosen moment is deferred.
- **Agents during recovery.** A delegation ends with the device that gave it, so after a recovery no agent works until
  you delegate to it again ([ADR-090](ADR/ADR-090-agents-and-what-stops-them.md)). Whether the new device should offer that is deferred.
- **More than one person.** Sharing with other people, accepting an invitation, recognizing a
  contact, withdrawing a grant across owners, global human-readable names, witnesses for key-event
  logs, isolation between owners, and payments.
