# ADR-060 — The runtime's service: served calls, intents and what it stores

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

## Context

[Platform.md](../Platform.md#what-neuroncore-is-on-a-machine) gives the runtime's service the
instances, the handle tables and the content, and [ActiveObjects.md](../ActiveObjects.md) and
[Failure.md](../Failure.md#intents-and-safe-retries) say what a call to an active object promises: one
activation at a time, an intent that takes effect at most once, an outcome that never says more than
is known, and work that an object kept and that is finished later. ADR-111 fixed the records the
service exchanges with the broker, the store, placement and an instance, ADR-056 those of the
launcher, and the rules of ADR-032 judge an intent. None of them says in which order the service
does things, what it stores to survive its own end, or what it answers when two of the promises
meet. This ADR does. What an instance is handed is in
[ADR-061](ADR-061-what-an-instance-is-provided.md).

## Decision

**Shape**

- **The decisions are in `RuntimeCore`, which touches no port and reads no clock.** Records go in and
  come out as bytes, and the time is handed in. `RuntimeProgram` is the `Platform::Program` around
  it: one event at a time, no loop of its own. A test can so hand the core any order of answers and
  end it between any two of them.
- **The core keeps nothing that has to outlive it.** Whatever a later run needs is in the object
  store before anything rests on it, and a core that starts reads it back.

**Serving a call**

- **One activation at a time for each object.** Sixteen more calls may wait for the same object, and
  the next one is *busy*. Different objects are served side by side.
- **A call without a deadline is *rejected* and not entered** (AGENTS.md R20). One whose deadline has
  passed before it started is *busy*, and one that runs past it is *timed out*, its instance ended
  and what it staged dropped. A commit that is under way is waited for: its own call ends it.
- **A call that says it is a read enters no operation that may write**, and inside one every write an
  instance tries is *rejected* as *out of order* (AGENTS.md R22).
- **An intent is judged by `Rules::JudgeRequest`** against the record the store holds for it: the
  served intent that was committed with a version of the object, or the activation's own record if
  that holds an answer. A known intent is answered from the record, other contents under a known
  intent are *rejected* as *retry differs*, and an intent whose record can't be read is not started
  (*busy*).
- **Each call gets a fresh instance** of the component the object is bound to, started through the
  launcher and ended with the answer. Nothing of one activation is in the memory of the next.

**What is stored, and when**

- **The activation's record** is a kept value of the runtime's, named by
  `DeriveIntent(intent, 2⁶⁴−1)`. It holds the call's fingerprint, where the activation started (the
  object's heads and how many changes it had), a note for each write that was sent on, and the answer
  where no version of the object carries it. **It is stored before the activation's first call out**,
  so a run that starts again reads the object as the first run did.
- **A write that is sent on carries `DeriveIntent(intent, n)`**, with `n` the number the instance
  counts its calls across splittable links by. The note that it is sent, and to which machine, goes
  to the broker with the first send and becomes durable with the call's link, before anything leaves
  (ADR-111, `SendCall::kept`).
- **A run that finds a note sends the same write marked as a retry, to the machine the note names.**
  Another host is tried only while the broker says that nothing was sent. If the instance now asks
  for other contents under a number that has a note, it is stopped and the call is answered *needs
  checking* with *retry differs*: what was sent stands, and the runtime will not send something else
  under its ID.
- **The effect and the answer are one durable step.** Where the activation wrote its own object, the
  broker commits the version together with the served intent's record, which holds the answer, and
  with every kept intent's record (`CommitVersion`). Where it did not, and it made a call out or
  kept an intent, one `CommitKeptValues` stores the answer in the activation's record together with
  the kept intents. Where it did neither, nothing is stored: served again it does the same and
  changes nothing.
- **The object's own writes are staged**, and exist only if that step succeeds.

**What is answered**

| What happened | Answer |
|---|---|
| The operation returned *done* and the step above succeeded | *done*, with *work owed* if it kept an intent |
| The operation returned anything else | that outcome; what it staged and kept is dropped |
| The instance faulted, ended or was lost, and no write was sent on | *not committed*, detail *faulted* |
| The same, and a write was sent on | *needs checking*, detail *faulted* |
| The commit was refused (*conflict*, no room) and no write was sent on | *conflict* or *not committed* |
| The same, and a write was sent on | *needs checking* |
| The commit got no answer | *timed out* |
| The store says the intent was committed meanwhile | the answer in its record |
| The caller left less room than the answer takes | *needs checking*, detail *result too large* |

- **Whether a write was sent on survives a crash.** It is read from the notes in the activation's
  record, so a run that faults after a restart does not answer *not committed* for a write an
  earlier run sent.
- ***Conflict* after a write was sent on is answered *needs checking*.** Failure.md gives *conflict*
  the effect "none", and a caller told so is right to start again under a new intent, which would
  send the inner write a second time under a new ID. This is a place where the design's table says
  less than is needed. It is recorded here and not changed there.

**Kept intents**

- **A kept intent is a record of the runtime's**, a kept value named `DeriveIntent(intent, 2⁶⁴−2)`,
  with the request word for word, the object that kept it and the object's own token for it. It is
  stored in the step that commits the answer, never before and never without it.
- **It keeps the ID the activation asked under.** If the activation's own attempt was sent, the kept
  intent is sent marked as a retry and to the same machine. If nothing was sent, the first attempt
  that is sent chooses the machine, sets the end (24 hours on), and makes both durable with the send.
- **Nobody waits for it**, so each attempt takes the deadline the object stated, at least a second.
  *Unreachable* waits for the device (`AwaitDevice`), *timed out* and *busy* are tried again, any
  other outcome resolves it, and so does its end passing (*needs checking*, by
  `Rules::NextStep`).
- **The object is told once**, by a call to the `NcKept` interface its component exports, under the
  intent `DeriveIntent(kept, 2⁶⁴−3)`. That call is an activation like any other, so what the object
  writes on being told is committed once. The record is forgotten after it.
- **A runtime that starts lists its kept values** and takes up every kept intent where its record
  says it stands.

**The process**

- **Windows** (Ipc/Frame.h): from an instance the runtime takes 2 calls of 16 MiB each with 16 MiB
  of answer each, which is what ADR-058 asks; from the broker 64 calls; from the store and the
  launcher 64 small ones; from placement none. It leaves room for an answer of 16 MiB from the
  broker, the store and an instance, 64 KiB from placement and 3 bytes from the launcher.
- **It answers `StopService` with an empty record and ends with status 0**, and goes on when any
  channel but the launcher's closes (ADR-056). A new channel for placement replaces the old one.
- **A channel for an instance nobody waits for is closed.**

## How it was tested

`Tests/RuntimeServiceCoreTests`, 30 tests. The store, the broker with one other machine behind it,
placement, the launcher and the instances are a model that keeps exactly what a real installation
keeps through a crash.

- **Every pair of faults.** For a call that posts to another machine and writes its own object, the
  run is repeated with every single fault and every pair of them from this set: the installation
  ends before any one record is handed over, at every place a run reaches and 40 beyond; the way to
  the other machine is closed for any one send; the answer to any one send is lost after the other
  machine did the work. The caller asks again, marked, while it is left unsure. Checked after each:
  the object's write is committed at most once, the write that was sent on took effect at most once
  and under one ID, every *done* answer to the intent is the same, *done* is answered only with both
  effects there, an answer that says nothing happened only with neither, work that was owed is done
  once and the object told once, and no instance is left. This is the bound: two faults.
- **The same on the simulated platform** (ADR-045), with the program, real channels and frames: the
  runtime's process is ended after each step of the simulation in turn, for three scenarios.
- Five mistakes were put into the core on purpose to see the tests fail; four did. The fifth showed
  that storing the start before the first call out is only visible when that call is a read, and a
  test for that was added.
- `Fuzz/RuntimeRecordsFuzz` runs on the readers of the stored records. Its seeds are bytes that a
  test pins to the writer.

## Open

- **This device is always taken as the receiver an intent is bound to.** `ServeCall` does not say
  whether it is an heir, and what an heir may answer is among the findings of ADR-032 that the owner
  is deciding. Nothing for them is built here.
- **Nothing is forgotten.** Served intents and activation records stay for ever, and the rules are
  given a "forgotten through" of zero. Forgetting needs the time floor, which the runtime does not
  have: it reads the port's wall clock.
- **A kept intent is known to the host that kept it only.** ActiveObjects.md has the record in the
  object, so that every host shows it as pending. Here it is the runtime's own value, because a
  version of an object can't yet carry anything but the app's content. `NcWatch`, which would show
  it, is not built.
- **The program of the demonstrator's caller is not started yet.** Its record
  (`Encoding/StartedPrograms.h`) is agreed with the fixture tool and the apps.
- **What the broker and the store must do for this to hold**, and the model does: refuse a commit
  that carries a served intent the store already has, with the record (`IntentKnown`); make
  `SendCall::kept` durable before the call leaves; answer *unreachable* only if nothing was sent.
- **An answer larger than a kept value (1 MiB) can't be stored**, and a retry of its intent is then
  answered *needs checking*.
- **The core does not know the room a caller left for the answer** before it commits, so an answer
  that is too large is found out afterwards.
- **`ViewChanged`, `ObjectChanged` and a caller's cancel change nothing.** Each activation asks for
  the object's capabilities and reads the object afresh, and a call ends by its deadline.
- **A write is committed with no delegation**, although it is an active object's.
- The broker, the store and placement have no program on this branch, so their windows and the
  room they leave are not checked against these.

## What this forecloses

- An activation can't write its object and tell the caller in two steps. An interface that wants to
  answer before the write is durable has no way to.
- A second activation of an object never runs beside the first, also for reads.
- Three call numbers at the top of the range belong to the runtime's own records. An instance that
  made 2⁶⁴−3 calls across splittable links in one operation would meet them, and can't.
