# ADR-087 — The workspace as merge objects, and who renews hosting

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P27).

## Context

[Workspace.md](../Workspace.md) makes the workspace one merge object that every home and cache device holds, a task an
object in it, and a folder a map of names ([Objects.md](../Objects.md)). The merge types exist
([ADR-048](ADR-048-the-merge-types.md)), and nothing used them. What an object of each kind holds was open. So was how
you ask for the decisions of [ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md), and who renews a hosting
decision before it ends.

## Decision

### The library

**`WorkspaceCore` is a portable library that reads and writes these objects as bytes.** It has no store, no key and no
channel. Whoever uses it hands it the versions that were admitted and gets back what a new version holds. So the
workspace's view (P37), a tool and a test use the same code.

`MergeDocument` is one such object. It takes versions in any order. One that follows or names a version that has not come
waits for it, at most 4,096 of them and 64 MiB. **A version whose content does not read changes nothing and stops
nothing**: every device skips it alike, and what follows it counts. Otherwise one faulty device could stop the workspace
on all of them.

### What the objects hold

Every one is a single flat map. **No map is nested in it.** A nested map is named by the write that made it. Two devices
that each made "the tasks" while apart would have made two maps, and each would show half. A key is one byte that says
what it is, and then a hash or a text.

| Object | Type | Keys |
|---|---|---|
| A task | 3 | None: it is decided by one device and is the task's name, and its creation names the deciding device |
| Workspace | 5 | 1 task → its body; 2 name → what it names |
| Task body | 6 | 3 goal; 4 an object it owns; 5 a reference → the task that owns it; 6 an app; 7 kept for agents (P29); 8 finished |
| Device screen | 7 | None: a record of its own, below |
| Folder | 8 | 2 name → what it names |

**A task is two objects**, because a merge object has no deciding device and a decided object can't be edited offline.
The first is its identity, which every hosting decision and approval names. The second is its body, which every device
edits.

**Nothing in a body grants or protects.** It says what to show. Which task owns an object is in the object's creation.

**The workspace belongs to no task**, so no node ever hosts it and it is on your home and cache devices alone.

**What was written apart is shown side by side, and nothing picks.** Two devices that gave one name to two things show
both, and so with two goals. Whoever opens such a name asks which was meant. A task that one device finished and another
opened again while apart is not finished, so it stays on every device.

**A name is 1 to 256 bytes of UTF-8 without control characters, compared byte by byte.** Two names that look alike are
two names. In a question of NeuronCore's no two different names look the same
([ADR-133](ADR-133-names-that-look-alike.md)).

**A key or value that this build does not know is kept and not shown.** A later build can add a kind of entry, and an
edit made by an older one does not lose it.

### One device's screen

**What is open where is a single-writer object per device**, type 7, that belongs to no task. Its content is one canonical
record (`Encoding/DeviceScreen.h`): the open views from front to back, at most 1,024, each with its task, its app and its
place. A place counts in pixels at 96 to the inch, on the desktop that the device's displays form. Another device can read
it and never writes it.

### Asking the broker

**Requests about a task go to the second desk of the owner's door** ([ADR-076](ADR-076-the-owners-door.md)) and keep its
three rules. They are in `Encoding/TaskRequests.h` and are answered by `BrokerCore/TaskDecisions`:

| Request | What it takes | What it does |
|---|---|---|
| 1 Draft an approval | nothing | gives the exact bytes for a root key to sign; keeps nothing |
| 2 Give an approval | a root key's signature | the deciding device checks it, signs too and records it |
| 3 Host an object | an approval, where the host is a node | the deciding device signs a hosting decision |
| 4 Stop hosting | nothing | withdraws the decision and every approval to host it there |
| 5 Mark sensitive | nothing | withdraws every approval that marked the task not sensitive |
| 6 Ask about tasks | nothing | answers what counts for them; `Encoding/TaskRequests.h` |
| 7 to 9 | | about agents and the audit trail: [ADR-090](ADR-090-agents-and-what-stops-them.md), [ADR-091](ADR-091-the-audit-trail.md) |
| 10 Ask what rests on a root key | nothing | answers which approvals and hostings count by that key alone |

**A hosting decision goes by the approval that lasts longest, and of two that last as long by the one given last**
*(the second half added by package P37, not yet reviewed by the owner)*. So a task that a second root key marks not
sensitive as well takes its hosting along, and nothing of it rests on the first key any more.

**Request 10 is for replacing a root key** *(added by package P37, not yet reviewed by the owner)*. Asked of a key that
counts, it answers what stops with the key. Asked without a key, it answers what stopped with every key that counts no
more, and so waits for you. Both are judged by the same rules as an approval in use, except for the one question whether
its root key is in force.

- **What another key in force gives as well isn't on the list**, because it doesn't stop. An amount of money is on it all
  the same while its key counts: two amounts are two approvals. So is a hosting that the other key allows for a shorter
  time. For a hosting decision the ends of the two approvals are compared, since a decision is renewed until its approval
  ends.
