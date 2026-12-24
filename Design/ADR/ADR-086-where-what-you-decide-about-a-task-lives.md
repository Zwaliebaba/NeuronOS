# ADR-086 — Where what you decide about a task lives

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P27). Two points in it are the owner's own, decided the same day: [a touch without the PIN is enough, and an
approval ends when its key is removed](#two-checks-that-the-owner-decided).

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
- **A withdrawal** (hash kind 29) says what it is about: a task, which is sensitive, or an object on a host, which it
  hosts no more. It bears no date and no number. It ends everything about that matter that does not name it.

**A task is sensitive unless an approval that counts says otherwise.** So the default is the safe one. To mark a task
sensitive is to withdraw every approval that marked it not sensitive, **also those this device has not heard of**. To mark
it not sensitive again is a new approval, which names the withdrawal and so says that it was given after it.

**The order is what each side knew, and never a date.** An approval lists the withdrawals about its matter that the
deciding device held when it was drafted, in the list `after`. Only who held a withdrawal can name it, because its name
is the hash of bytes that hold 32 random ones. So:

- what names a withdrawal was given in knowledge of it, and stands;
- everything else was given before it, or by a device that had not heard of it. Which of the two can't be known, and
  then the task is sensitive.

**A withdrawal ends what was given unless one of these holds:**

1. **What was given names it**, or names one that replaces it. A device's new withdrawal about a matter names those of its
   own that it holds, and stands for them from then on. What is given later names only the ones that still stand.
2. **What was given names the removal of the device that withdrew**, and the log holds that removal. A device that was
   removed may have signed withdrawals that nobody has seen. They end nothing that was given since.

There is no third. An earlier form of this rule let an approval stand that was dated more than a day after the withdrawal,
and made a withdrawal wait that was dated ahead. A review showed both to fail with a clock that is wrong: a device that
started with an old clock set its own later withdrawals aside, and an approval dated ahead by its device came back days
after it was withdrawn. A form after that numbered a device's withdrawals. Whoever held a copy of the device's key could
then sign the highest number, have it named, and hide every withdrawal the device made afterwards. So a withdrawal now
holds nothing that can be compared, with a clock or with another withdrawal.

**Two withdrawals of one device that did not know of each other both stand**, and both have to be named. It makes no
difference whether a copied key, a store that was put back or a start with lost state parted them. A device replaces at
most 32 of its own at a time.

The same holds for a hosting decision and what is about its object and host. A renewal is judged by the decision you made,
which it names and which has to be there: a renewal says nothing about what you knew or wanted since.

**That is why nothing has to be ordered.** The same approvals and withdrawals give the same answer in every order of
arrival, a withdrawal that comes first included, whatever any clock said, and after a start. A book holds, for each
device and matter, the withdrawals that no other held one replaces, and the names of those that were replaced, so that
one which arrives late does not stand again. A device that holds an earlier withdrawal and not yet the one that replaced
it takes the task to be sensitive until that one arrives: the object stores keep every withdrawal and hand it on.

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

**What you withdraw has a room of its own, and a full room ends everything.** The broker holds a limited number of
credentials, and **each device has its own room**: 16,384 tokens, decisions and approvals that it signed, with 16 MiB. What
finds none is set aside and nobody waits for it. Beside that each device has a room for withdrawals: 16,384 and 8 MiB for good,
with those that were replaced, since object stores keep every one. So neither approvals and tokens nor another device
that was taken over can fill the place that this device's withdrawals need. None is made about a task or an object that
is not there. **Once a device's room is full, everything that does not name that device's removal is ended, about any
matter.** Its next withdrawal would find no room, and the book can't know what that one is about. Whether a room is full
follows from what the stores keep, so it is the same on every device that holds them, in any order, and after a start.
The device itself then answers *no room* and not *done*, and the way out is to remove it and add it anew. What gives needs
room too: without it, an approval or a decision is refused with 203 and not kept.

**An approval that was signed is taken for a day.** Whoever has it signed could say that the touch failed and keep it back.
Handed in later than a day, it is refused. The rule does not rest on that: a withdrawal that the approval does not name
ends it whenever it is handed in.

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

### Two checks that the owner decided

Both were decided on 2026-12-23 ([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)), after they were built this way. Each
stands in one function in `BrokerCore/ApprovalRules.h`. That an approval ends for a replaced key too follows from the
second. That none counts while the identity is contested was chosen here.

| Question | Answer | Function |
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
- **A withdrawal ends whatever was given without knowledge of it, however long ago it was made.** If the laptop marked a
  task sensitive without a network and comes back after a month, a touch that you gave at your desk in between has to
  be given again. The other choice was to believe the clocks, and then a wrong clock fails to take back.
- **What names a device's removal passes over everything that device withdrew**, also what it withdrew honestly before it
  was removed and the deciding device had not yet seen. Otherwise a removed device could block for ever. After removing a
  device, withdraw again what it may have withdrawn.
- **A deciding device that was taken over, and that also prepares the removal of another device, can name that removal
  beforehand** in an approval you touch for: a key event holds nothing random. Once you do remove the other device, its
  earlier withdrawals do not end that approval. Such a deciding device already holds what the approval would release.
- **A store put back to an older state brings an approval back** on that device, until a round of sync with one that holds
  the withdrawal. If no other had it yet, the withdrawal is lost, although it was answered as done. What the device
  withdraws after that counts in full: it stands beside what it forgot.
- **A copy of a device's key can stop approvals for one matter, or for all.** With more than 128 withdrawals that stand
  about one matter, nothing more is given about it, and with a full room nothing counts at all. Both answer 203, both let
  nothing out, and both end when the device is removed.
- **A request to host that never arrived before the stop is carried out when it arrives**, if it is under a day old. No
  clock says which of the two was first, and the broker can't tell the late request from a new click. One that was
  carried out before the stop stays ended when it is asked again.
- **Nothing leaves a device's room yet.** Ended decisions and old renewals stay in it. After years of renewing, a device
  can fill its own room, and then it can neither give nor renew until it is removed and added anew. That is safe, but it
  will look like a fault. Nothing frees places, and no package is named for it; the clean-up of old data (P41) does not.
  Whatever does must never free a withdrawal while anything that it ends may still be held somewhere.
- **Names of removals are never dropped from new approvals and decisions.** Each names every removed home and cache device,
  32 bytes for each. Beyond 128 names, removals and withdrawals together, nothing more is given.
- **Hosting is approved for a list of objects and withdrawn as a whole.** To take one object of ten from a node ends the
  approval for all ten, and the answer says which stopped.
- **A home device of yours that was taken over can end any approval**, over and over, until you remove it. That stops work
  and lets nothing out. What you approve after its removal stands.
- **Budgets, export decisions and the effects journal are not here** (P28). Those do need an order, because two devices
  must not both spend the same money.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, through the stand-in test framework.

- `BrokerCoreTests`, `ApprovalOrderHarnessTests`: every history of four steps, in which the deciding device gives
  or renews, either device takes back, one hands the other all it holds, a device starts with its clock years or days
  off, the laptop's store is put back to empty, and the laptop is removed. The harness knows what reached the deciding
  device before it gave, and checks every device after each step: nothing is released that was given without knowledge of
  a withdrawal the device holds, and what was given in knowledge of all of them is released. At the end a device that
  took no part is given every subset of what was made, forwards and backwards, at two times of day. Three runs: a
  task's sensitivity (10,000 histories), hosting with renewals (6,561), and a room for two withdrawals with a second
  matter (4,096); 363,296 looks in all, at -O2, about eight minutes together. That run is made by
  hand whenever the rule changes. Three steps also passed on Windows in a Debug build, in 14 minutes. The build server runs
  two on every change. Eight rules that were broken on purpose, one at a time, each failed here or in `ApprovalTests`.
- `ApprovalTests`: a rented node is refused a sensitive task when this device signs, when it judges another's decision and
  when the runtime asks. A decision is refused after its approval's date, after a withdrawal, and once the key is
  removed. Three withdrawals in a row in every order, also without the middle one. Only a device's own withdrawals about
  the same matter are replaced. A removal that is not held, or is of another device, saves nothing. A full room ends
  everything, also after a start.
- `ApprovalTests` and `TaskDecisionsTests` hold what three reviews from an attacker's side found on 2026-12-23, by another
  session of the same kind of author and not by the independent expert: a withdrawal that named only what its device had
  heard of, an approval kept back for a month, a full book, a short decision renewed every 30 seconds, a start with an
  old clock, an approval and a decision dated ahead, a copied key that signs ahead of its device, and a room that is full.
- `BrokerCoreTests`, `ApproverSignatureTests`: which signature approves. The security key's were made by the test; no real
  key has signed an approval.
- `EncodingTests` and `EncodingFuzz`: samples of each record from the second writer, and a reader's entry for each.
