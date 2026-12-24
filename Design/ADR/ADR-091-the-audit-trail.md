# ADR-091 — The audit trail

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-24
(package P29).

## Context

[Workspace.md](../Workspace.md#audit-trail) says that NeuronCore writes the trail and not the agent, that each device's
broker records what happened there in its own single-writer log, that the trail is all the logs together with the effects
journals, and that gaps are shown. It also says that it "costs nothing extra", which holds only if the log does not grow
with each call: every write of an object is a signed link that every device keeps for good. And the journal's entries
are kept on the deciding device alone ([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md)) and never
sync, so another device can't read them.

## Decision

### One log for each device, written by its broker

**The audit log is an object of type 16, single writer, of no task.** The identity broker creates it when its first
batch is written, so a device where no agent ever worked has none. The broker writes it itself: it seals the content
under an epoch of the object, has the store keep the chunk, and signs the change.

- **Nobody else writes one.** The broker refuses the runtime a creation or a version of that type, and a change that
  cites a delegation counts nowhere on such an object. An agent has no path to it: it can't be granted an object of
  no task ([ADR-090](ADR-090-agents-and-what-stops-them.md)).
- **It is on no node.** An object of no task can't be hosted. A node sees a link of the kind *change* on the chain, as
  for every object it is not sent, and a storage node sees ciphertext. That is why the log has no kind of link of its
  own: it would tell both when an agent of yours is at work.
- **It is a list, not a value.** Each version holds one batch, and together they are the log. So no version may ever be
  dropped for being old ([P49, ADR-130](../BuildPlan.md)): the creation does not say that
  its versions are whole values, which is what keeps them.

### What is recorded

**Uses, added up.** A *use* is one time that an agent's authority was asked for and the broker answered. The broker keeps
rows in memory and adds one to a row's count for each use:

| Of a row | |
|---|---|
| agent, task | |
| kind | read, write, call sent, call served, effect asked for, data sent |
| object | what was used, or where data went. All zeros for an object the agent was not granted |
| operation | of a call to the object's own interface, up to 4095. Left out of any other |
| detail | zero when it was let through, and else why it was refused |
| count, first, last | |

An agent chooses which object it asks for, so the name of one it was not granted would be 32 bytes of its own choice in
a log it must not write to. Such a use is counted as refused and not named. For the same reason an interface that is
not the object's, and an operation with a large number, are not written down.

**A call counts as an agent's only if a device where that agent may work signed it**, under a delegation that was given.
Any device that holds a delegation can cite it, a node too, and would else write rows in the agent's name. Such a call is
refused, and is not in the trail. The same holds for a question to the task's journal that names an agent.

**No content is recorded**, no argument and no answer. The log says which objects were used and how often.

**Effects, one row for each state** on the deciding device, whoever asked, agent or not: task, intent, caller, the
device that asked, kind, destination, the approval, what was reserved and what was spent, the outcome, the time. So what
was done outside your devices can be read on each of them, and not only where the journal is.

### When it is written, and what a power cut loses

**A batch is written ten minutes after its first use, or when it is full** (512 rows, and no more than 64 for one agent) and the last one is a minute old, when an agent is stopped here, and when
you ask to see the trail: the owner's door has a request for that. If it can't be written it is tried again each minute.
While
no agent works, nothing is written. A device with an agent that works all day writes about 144 versions, however many
calls it made.

**What a full batch hides.** An agent picks its calls, and with enough different ones it could fill its rows before it
does what it wants hidden. So its 64 rows are shared out, and those of all agents together in the same way:

| Rows taken | What still gets a new row |
|---|---|
| up to 32 | anything |
| up to 40 | a call without its operation: only which object, and what came of it. The rest as before |
| up to 56 | what it read, wrote or asked an effect for |
| up to 64 | data that left |

A use without a row is counted for its agent and not named. So an agent that works with more than 56 different objects
in ten minutes, or 8 busy agents and a ninth, leave some of it unnamed, and the trail says how much. Data that left
needed your decision for each destination, so an agent can't fill those rows by itself.

**Before the first use of a batch is let through, the broker has a mark kept: *a batch is open since then*.** The use
waits for it, once in ten minutes, and is refused with detail 80 if it can't be kept. The batch and the end of the mark
are one commit. A use that is under way when a batch is written keeps the next mark open. So after a power cut the broker finds a mark without its batch, and its next batch says: from then until
now something may have happened that is not here. **What is lost is at most one batch, and never the knowledge that it
was lost.**

Of an effect the trail can lose the row, and never that it was: the journal is written before anything is sent, by a
write of the task's object that carries the intent and reaches every device that holds the task. The row is not written
again from the journal. Such an effect is shown as *not confirmed*, and what became of it stands in the journal on the
deciding device.

**A node writes no log.** An agent never runs on one, and an object of no task can't be kept there. A call that a node
served is in the log of the device the agent called from.

### Reading it

**`WorkspaceCore/AuditTrail` puts the logs of all devices together**, on any device, from their versions, the
delegations, and what is known of each device. It takes bytes and gives a list by time, and beside it one state for each
device:

| State | Said when | What it means |
|---|---|---|
| **complete until T** | the device was last heard at T | what it did up to T less a batch's time is here. Never beyond T, whatever times its log holds |
| **interrupted from A to B** | a batch says so | the device stopped without writing. Uses in that time may be missing, for good |
| **missing** | the numbers of the batches have a hole | a version is not here yet, or can't be opened |
| **doubled from A to B** | two batches bear one number, or a device has two logs | its store was put back from an old copy, or somebody else wrote with its key |
| **lost after T** | the device was removed | nothing after T will come, though an agent could act there until its delegation ended |
| **never heard** | a delegation names the device and it has no log | either the agent never ran there, or its log never came |

An effect whose last row says that its outcome is unknown is shown as *not confirmed*. So is one that a write of the
task's object carries and no row tells of.

**No device speaks for another.** Where two logs have rows about one effect, both are shown, each with its device, and
it says which of them is of the device that took the intent. After an heir took over, both can be true.

**The trail is not a proof.** A device of yours that was taken over writes into its own log what it likes. It can't
write into another's, so a call from it that another device served is in that device's log. A row for data that left is
written just before it is handed over, so a power cut in that moment leaves a row for data that never left.

## The runtime reports reads

Only the runtime sees a read, because it holds the open key. It asks the broker before each read that a program makes as
an agent, and gives nothing out until it is answered. That is one call on the machine for each read, and it is also what
makes a stop hold for reads at once. A runtime that was taken over could read without asking
([ADR-090](ADR-090-agents-and-what-stops-them.md#limits)), and then the trail does not have it.

So of the kinds of use, *read* is the one that rests on the runtime's word, and the broker saw all others itself.
*Complete* is said of those others. A screen that shows the trail says of reads that they are as the runtime reported them.

## Limits

- **How sensitive.** The log names objects, tasks and destinations of every task, so it is as sensitive as the most
  sensitive of them. It is in no task, no approval marks it not sensitive, and nothing sends it out.
- **Nothing removes old batches.** About 50,000 versions a year from a device where agents never rest.
- **An epoch whose key a cache device never got** makes its batches unreadable there. They are shown as missing.
- **Uses by active objects are not in it**, only effects they asked for. The trail is about agents.
- **Times are each device's own clock**, so two devices' rows can stand in the wrong order by as much as the clocks
  differ.

## Alternatives

- **A version for each use.** A signed link for each call, for good.
- **The runtime writes the log.** It has all the parts to seal and write, and it is the process that apps talk to. The
  broker has to know of each use anyway.
- **Keeping the rows in the store until they are written.** A write to disk for each use, to save at most ten minutes
  after a power cut. The mark costs one in ten minutes.
- **A log for each task.** It could be hosted with the task on a node, and would be written on several devices, which is
  what a single writer avoids.