- **What can't be judged is counted and not named**, such as an approval whose task isn't on this device yet.
- **It is what this device has heard of.** An approval that another device recorded lately may be missing.
- An answer names 512 approvals and 4096 hostings at most, and says how many there are.
- It reads and allows nothing. A withdrawal takes something off the list for good, as with any approval.

**Hosting on your own home device, or an object of a task that is not sensitive, is what ADR-041 leaves to a click.** The
broker can't tell a click from a runtime that was taken over. Such a runtime could move an active object between your own
devices, or to a node you already released the task to. It could not reach anything sensitive.

**What takes away acts at once.** A withdrawal counts on this device before it is stored, and is answered as done once
it is durable. Where the store has no room the answer is *not committed*, the broker goes on acting on it, and tries
again. What was signed and is not yet stored is found by a stop as well.

**A task marked not sensitive in error can be put back by asking again**: request 5 is done by any home or cache device.

### Renewing

**The deciding device's broker renews its own hosting decisions.** It looks when its view of you changes, when one falls
due, and at least every ten minutes.

- **At half its time**, for the same time again, with the same object, host, task and approval. A decision of 30 days is
  renewed after 15. If the deciding device is away for less than the other half, nothing stops.
- **For a node, only with a fresh view**: this device has read, within a day, the key events of another device of yours
  ([ADR-076](ADR-076-the-owners-door.md)). Giving an approval and letting a node host ask the same, and are refused
  without it with 207. The node or the root key may have been removed. What takes away never waits for it.
- **For no less than a day**, where the approval allows it, also when an approval that ended soon had cut the last one short.
- **Never past the approval's date.** When what is left would add less than a quarter of its time, it is not renewed, and
  hosting ends with the approval.
- **Not after a withdrawal**, of the decision, of the one it goes back to, or of the approval, and not once the check of
  ADR-086 fails for any other reason.
- **The approval goes with it**: it is a credential, and sync brings a node every credential.

You choose how long a decision lasts, from 1 day to 90. **90 days is also the longest an approval to host may last.** This
number is a guess, on the balance ADR-041 describes, and easy to change.

| Answer | When |
|---|---|
| *Waiting for approval*, 213 | a node, and no approval in force covers this |
| *Rejected*, 207 | a node or an approval, and this device has not heard of your others within a day |
| *Rejected*, 210 | an approval, and your two root keys contradict each other: none counts until that is settled |
| *Rejected*, 214 | a rented node, and the task is sensitive |
| *Rejected*, 215 | this was asked for or signed before it was withdrawn, also when it only gets here now |
| *Rejected*, 203 | this device holds as many approvals and decisions as it may |
| *Rejected*, 198 | another device decides the task |

## What this forecloses

- **A request is not passed on to the deciding device.** You approve and host on the device that decides the task. Asking
  from another one is refused with 198. Passing it on belongs with the view (P37) or the journal (P28).
- **A deciding device that hears from none of your other devices stops renewing for nodes** after a day, and they host no
  longer than the decisions they hold.
- **A fresh view says that the key events and the credentials were read**, the withdrawals among them: a round counts
  only when both lists were read to their end ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)). A withdrawal
  that can never be checked, because its signer's room for certificates is full, is set aside and holds up no round;
  that device then ends everything it may ([ADR-076](ADR-076-the-owners-door.md)).
- **Expired decisions stay in the broker's memory.** At one renewal in 15 days for each hosted object that is little. It
  is not bounded.
- **A document keeps every version it took.** Nothing here makes a snapshot, as nothing does for other merge objects.
- **Nothing pins an unfinished task's objects.** The screen shows the workspace and creates the first one
  ([ADR-106](ADR-106-the-screens-process.md)). The pinning needs the placement of data that
  [Objects.md](../Objects.md#where-data-lives) describes.
- **Whoever publishes an app follows `WhatToFollow`** (`RuntimeServiceCore/AppVersions.h`,
  [ADR-096](ADR-096-publishing-an-app.md)) and never `MergeDocument::Heads`, which gives the heads for the objects above.
  Nothing in this package publishes an app.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, through the stand-in test framework.

- `WorkspaceCoreTests`: all 720 orders of six versions with a branch show the same. Two object stores with the real sync
  between them ([ADR-062](ADR-062-what-object-stores-say-to-each-other.md)), on simulated machines, are cut off from each
  other, each adds and renames tasks, and after they meet both show the same tasks and names. In that test the identity
  broker is a stand-in and the content is not encrypted.
- `BrokerCoreTests`, `TaskDecisionsTests`: each request, done twice; a renewal at half time, not past the approval's date
  and not after a stop; a power cut; a store without room; and the whole broker, asked at the owner's door, renewing by
  itself.
- **Not shown:** two whole installations with a shared workspace. The fixture's second installation is a node, and a node
  holds no workspace.
