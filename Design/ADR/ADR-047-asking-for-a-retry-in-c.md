# ADR-047 — How an app's C asks for a retry

**Status:** decided while building, 2026-12-22. The owner has not reviewed it yet.

## Context

A write across a splittable link can end *timed out*: it may have happened, and asking again under the same intent is
safe ([Failure.md](../Failure.md#intents-and-safe-retries)). P-code asks with `retryi`, which reads the slots `calli`
reads and names the write that is still unresolved on the handle
([Components.md](../Components.md#the-interfaces-encoding)). C had no way to say it, and
[Compiler.md](../Compiler.md) left that to be settled with the first splittable link. The runtime's half is built
beside this one, as ADR-046, and the rules under "What a retry means" were agreed between the two.

## Decision

**The spelling**

- **`NC_RETRY(call)` makes the call it is given as a retry.** `Nc/Nc.h` defines it as `__nc_retry(call)`, a word only
  ncc knows, beside `NC_IMPORT`. Its value and its type are the call's, so a dropped result is an error as it is for
  the call.

  ```c
  NcResult result = JournalAppend(journal, wait, bytes, byteCount, &stamp);
  while (result.outcome == NcOutcomeTimedOut)
  {
    result = NC_RETRY(JournalAppend(journal, wait, bytes, byteCount, &stamp));
  }
  ```

- **The arguments are written again, and evaluated again.** The component holds what it asked for, and the runtime
  compares. A handle that remembered its last call would have to keep a copy of the app's memory.
- **It marks one call and no other.** A call among the arguments is an ordinary one.
- **It is a write on a splittable interface, called by its name.** Anything else is `BadRetry`, NCE0906: a read has no
  intent, a fused link never gives an outcome that is unknown, and a call of a function that is not an operation does
  not leave the component. Each could only ever be answered *nothing to retry*. The parser reports it, so it is found
  in a function nothing reaches too. An operation the component defines itself is refused after joining, when that is
  known.
- **It becomes `retryi`**, with the slots of the `calli` it stands for.

**What a retry means**

- **The same call is the same handle, operation and message**: the values, the handles passed and the room for a
  counted result. The time to wait and the addresses of the results may differ, so an app may wait longer the second
  time.
- **A retry's outcome speaks of the write and not of the attempt.** An intent stays with its receiver however often that
  receiver can't be reached afterwards. If only the attempt failed, because the receiver was unreachable or busy, the
  app sees *timed out* and the handle stays unresolved. So the loop above never ends believing that nothing happened
  when something may have.
- **After *needs checking* no retry is sent**, and a retry is answered *needs checking* again. An app's loop goes on
  *timed out* and on nothing else.
- **A read whose outcome is unknown leaves nothing to resolve.** The handle takes the read's step for *none*, and the
  app calls again.

**The protocol check** ([ADR-026](ADR-026-stage-3c-protocol-check.md))

- **After a retry the handle may be where it was, or where the operation leads from any state the protocol can reach
  that allows it.** The state the write was first made in may no longer be in the set: a call made since, refused
  because the write was unresolved, moved the set and not the handle. Reading the retry as an ordinary call would report
  calls the runtime allows.
- **A retry that no reachable state allows is `CallOutOfOrder`**, since the write it repeats can't have been made.

## Alternatives

- **A second function for each write**, `JournalAppendRetry`. Every header would declare each write twice, and the
  description has one operation.
- **`NcRetry(handle)`, with no arguments.** Shorter, but `retryi` compares the call with the one it repeats, and that
  is what catches an app that retries something else.
- **The library retries by itself.** It would hide a wait the app asked to bound, and the deadline is the app's to spend.

## What it forecloses

- A retry through a pointer to a function. An operation of an import has no address in ncc.
- Building such a program with another compiler. As with `NC_IMPORT`, `Nc.h` gives other compilers no `NC_RETRY`.
- Looking an outcome up after *needs checking* was left open here, and is `NC_LOOK_UP`
  ([ADR-116](ADR-116-looking-an-outcome-up.md)).

## How it was checked

- `SplittableCallTests` compiles components, verifies them and runs them on the interpreter, with the test answering
  each `calli` and `retryi` where the instance would. It holds the slots of a call on a splittable interface, that a
  retry passes the same ones, and that an export is entered without the time to wait. Its last two tests run a whole
  instance (ADR-046): a retry loop until its write is resolved, and a retry with other bytes.
- `ProtocolCheckTests` has six more. With the retry's rule narrowed to the states in the set, three of them fail.
- On Linux, built with g++ 13 by a harness of the session: 517 tests of `NccCoreTests`, none failing, being every file
  but the mathematics, the preprocessor and the type table. MSVC, and the whole suite, are CI's.
