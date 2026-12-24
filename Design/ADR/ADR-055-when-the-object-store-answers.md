# ADR-055 — When the object store answers, and what it does when storage fails

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.
[ADR-114](ADR-114-the-store-is-written-anew.md) changes what an answer rests on, which is a receipt and no count of
records, and gives up a copy of the store that fails while it is written, without ending.

## Context

A write counts once it survives a crash. A flush takes milliseconds, and calls arrive meanwhile.
[Objects.md](../Objects.md#durability) says that a store whose durable write failed is opened again and that the flush
is not repeated. It leaves open what the next call is judged against while a flush is out, and what callers are told when
it fails.

## Decision

### Judged at once, answered when durable

- **A commit is in the index as soon as it is accepted**, so the next one is judged against it. Two writers of one lock
  are put in order without waiting for the disk.
- **Nobody is told anything before it is durable.** An answer waits until every record that was accepted when it was
  made is durable. **That holds for reads too**: one that saw a head a crash can still take back would have shown a
  state that never was. It holds for refusals, which name heads and a chain's end.
- **One flush is out at a time.** What is accepted meanwhile shares the next one, so a slow disk makes larger groups
  and not a longer queue of flushes. Answers go out in the order they were made.
- **At most 64 MiB is accepted and not yet handed to the port.** A write above that is told *busy*, and nothing of it
  was taken.

### A failure of the store is the end of the process

**When the byte store fails, the object store answers nobody and ends.** The launcher then starts the installation's
services again ([ADR-057](ADR-057-what-is-started-again.md)), and the new process reads what is durable.
Opening the store again within the process would need a second path that takes everything accepted and not durable out of
the index, and out of what the broker and the runtime concluded from it. That path would run once in years. This one is the
path of every crash, and is tested as such.

The callers see their channel close, which is *timed out* for a call that was sent: the effect may have happened, and the
intent says so when it is asked again.

**A store that no start can help stops the installation.** That is one the port finds damaged
([ADR-112](ADR-112-a-damaged-store-is-refused.md)), or one with a record that this build can't read or that does not fit.
The process answers nothing, writes nothing, says on the console what is wrong, and ends with a status that the launcher
knows and does not start again for. It guesses at nothing and repairs nothing: a record may be a later version's, and a
damaged store may still be put back from a copy.

| Status | Why it ended | Started again |
|---|---|---|
| 0 | It was asked to stop, and everything accepted is durable | |
| 1 | It was not started as a service is | yes |
| 2 | The byte store failed in another way | yes |
| 100 | The port says that the byte store is damaged | no |
| 101 | A record in it is not one this build wrote | no |

### Before the store has been read

Calls wait until every record has been read, and are then answered. There is no answer from half an index.

### No loop waits

The process returns to the port after each event. What waits is a list of answers with the number of records each
rests on.

## What this asks of the broker

- **One commit on this device's chain at a time.** The IPC lets a small record overtake a large one
  ([ADR-044](ADR-044-the-ipc-between-the-processes.md)), so the second of two commits sent together may arrive first, and
  is refused because its number is not the next.
- **After a restart it reads the end of its chain from the store** and trusts nothing it remembered. A number it gave
  before the crash is used if the store has it, and free otherwise. Nothing signed with it may have been sent before the
  answer came.

## How it was tested

On the simulated platform ([ADR-045](ADR-045-a-simulated-platform.md)), with the store as a process and a broker and a
runtime that write through it:

- **Switched off after every step** of a run, in three orders of events. After each, the store is opened again: every
  change has its manifest and chunks, every effect its intent, every chain goes on without a gap, and everything that was
  answered is there.
- **Every prefix of the records** a run wrote is a whole store by the same check.
- **A byte store whose flushes fail three times in ten**, over 40 seeds: nothing that was answered is lost.
- **Three defects put in by hand** were each caught by these: answering before the record is durable, writing the commit
  before its manifests, and answering a read at once.

The suite ran under g++ with AddressSanitizer and UndefinedBehaviorSanitizer. The real port and MSVC run in CI only, and
no test cut the power of a machine. Nothing was measured, the size of 64 MiB included.

## What this forecloses

- **A read that is faster than a flush** while writes are under way. If that hurts, a read could wait only for what it saw.
- **A failing disk that takes down one service.** It takes down the installation's services together, instances included.
- **A store that repairs itself.** A damaged one has to be put back from a copy or removed by somebody.
- **Being certain that nothing was lost.** Damage to the last flushed records can look like a torn end, and the port then
  cuts them (ADR-112). What is left reads as a whole, older store, and the object store does not notice.
