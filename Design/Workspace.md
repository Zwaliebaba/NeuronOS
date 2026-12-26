# The workspace and agents

**Status:** first design, agreed with the owner; last changed 2026-12-19. It covers the scope set
in [Vision.md](Vision.md#scope-of-the-first-design), and builds on [Identity.md](Identity.md),
[Objects.md](Objects.md), [Execution.md](Execution.md) and [Failure.md](Failure.md).

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## The workspace

- **The workspace is one merge object**, owned by you and synced to every home and cache device.
  That is what "follows you across devices" means: each device holds the same object, not its own
  copy kept in step by an app.
- **What belongs to one screen stays on that device**, such as window positions and what is open
  where. It lives in a small single-writer object per device, so arranging the phone never
  rearranges the laptop.
- **How it is shown, and how NeuronCore asks you for an approval**, is in
  [ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md), not yet reviewed.

## Tasks, not apps

**The task is the unit you work with.** You open "Plan the Lisbon trip", not a browser and a
calendar. A task is an object in the workspace, and it holds:

- its **goal**, in your words;
- the **objects** it owns, and the objects of other tasks it refers to;
- the **app instances** working on it;
- the **agents** you have delegated to it;
- its **history**, which is the task object's own version history.

**Apps are tools used inside tasks.** You start a tool from within a task, and it is handed
capabilities for that task's objects and for no other task's: a reference to another task's object
opens in that task ([Execution.md](Execution.md#egress)). The app launcher is not the main way in.

**An unfinished task is on every home and cache device**: its objects and the app components it
uses are pinned on each, and it shows *ready offline* once that has been verified
([Objects.md](Objects.md#where-data-lives)).

**Every task has a deciding device**, normally a home device. The task itself is a merge object, but
a small part of it is decided by that one device, in order: its sensitivity, what may leave your
devices, which machines may host its active objects ([ActiveObjects.md](ActiveObjects.md#hosting)),
and its effects journal. Those are the parts where two devices acting on different views could do
something that can't be undone. If that device is lost, the root-key removal names the device that
takes its place ([Objects.md](Objects.md#the-deciding-device-is-fixed)).

### Sensitivity

**Every task has a sensitivity, and the objects it owns have that sensitivity.** A sensitive task's
objects never leave your devices — not to untrusted compute, not to a cloud AI model. Only their
ciphertext does, to the off-site backup ([Execution.md](Execution.md#egress)).

- **A new task starts sensitive**, until you mark it otherwise. That is one decision per task, not
  per object, and the safe answer is the one you get by not deciding.
- **Each object is owned by exactly one task.** Another task can refer to it, but its
  sensitivity is always its owner's. An object can't quietly become sensitive through a second task
  that a device sending it hasn't heard about.
- **Anything derived from your objects is at least as sensitive as its most sensitive source**:
  summaries, prompts, results, logs, diagnostics and audit records.
- **A task is marked not sensitive on its deciding device, and sensitive on any home or cache
  device.** Marking it sensitive withdraws what released it. That only takes authority away, so it is
  never held for review ([Identity.md](Identity.md#held-for-review)), needs no order, and protects on
  each device from the moment that device hears of it
  ([ADR-086](ADR/ADR-086-where-what-you-decide-about-a-task-lives.md), not yet reviewed).
- **Marking a task not sensitive releases everything it has ever held, and says so.** Its history
  is its objects' history, and nothing in an old version is still protected once the task is not.
- **Enforcement is at egress.** The check happens where data leaves, at the moment it leaves
  ([Execution.md](Execution.md#egress)), not only when work is placed. It goes by the instance: an
  instance holds one task's objects, and an instance of a sensitive task can send nothing off your
  devices.
- **A sensitive task is never hosted on a rented node.** Whoever runs a rented machine can read what
  is on it, and *sensitive* means nobody else can
  ([ActiveObjects.md](ActiveObjects.md#hosting)). To run something on a rented node you mark its
  task not sensitive, which is the decision you would be making anyway.
- **A task may restrict where its data may go** by naming the regions allowed, for data residency.

## Views and work

An app's work may run on another machine while you look at your phone
([Execution.md](Execution.md#placement)), so **every app has two parts**:

| Part | Runs | Does |
|---|---|---|
| **View** | Always on the device in front of you | Draws the interface and takes your input |
| **Work** | Wherever placement puts it | Computes, and reads and writes the task's objects |

- The view and the work talk through objects and calls, so every rule in
  [Failure.md](Failure.md) applies between them. A view shows *not yet synced*, *not confirmed* or
  *not available offline* in place, on the object it belongs to.
- **Switching devices starts a new view.** The work keeps running where it is, and the new view
  connects to it. **If the work can't be reached**, as on a train with no signal, the device starts
  its own work instance beside the view ([Execution.md](Execution.md#instances)).
- **A view keeps no state of its own.** Like every instance, it keeps what matters in objects, so a
  view started on a second device shows the same thing as the first.

## Agents

An **agent** is a principal you delegate to *per task* ([Identity.md](Identity.md#principals)):

- **Scope.** It is handed capabilities for that task's objects and nothing else.
- **Budget.** A limit on what it may spend: compute, money and calls.
- **Lifetime.** Its delegation expires, as every delegation does.

**An agent holds no key that travels.** Its work can be placed on any of your machines, so the
machine running it signs for it and presents its delegation
([Identity.md](Identity.md#principals)).

Agents are **trusted for now** ([Identity.md](Identity.md#trust-and-threats)): the budget is tracked
and reported, not enforced.

**What an agent reads never grants it anything.** Model outputs, web pages, emails and
documents are inputs to an agent's decisions. An agent's authority comes only from the capabilities
it was handed and the approvals you gave. A page that says "book the suite" changes nothing about
what the agent may do.

**You stop an agent for good.** Any of your home or cache devices can, also offline. Where
the stop has arrived, nothing more is let through. A device that is cut off lets the agent act until
its delegation runs out, a day at most. An agent runs on your home and cache devices only, and what it
was given never changes: for anything else you make another agent
([ADR-090](ADR/ADR-090-agents-and-what-stops-them.md), not yet reviewed).

### The effects journal

**Sending data out and causing an effect are two things.** Data sent to untrusted compute leaves
from the device that sends it, after the egress check and under an export decision. An **effect**
changes something in someone else's system — a booking, a payment, a message — and is sent from one
place only.

**Every effect outside your devices goes through one place: the task's effects journal.** The
journal is decided by the task's deciding device, and the identity broker on that device is the only
thing that sends an effect out. For each effect, the journal records, under one intent ID
([Failure.md](Failure.md#intents-and-safe-retries)):

1. **The intent**: what is to be done, by which agent, for which task.
2. **The decision**: the approval that covers it, checked at that moment.
3. **The reservation**: what it will spend from the budget.
4. **The dispatch**: when it was sent.
5. **The outcome**: done, not confirmed, timed out or needs checking, with the provider's receipt
   where there is one.

Because the journal is in one place, in order:

- **Two sibling instances can't cause the same effect twice.** The second finds the existing intent,
  or can't reach the journal and gets *not committed*.
- **Withdrawing an approval takes effect at once for every new effect.** No device can act on an
  approval it saw before you withdrew it, because no device sends an effect without the journal.
- **Spending is recorded exactly.** Reservations are made in one place, so two agents can't both
  spend the same remaining budget unseen. Budgets are still tracked rather than enforced, since
  agents are trusted, but enforcing them later is one check in the journal, not a redesign.

### Audit trail

**NeuronCore writes the audit trail, not the agent.** The identity broker and the runtime see every
capability an agent uses, and record each use in an append-only log that the agent cannot write to.
The trail is complete for everything that passes those points, even when an agent is buggy. What an agent
read is the runtime's word, so a runtime that was taken over can leave that out. Uses are
added up and written every ten minutes while an agent works, with a mark kept beforehand, so a power
cut loses ten minutes at most and never the knowledge that it did ([ADR-091](ADR/ADR-091-the-audit-trail.md), not yet reviewed).

- Each device's broker records what happened on that device in its own single-writer log, and the
  trail you read is all of those logs together, plus the effects journals.
- **Gaps are shown, not hidden.** If a device's log never synced before the device was
  lost, the trail says that part is unavailable. An outside effect whose provider never confirmed it
  is shown as *not confirmed*.
- **The audit trail is as sensitive as the task** it describes. It holds no contents, but names what was used and
  where things were sent, and it never leaves your home and cache devices.

### Approval

**An agent asks you first before anything with an effect outside your devices:**

- payments;
- bookings;
- messages to other people;
- sending data to untrusted compute, including a cloud AI model.

**Everything inside your devices goes ahead without asking.** Every object is versioned, so any
change an agent makes to your objects can be undone from its history.

**An approval has a scope, and is remembered within it.** An agent calls its model on every step, so
an approval per call would make agents unusable. You approve a *kind* of effect instead, bound to:

- **who:** this agent;
- **where:** this task;
- **what:** a kind of effect and its destination, such as sending this task's non-sensitive objects
  to one named model, or booking with one provider;
- **how much:** an amount, where money is involved;
- **until:** the task ends, or an earlier time you choose.

**A sensitive approval needs a touch of a security key; the rest take a click** *(owner,
2026-12-23)*. The list has an approval to spend money, marking a task not sensitive, letting a
node host a sensitive task's active object, and publishing an app. Withdrawing never needs one. Without
a key the approval waits, and a click does not replace it
([ADR-041](ADR/ADR-041-a-touch-for-sensitive-approvals.md)). The touch proves that you were
there. It does not prove that the screen showed you what you approved.

An approval is recorded in the task's effects journal, so it is checked where effects are
sent, and withdrawing it there stops every new effect. How it is recorded, and what is enforced of an
amount, is in [ADR-088](ADR/ADR-088-the-label-of-an-instance-and-the-effects-journal.md) and
[ADR-089](ADR/ADR-089-export-decisions-approvals-of-effects-and-amounts.md) (not yet reviewed). Approving on a device that can't reach the
journal shows the effect as *waiting for approval* ([Failure.md](Failure.md#outcomes)) until it can.

### Agents built on AI models

An agent built on an AI model hosted in the cloud is calling **untrusted compute**. The rules above
already cover it. In the first design no cloud model is reachable, because one is only offered over
HTTPS ([Vision.md](Vision.md#scope-of-the-first-design)); a model is either on your own devices or
a mock on a machine labelled untrusted, and the rules are exercised against the mock:

- **Sensitive data never reaches a cloud model.** An agent can only work with a sensitive task's
  data using a model running on your own devices.
- **Sending anything to a cloud model needs your approval**, and passes the egress check every time.
  One scoped approval covers the task, not each call.
- **What the model answers is input, not authority.**

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Input, and the screen reader's side.** NeuronCore draws everything itself, on a surface the port
  provides, and uses none of a platform's controls (owner decision, 2026-12-22). A view hands over a list
  of what to draw, in which each thing says what it is
  ([ADR-120](ADR/ADR-120-what-a-view-hands-over-to-be-drawn.md)). The surface, the keys and the pointer are in
  the platform contract ([ADR-122](ADR/ADR-122-a-window-keys-and-the-pointer.md)). Still open: text that is composed,
  touch, and telling a platform's screen reader what is there ([Platform.md](Platform.md#deferred)). A view can't reach the
  platform's files, clipboard or devices in the first design
  ([Platform.md](Platform.md#sealed-from-the-platform)).
- **The view–work split in code.** One component exporting both parts, or two components. The first view is a component
  of its own, and how an app says which one it is stays open ([ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md)).
- **Task lifecycle.** Creating, finishing and archiving a task, and searching old tasks.
- **Notifications.** How a task asks for your attention, including agent approval requests.
- **Budgets.** Their units, how compute and calls are priced, how spending is reported, and when
  they become enforced.
- **Offline quotas.** Whether an agent may be given a separate, expiring share of budget it can use
  while the journal is unreachable.
- **The approval experience**: how the approvals you gave are reviewed and withdrawn. How NeuronCore asks for one is
  [ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md).
- **Hosting models.** Where AI models run, and how a local model is offered to agents.
- **Shared tasks.** Tasks shared with other people, once there are other people.
