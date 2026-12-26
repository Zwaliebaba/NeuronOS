# ADR-116 — Looking an outcome up

**Status:** in force in the code, not yet reviewed by the owner. Taken while carrying out package P42 of the build
plan, 2026-12-23.

## Context

A write whose outcome is unknown can be retried until its intent ends. After that it is *needs checking*, no retry is
sent, and its handle allows nothing else ([ADR-046](ADR-046-splittable-links-in-the-runtime.md)). So a component that
met it once had lost the handle, also where the receiver knew perfectly well what had happened. This record says how
a component asks, who may answer what, and when the handle is freed.

## Decision

### The three answers

| Answer | What the component gets | The handle |
|---|---|---|
| **It happened** | the outcome that was given then, with its results | takes the step for that outcome's effect |
| **It did not, and never will** | *not committed*, `NcDetailNeverHappened` (17) | takes the step for *none* |
| **Still unknown** | *needs checking*, `NcDetailStillUnknown` (18) | stays as it is |

- **Still unknown is the answer to everything else**: no way to the receiver, no reply in time, a receiver that can't
  tell, a caller whose right has ended, a reply this device can't open. The component may ask again later.
- **An outcome the write itself had is given as it was**, so a refused write is answered with its refusal, and frees
  the handle as well.

### How a component asks

- **`NC_LOOK_UP(call)`**, beside `NC_RETRY` and under the same rules
  ([ADR-047](ADR-047-asking-for-a-retry-in-c.md)): the call is written again, and is a write on a splittable interface.
  ncc makes it `lookupi`, instruction 123, with the slots of `calli`.
- **Allowed only after *needs checking*.** On a write that is still *timed out* it is *rejected* with
  `NcDetailRetryAllowed` (19): a retry finds out as well, and gets the work done. With nothing unresolved it is
  *nothing to retry*, and with another call than the unresolved one *retry differs*.
- **After *never will*, the same call made again is a new write under a new intent.** It can't be there twice, because
  the first can't be there at all.

### What travels

- **A lookup is a purpose of its own in a call** (4, beside read, first send and retry,
  [ADR-043](ADR-043-the-canonical-encodings.md)), and not a retry with a mark. A receiver that does not know the
  purpose refuses the record; one that ignored a mark would have started the work.
- **It carries the whole request, the end the write was sent with, and the device it was first sent to.** The receiver
  checks the fingerprint, so a question about other contents is *rejected* and learns nothing else.
- **It goes to that device and no other**, and takes no number on the caller's chain: it changes nothing.
- **The broker checks it as it checks a retry**, afresh: signature, device, capability. A suspended or removed device
  learns nothing, not even that there is a record.
