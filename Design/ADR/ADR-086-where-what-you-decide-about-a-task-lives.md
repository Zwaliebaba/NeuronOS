# ADR-086 — Where what you decide about a task lives

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P27). Two points are open with the owner and are built as [ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)
recommends: [whether a touch without the PIN is enough, and whether an approval ends when its key is
removed](#two-checks-that-are-open).

## Context

[Workspace.md](../Workspace.md#tasks-not-apps) gives every task a deciding device, which decides a small part of the
task in order: its sensitivity, what may leave your devices, and which machines host its active objects. It does not
say in what form. Three things have to come out right:

- **A new task is sensitive**, and a device that has heard nothing takes it to be so.
- **Marking a task sensitive only takes authority away**, so it is never held for review, and it should work in
  whatever order a device hears of it.
- **ADR-041 asks a root key's signature** for marking a task not sensitive and for letting a node host an active object
  of a sensitive task. A renewed hosting decision has to name the approval it rests on, and must stop when that approval
  ends or is withdrawn.

The first question was whether this needs a new rule for ordering decisions, in the task's own log. It does not.

## Decision

### Approvals and what takes them back

**What you decide is kept as two kinds of signed record, and none of them is in an order.** They are stored, synced and
judged beside tokens and hosting decisions, as *credentials*.

- **An approval** (`Encoding/Approval.h`, hash kind 28) names the task and the root key that gave it. It says one of two
  things: a node may host these objects until a date, or the task is not sensitive. It carries two signatures over the
  same hash: the root key's, and that of the device that decides the task.
- **A withdrawal** (hash kind 29) names what it ends, approvals and hosting decisions, by their hashes and for good.

**A task is sensitive unless an approval that counts says otherwise.** So the default is the safe one. To mark a task
sensitive is to withdraw every approval that marked it not sensitive. To mark it not sensitive again is a new approval
with a hash of its own, which the old withdrawal does not name.

**That is why nothing has to be ordered.** An approval counts if it is held and no withdrawal of it is held. The same
approvals and withdrawals give the same answer in every order of arrival, a withdrawal that comes first included. Two
devices that act on different views differ only in what one has not heard yet, and what it has not heard is ended by the
approval's date if by nothing else.

| | Who signs | Ends |
|---|---|---|
| Host these objects on this node | a root key and the deciding device | on its date, at most 90 days on, or when withdrawn |
| The task is not sensitive | a root key and the deciding device | when withdrawn |
| Withdrawal | any home or cache device ever added, whatever its standing now | never |

**A withdrawal is taken from every home or cache device your log ever added**, also one that is suspended or removed. It
only takes away, as a suspension does, and a device you just lost may have been the one that withdrew. A node's is
refused. [Workspace.md](../Workspace.md#sensitivity) said that the deciding device decides a task's sensitivity. That
now holds for marking it not sensitive. Marking it sensitive needs no deciding device, works offline, and protects on
each device from the moment that device hears of it.

**A withdrawal always finds room.** The broker holds a limited number of credentials. It keeps 1,024 places and 8 MiB of
them for withdrawals alone, so approvals and tokens can't fill the place of what ends them.

### One task, one sensitivity

**An object's task is the one its creation names, for good.** The creation's hash is the object's name, so no device can
be told another. The sensitivity of an object is that task's. The list of objects in a task's body
([ADR-087](ADR-087-the-workspace-as-merge-objects.md)) is there to be shown and decides nothing. An object whose
creation names no task belongs to none, and no node may host it.

### What the broker checks of a hosting decision

`Authority::CheckHosting` is the one check. It is made before a decision is signed here, when one is used, and when one
comes from another device.

| Host | Passes when |
|---|---|
| Home or cache device | the decision names no approval |
| Node on your premises | the task is marked not sensitive, or the approval it names covers the task, the host, the object and the whole time |
| Rented node | the approval it names marks the task not sensitive. No approval lets a rented node host anything of a sensitive task |

**The approvals are looked at for what is done now, and never to judge a change.** Whether a change counts must come out
the same on every device from the key log alone ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)), and approvals
are not in that log. So a write by a node whose approval has ended is still admitted as an entry of its chain. What the
node loses is its hosting: it is handed no key, no call and no new version. A deciding device that was taken over could
sign a decision without an approval and have a node's writes counted. It could make the same writes itself.

**A withdrawn hosting decision ends its renewals too.** Each renewal names the decision you made, and to withdraw that
one ends every later one, also one that whoever withdrew it had not heard of.

### Two checks that are open

**The owner has not confirmed either answer.** They are built so that the work can go on while nothing real is stored.
Both stand in one function each in `BrokerCore/ApprovalRules.h`. Another answer changes that function and its tests.

| Open | Built as recommended | Function |
|---|---|---|
| Is a touch without the PIN enough for a sensitive approval? | Yes | `IsEnoughToApprove` |
| Does an approval end when the root key that gave it is removed? | Yes. It ends for a replaced key too, and while the identity is contested no approval counts | `IsApproverInForce` |

**A security key's signature is taken with a touch, and says itself whether the PIN was given**
([ADR-104](ADR-104-what-a-security-key-signs.md)). One made without a touch is refused. A key event goes on needing both.
**Until security keys are here (P36) a software root key signs**, in tests only, and `IsEnoughToApprove` has a case of
its own for it. Without a root key's signature an approval is refused, whoever asks, and no click stands in for one.

An approval names the root key that gave it, inside the bytes that are signed. Otherwise somebody who removed one
signature and added another could make an approval outlive its key.

### What is kept, and by whom

- Approvals and withdrawals are kinds 4 and 5 in a credentials record ([ADR-043](ADR-043-the-canonical-encodings.md)) and
  in what object stores show each other ([ADR-062](ADR-062-what-object-stores-say-to-each-other.md)).
- A node is sent every approval and withdrawal, as it is sent every hosting decision
  ([ADR-118](ADR-118-what-a-node-is-sent-by-sync.md)), so that it can judge its own. It learns names of objects and tasks
  from them, and no content.
- They are never dropped. A decision that ended is kept as well: it says why something stopped.

## What this forecloses

- **A device that has not heard of a withdrawal goes on taking the old approval** until its date. That is why the approval
  to host has one. Marking a task not sensitive has none, since what it released is out already.
- **When the deciding device is removed, its approvals end.** The device that takes its place needs a new touch for each,
  and lets nodes host anew. The other way, taking over approvals of a device that was perhaps stolen, was not chosen.
- **Hosting is approved for a list of objects and withdrawn as a whole.** To take one object of ten from a node ends the
  approval for all ten, and the answer says which stopped.
- **A home device of yours that was taken over can end any approval**, over and over. That stops work and lets nothing
  out. Its flood of withdrawals is bounded by what the broker holds, and it can fill the room kept for them.
- **Budgets, export decisions and the effects journal are not here** (P28). Those do need an order, because two devices
  must not both spend the same money.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, through the stand-in test framework.

- `BrokerCoreTests`, `ApprovalTests`: every order of arrival of an approval, its withdrawal, a second approval and a
  hosting decision gives the task one sensitivity, right after each step. A rented node is refused a sensitive task when
  this device signs, when it judges another's decision and when the runtime asks. A decision is refused after its approval's date,
  after a withdrawal, and once the key is removed.
- `BrokerCoreTests`, `ApproverSignatureTests`: which signature approves. The security key's were made by the test; no real
  key has signed an approval.
- `EncodingTests` and `EncodingFuzz`: samples of each record from the second writer, and a reader's entry for each.
