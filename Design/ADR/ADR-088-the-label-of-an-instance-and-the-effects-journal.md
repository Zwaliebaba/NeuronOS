# ADR-088 — The label of an instance, and the effects journal

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P28).

## Context

[Execution.md](../Execution.md#egress) says that an instance is as sensitive as the most sensitive thing it was handed,
that it is handed objects of one task, and that the broker makes the check. [Workspace.md](../Workspace.md#the-effects-journal)
says that every effect outside your devices goes through one journal, decided by the task's deciding device, and that
an effect happens once. Neither said who reads the label, what the journal is made of, how a second instance finds the
first one's intent, or what an heir does with an intent the removed device may have sent.
[ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md) left the task object, type 3, without content.

## Decision

### The label

**The broker reads an instance's task itself, where it can.** An instance that runs as an active object has a creation,
and the creation names its owning task. The broker on the sending device takes the label from there
(`CallSending::JudgeLabel`). It does not take it from what the runtime says.

**Every object a call names is held against that label**: the receiver, the caller, and each handle that is passed.
One of another task is *rejected* with detail 230. So the rule "objects of one task" is checked by the broker, call by
call, and not only where the runtime hands capabilities over.

**An object whose creation this device does not hold passes only while the task is not sensitive.** A device that has
not synced can't tell whose it is. For a task that is not sensitive nothing is lost by letting the call go. For a
sensitive one the call is *rejected*.

**The task's sensitivity is the label's level.** A task is sensitive unless an approval that counts says otherwise
([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)), so everything an instance of it was handed is as
sensitive as the task. The broker says it with the hosts of an object (`HostsFound.sensitivity`: unknown, not
sensitive, sensitive), and what is unknown for a task counts as sensitive.

**What the broker can't check.** A program that the installation starts runs as no object and has no creation. For it
the broker has only `SendCall.task`, which the runtime states. A stated task that differs from the creation's is
*rejected*; without a creation the statement stands. The runtime states it for an app's view, which is opened in a task
([ADR-107](ADR-107-how-neuroncore-asks-you.md)). For a program that is started with the
runtime it states the task of the objects that program was handed to call, and refuses to start one that was handed
objects of two ([ADR-090](ADR-090-agents-and-what-stops-them.md)). One whose objects are in no task states none.

**What a taken-over runtime could do**, on the device it runs on:

- state a wrong task for a program that runs as no object, and so call objects of a task that program was not started
  in, with capabilities the runtime holds anyway;
- name the kind or the fields of an order wrongly, within what a decision lets leave;
- make every decision that takes a click, since the broker can't tell a click from the runtime
  ([ADR-089](ADR-089-export-decisions-approvals-of-effects-and-amounts.md)).

It could not send anything off your devices without a decision that is in force, cause an effect without an approval,
spend more than an approved amount, or make a sensitive task not sensitive: those are checked by the broker against
what it keeps and what a root key signed.

### The task object and its interface

**A task's object is served by the broker of its deciding device, not by the runtime.** It is the object of type 3
that has no owning task and no binding (`IsTaskObject`). A call to it is a call like any other: signed, with an intent
and a fingerprint, and sent to the one device that decides it. Asked for its hosts, the broker names that device.

| Operation | Asks | From |
|---|---|---|
| 0 effect | cause this effect once | an instance of the task, or a device of yours |
| 1 export | may these fields leave for there | the same |
| 2 decide an export | [ADR-089](ADR-089-export-decisions-approvals-of-effects-and-amounts.md) | the deciding device itself |
| 3 approve an effect | the same | the deciding device itself |
| 4 end a decision or an approval | the same | the deciding device itself |
| 5 total | what was spent and is reserved | an instance of the task, or a device of yours |
| 6 accept a gap | below | the deciding device itself |

Operations 0 and 1 need a fresh view of your devices ([ADR-076](ADR-076-the-owners-door.md)) and a
task that is not sensitive. So do 2, 3 and 6. Ending never does.

### The journal

**The journal is the task object's own order of writes.** Taking an intent is a write of the task object: a change
that carries the intent, with no content. That order is decided by one device and is replicated like every object, so
an heir finds in the store which intents the device before it took.

**One intent at a time.** The broker serves one request to a task's journal and finishes it before the next, up to 64
waiting. That is what makes the check of the approval and the reservation one step.

**An effect is also held against the regions of its export decision**, on the deciding device, which is the one that
sends it.

**The five steps, in two commits around the send:**

1. *Intent, decision, reservation.* The broker checks the caller, the order's time, the export decision and the
   approval, and what the approval's amount still covers. It then commits, in one write of the store: the write of the
   task object, the entry with step *dispatching*, and the totals with the amount reserved. Nothing is sent before
   the store has answered.
2. *Dispatch.* The order goes out through the one seam, `Outside::Send`.
3. *Outcome.* The answer is committed with the entry at step *ended*: outcome, detail, what was spent, the receipt.
   What was reserved and not spent is given back. Then the caller is answered.

**What a second instance finds.** The entry is kept under the task and the intent.

| It finds | It gets |
|---|---|
| the same intent with another fingerprint | *rejected* |
| an ended entry whose effect happened, or may have | that outcome, from the record |
| an ended entry whose effect did not happen | the checks again, and a new send under the same entry |
| an entry at *dispatching*, left by a crash | a send again if the destination honors the intent key, the intent has not ended and the decision and approval still hold; otherwise *needs checking*, and the reservation stays |

A lookup never starts anything. Asked about an intent it has no entry for, after the intent's end and the freshness
bound, the device keeps *never happened* and then says it ([ADR-116](ADR-116-looking-an-outcome-up.md)). An intent
lasts one hour at most.

**An heir sends nothing the removed device may have sent.** It reads the writes of the task from the store, and an
intent found there gets *needs checking*. The store may lack the removed device's last writes. So for a time after it
first serves the journal, the heir answers an intent it does not know with *needs checking*, detail 234: twice the
freshness bound and the hour an intent lasts. It keeps when it took over, durably. You can end that wait on the
deciding device (operation 6) when you know that nothing is open.

**An heir honors no decision of the device before it.** A decision or an approval counts only if the device that
serves the journal made it. Approvals the removed device signed end with it
([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)), so the task is sensitive on the heir until you
approve again.

### Two places send

`EffectsJournal::Dispatch`, for effects, on the deciding device. `CallSending::SendData`, for data, on the device that
holds it, after the deciding device's permit
([ADR-089](ADR-089-export-decisions-approvals-of-effects-and-amounts.md)). Both go through `Outside`, which reaches
the machines a person added ([ADR-093](ADR-093-machines-that-are-not-yours.md)). A destination that is not among them is
*not committed*, detail 235.

**The off-site backup is a third place, with a rule of its own** and no export decision
([Execution.md](../Execution.md#egress)): `MayLeaveForBackup` in `BrokerCore/BackupEgress.h`, which ADR-082 describes.
It goes to a storage node you named, over the session, and not through `Outside`.

## What was tested

On Linux with g++ 13, on simulated machines (`Tests/BrokerCoreTests/EffectsTests.cpp`); not on Windows before CI.

- Two sibling instances send the same intent, in both orders, with the power cut once in each step that lasts, on two
  seeds: the stand-in sees the effect once, or the second caller gets *needs checking*. **The bound:** two callers, one
  intent, one cut per run, one heir handover. More callers, two cuts in one run and a cut during a handover were not
  tried.
- An heir with the removed device's writes, and one without them inside the wait.
- An amount: the effect that would exceed it is refused, and one whose outcome is unknown keeps its reservation.
- An approval or a decision that was ended stops the next effect.
- Every operation is refused to whoever is not of the task.

## Limits

- **The journal is serial for each task.** A destination that is slow holds up every other effect of that task on that
  device. It holds up nothing else since P30: not another task, and not what a person decides, approves, ends or asks
  about this one. At most 48 of the 64 places for requests are for effects, so that ending a decision finds one.
- **Entries are never forgotten.** The journal grows with every intent; forgetting is P41's.
- **What an effect was is only on the deciding device.** Other devices see that an intent was taken, not its order.
  The audit trail is P29's.
- **A reservation whose outcome stays unknown is never given back** by itself. Nothing yet lets you say what became of
  it.
- **The heir's wait counts from when its broker first served the task**, not from the removal.
- **The order names its decision and its approval.** Nothing looks one up for an agent; P29 and P37 hand the names over.
- **Approvals and withdrawals reach the journal through `Authority::CheckApproval` only.** The rule that orders them is
  being replaced by the thread that owns it; nothing here fixes a format on that order.

## Alternatives

- **The journal as content of the task object.** Every device would hold every order, with its fields. An order may
  quote what the task holds, and a cache device has no use for it.
- **The runtime serving the task object as an app.** The broker is the one thing that sends, and it can't trust an app
  with the reservation.
- **A label the runtime states for every instance.** The broker can read the creation, so it does.
- **Redispatching every entry a crash left.** Right only where the destination drops a second send with the same
  intent key. Elsewhere the effect could happen twice.