- **The broker tells the runtime whether this device is the one the write was first sent to** (`isBoundHere`).
- **A retry carries that device too.** A device it was not first sent to, the heir of a removed one above all, runs no
  retry it has no record of, and answers *needs checking* ([Failure.md](../Failure.md#intents-and-safe-retries)). The
  runtime took itself for the first receiver of every retry until now. Whether a device decides the object as an heir
  would be the wrong question: a write first sent to the heir itself, and lost, is safe to run there.

### What a receiver answers

`Rules::JudgeLookUp` decides, and no value it can return says to start anything.

- **With a record, the answer in it.** An heir or another host answers so too, if it holds one.
- **Without one, *never will* only if all of these hold**, and each has a test that fails without it:
  1. this device is the one the write was first sent to;
  2. more than the end plus the allowed skew, a day, has passed on its own clock;
  3. the end lies after everything it has forgotten (`forgottenThroughSeconds`);
  4. no trace of the work is open: no activation is running, none has noted a write it sent on without having stored
     an answer, and no write to the store is without its answer.
- **The skew is waited out although this device itself starts nothing after the end.** Otherwise two of your devices,
  one of them a new heir with a clock that is behind, could say *never* and start the work.
- **It is durable before it is said.** The receiver stores an activation record for the intent whose answer is *never*,
  and answers when the store has confirmed it. A late copy of the request then finds that answer, also after a restart
  and with a clock that was put back. Until the store has answered, a first send of that intent is *busy*.
- **What it can't remember, it doesn't deny.** It remembers up to 4096 intents of which a write to the store got no
  answer. Past that it says *never* of none until it is restarted. A restart ends the store as well, so nothing of an
  earlier run can still arrive.

### What a caller stores

- **The note of a write that was sent on now holds its end**, which a later run needs to ask with. A program's writes
  end 24 hours after their own first send. They ended 24 hours after the program's start, so a write made anew after a
  *never* would have been past its end already.
- **A write that a component was told did not happen is noted as well**, with the outcome it was told. A later run of
  the same activation is told the same and sends nothing. The note is durable with the next write that is sent,
  before that leaves.

## Two faults the search found

Both were there before lookups, and are fixed here.

- **Reads were counted in the number that names a write.** An activation that ran again and made one read more or less,
  as a watch does, sent its next write under another ID, and it took effect twice. Only writes are counted now.
- **A write could be sent after its component was told it had not happened.** Told *unreachable*, a component made
  another write; the installation ended; in the next run the way was open, and the first write was sent as well. The
  note above closes this.

## What P41 owes this

P41 forgets served intents. The store's half is built ([ADR-115](ADR-115-forgetting-served-intents.md)): the mark and
what is forgotten under it are one record, and the store refuses an intent that the mark covers. The runtime's half is
built too (the same ADR, "The runtime's half"), and does each thing of the list below. For *never* to stay true:

- **Make `forgottenThroughSeconds` durable before anything is forgotten**, and hand it to the core when it starts.
  `Rules::ForgottenThroughAfter` says how far.
- **Move it for every record of an intent**: a served intent, an activation's record, and a stored *never*. Forgetting
  a *never* without moving it lets a late copy in.
- **Never forget an activation's record that noted a write and has no answer**, or move the mark past it all the same.
- **Keep a record some time after end and skew**, or the answer to a lookup is always *still unknown*.

## What stays open

- **An activation that sent a write on and never answered stays unknown for ever.** Nobody retries it after its end, and
  a lookup starts nothing. The way out is a person's decision, which no interface has yet.
- **An heir can't be told *never* to.** A stored *never* is a record of the device that made it. If another device
  becomes the decider, its lookups are answered *still unknown*, as [Failure.md](../Failure.md) asks. Two cases
  are not covered by that: a receiver that has been removed and doesn't know it yet may say *never* of what its heir
  carried out; and an heir that starts below the stored work. Both need the first receiver to be out of touch for
  longer than the end and the skew.
- **A receiver that doesn't host the object any more** answers *still unknown*, although it may hold the record.
- **A write that changed nothing may be answered *never*.** An activation that neither wrote, kept nor called leaves no
  record ([ADR-060](ADR-060-the-runtime-service.md)), so there is nothing to tell it from one that never came. No
  effect is denied by that.
- **The receiver's time is the broker's** since ADR-115: what the broker said with the call, never behind its time floor.
  The broker's clock is still this device's own, so a clock that is set two days ahead says *never* early. The stored
  *never* still holds.
- **The order of writes on a channel is relied on.** What the store does for one caller, it does in the order asked.
- **A kept intent that ends *needs checking* is not looked up by itself.** Its object is told, as before.
- **A stored *never* costs one small record for each lookup that gets one**, until P41 forgets. Only a caller with the
  right to make the write can cause it.
- **Outside systems** are looked up by the promise their entry makes ([ADR-093](ADR-093-machines-that-are-not-yours.md)), with
  the same three answers, and *never* only if the interface promises it.

## How it was tested

- **The rule, in every ordering.** `IntentHarnessTests` has lookups among its steps, with heirs, clocks, forgetting and
  restarts. No lookup starts the work and no two answers contradict each other.
- **The two sides together.** `Tests/RuntimeServiceCoreTests/LookUpTests.cpp` runs a program that records an amount and
  looks it up, against every single fault and **every pair of faults**, which is the bound, from this set: the
  installation ends before any record is handed over; the answer to a call is lost; a call arrives long after its caller
  gave up; the way to the other machine is closed; a write to the store is made without an answer, or only long after.
  Afterwards every request that was ever sent is sent again. Three scenarios: a write that stays here, one that sends
  another write on, and a clock that is put back at every restart. The second fault of a pair is looked for in the run
  the first one made, so no pair is missed. All 35,310 runs passed by hand (`NEURON_LOOK_UP_ALL_PAIRS`). CI's Debug job
  tries every pair of the second scenario and a third of the others', and fewer under AddressSanitizer.
- **Checked in each**: no lookup starts an instance; nothing said never to happen is there, then or later; the amount is
  recorded once at most for each time the program was free to record it; no handle is freed while the outcome is open.
- **The demonstrator's caller** looks its record up between two whole installations. The edge loses its power at 24
  places while the caller records, and comes back 49 hours later (`Tests/SystemTests/LookUpTests.cpp`). In 6 of the 24
  it is told *never* and records again; in 17 the tally had sent its post on and the answer stays unknown.
- `Fuzz/InstanceFuzz` has the instruction in its model, and its seeds reach all three answers.
- On Linux only, with g++ 13. MSVC is CI's.

## What this forecloses

- A receiver can't answer a lookup by doing the work, even where that would be safe.
- An interface can't have an operation that gives the detail 17 a meaning of its own.
- The numbers of an activation's calls no longer say where among its reads a write was made.

ADR-117 was kept for this package, which did not use it; it is now [what a cache device
keeps](ADR-117-what-a-cache-device-keeps.md).
