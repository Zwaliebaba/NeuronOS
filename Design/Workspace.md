# The workspace and agents

**Status:** first design, agreed with the owner on 2026-12-06, and revised the same day after the
[walkthrough](Walkthroughs.md). It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design), and builds on all four designs before it:
[Identity.md](Identity.md), [Objects.md](Objects.md), [Execution.md](Execution.md) and
[Failure.md](Failure.md).

Entries marked *(follows)* were not asked as separate questions. They are consequences of a decision
above them, written down so that they can be challenged.

## The workspace

- **The workspace is one merge object**, owned by you and synced to every device. That is what
  "follows you across devices" means: each device holds the same object, not its own copy kept in
  step by an app.
- **What belongs to one screen stays on that device**, such as window positions and what is open
  where. It lives in a small single-writer object per device, so arranging the phone never
  rearranges the laptop *(follows)*.

## Tasks, not apps

**The task is the unit you work with.** You open "Plan the Lisbon trip", not a browser and a
calendar. A task is an object in the workspace, and it holds:

- its **goal**, in your words;
- the **objects** it involves: documents, notes, bookings, results;
- the **app instances** working on it;
- the **agents** you have delegated to it;
- its **history**, which is the task object's own version history.

**Apps are tools used inside tasks.** You start a tool from within a task, and it is handed
capabilities for that task's objects. The app launcher is not the main way in.

**An unfinished task is on every device**: its objects and the app components it uses are pinned
everywhere, so it is there when you go offline ([Objects.md](Objects.md#where-data-lives)).

### Sensitivity

**Every task has a sensitivity, and its objects inherit it.** A sensitive task's objects never go to
untrusted compute, including cloud AI models ([Execution.md](Execution.md#placement)).

- **A new task starts sensitive**, until you mark it otherwise. That is one decision per task, not
  per object, and the safe answer is the one you get by not deciding.
- **An object used by several tasks is as sensitive as the most sensitive of them** *(follows)*.
  Marking one task not sensitive can never expose an object that another, sensitive task also
  holds.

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
- **A view keeps no state of its own** *(follows)*. Like every instance, it keeps what matters in
  objects, so a view started on a second device shows the same thing as the first.

## Agents

An **agent** is a principal you delegate to *per task* ([Identity.md](Identity.md#principals)):

- **Scope.** It is handed capabilities for that task's objects and nothing else.
- **Budget.** A limit on what it may spend: compute, money and calls.
- **Lifetime.** Its delegation expires, as every capability token does.

Agents are **trusted for now** ([Identity.md](Identity.md#trust-and-threats)): the budget is tracked
and reported, not enforced.

### Audit trail

**The OS writes the audit trail, not the agent.** The identity broker and the runtime see every
capability an agent uses, and record each use in an append-only log that the agent cannot write to.
The trail is complete even when an agent is buggy, and costs nothing extra, because the broker sees
those uses anyway.

Each device's broker records what happened on that device in its own single-writer log, and the
trail you read is all of those logs together *(follows)*.

### Approval

**An agent asks you first before anything with an effect outside your devices:**

- payments;
- bookings;
- messages to other people;
- sending data to untrusted compute.

**Everything inside your devices goes ahead without asking.** Every object is versioned, so any
change an agent makes to your objects can be undone from its history *(follows)*.

**An approval has a scope, and is remembered within it.** An agent calls its model on every step, so
an approval per call would make agents unusable. You approve a *kind* of effect instead:

- **Who:** this agent.
- **Where:** this task.
- **What:** a kind of effect, such as sending this task's objects to one named model, or booking up
  to an amount.
- **Until:** the task ends, or an earlier time you choose.

An approval is a signed object written by the device you approved on, and it reaches the agent by
sync like any other object *(follows)*. While it hasn't arrived — because you are offline, for
example — the agent's action shows as *waiting for approval* ([Failure.md](Failure.md#outcomes))
rather than failing.

### Agents built on AI models

An agent built on an AI model hosted in the cloud is calling **untrusted compute**. Two rules
already cover it, and together they mean *(follows)*:

- **Sensitive objects never reach a cloud model.** That is the sensitivity rule
  [above](#sensitivity). An agent can only work with a sensitive task's data using a model running
  on your own devices.
- **Sending anything to a cloud model needs your approval**, because it is an effect outside your
  devices. One scoped approval covers the whole task, not each call.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Drawing and input.** How a view draws: the graphics and window system, input, fonts and
  accessibility.
- **The view–work split in code.** One component exporting both parts, or two components.
- **Task lifecycle.** Creating, finishing and archiving a task, and searching old tasks.
- **Notifications.** How a task asks for your attention, including agent approval requests.
- **Budgets.** Their units, how compute and calls are priced, and how spending is reported.
- **The approval experience**: how approvals are asked for, reviewed and withdrawn.
- **Hosting models.** Where AI models run, and how a local model is offered to agents.
- **Shared tasks.** Tasks shared with other people, once there are other people.
