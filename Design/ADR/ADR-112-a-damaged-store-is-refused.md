# ADR-112 — A damaged store is refused, and a torn one is not

**Status:** that a store with a damaged record refuses to open is the owner's decision, 2026-12-22. How
the two are told apart was chosen by the session that built it, and is for the owner to confirm. It
corrects [ADR-025](ADR-025-the-platform-contract.md) and
[ADR-035](ADR-035-byte-stores-on-windows.md) in the places listed at the end.

## Context

A record that is not whole can mean two things. A crash cut a write short, which is normal: the record
was never reported durable, and what is left of it has to go. Or the disk lost something it had said it
kept. Until now both ended the store at that record. One damaged byte early in a store cut off every
later record, durable ones included, and the store opened as if nothing had happened.

The owner decided that damage is refused, and that a normal loss of power must never leave a store that
does not open. So the port has to tell the two apart, and where it can't, it has to take the harmless
one.

## Decision

### Telling them apart

**The file says how far its records are durable.** A *durable mark* holds where the durable records end,
how many they are, and a CRC-32C of both. It is written after a flush has succeeded, and never before. So
whatever a crash leaves of a mark, the records it counts are on the disk.

- **A record that is not whole and begins before that end is damage.** The store is refused with
  `StoreFailed` and the new fault `Damaged`, and nothing in the file is changed. So is a file that is
  shorter than its mark says, and a mark that does not match the records it counts.
- **A record that is not whole and begins at that end or after it is what a crash leaves.** It ends the
  store and is cut, as before.

**There are two marks, each in a page of its own, and the one that reaches less far is written over.**
Only one is written between two flushes, so a crash can harm one and never both. One harmed mark is
ignored. Two are damage.

**`StoreDurable` does not wait for the mark.** The mark is written after the event is on its way, by the
same thread, and before anything else is written. Opening a store writes one too, after the flush that
opening always makes.

**A sector that no longer reads counts as a record that is not whole**, on whichever side of the end it
is. A disk may report a write that lost its power that way, and it must not keep a store shut. Any other
failed read is still a failure, `Failed`, and says nothing about the store.

**A file that is not a store this build can read is `Damaged` as well**, where it was `Failed`. For
whoever opens it the two are alike: trying again is of no use, and it takes a person.

### The file, version 2

| Bytes from | What |
|---|---|
| 0 | `NCSTORE\0`, the version, 2, as a little-endian `u32`, and a zero `u32` |
| 4096 and 8192 | A mark each: the end as a little-endian `u64`, the count as a `u64`, and the CRC-32C of the two as a `u32` |
| 12288 | The removal mark of [ADR-113](ADR-113-reading-back-and-removing.md), or zeros |
| 16384 | The records, framed as in ADR-025 |

Everything between is zero. A version 1 file is refused. None exists outside a developer's machine: the
storage row landed on the day this was written.

### What cannot be told apart

In each of these the store opens, and the records are gone.

- **Damage to the last records made durable, when the mark for them is missing too.** The process or the
  machine stopped after a flush and before the mark that followed it, or the disk lost that mark as
  well. Then the mark before it counts, and what one flush made durable looks unfinished.
- **Damage to records that were read when the store was opened and never flushed before.** Nobody was
  told that they were durable.
- **Several writes that were not finished.** A crash may leave a later record whole and an earlier one
  not. Everything from the first on is cut, and `cutBytes` says how much. Whole records after a bad one
  are therefore no sign of damage.
- **A file that lost all its bytes or its length**, and is empty or zero up to where records begin. It
  looks like a store that was never finished being made, and becomes an empty one. The port knows
  nothing of a store but its file. An owner that knows its store can't be empty has to say so itself.

In the other direction, **a disk that reports a flush before it has made one** can keep the mark and lose
the records. The store is refused then. It did lose records that were reported durable, so that is what
the owner asked for, but the cause is the disk or a virtual machine's host and not damage. The same
disk broke ADR-035's promises already.

## What was considered

- **The length of what is cut.** Only so much can be waiting to be written, so a longer cut is damage. It
  needs no change to the file. But every store smaller than that would never be refused, and nearly
  every store starts that way.
- **Looking for whole records after the bad one.** A crash leaves those too. A store would refuse to open
  after an ordinary loss of power.
- **A mark among the records, after each flush.** A reader that meets a bad record would have to search
  the rest of the file for one, and bytes inside a record could pass for it.
- **Waiting for the mark before `StoreDurable`**, with a second flush. It closes the first gap above, and
  adds a flush to every durable write that somebody waits for.

## What it costs

One more small write to the disk after each flush, which nobody waits for unless more work follows at
once. How much that is on a real disk has not been measured. A store with no records takes 16 KiB.

## What it forecloses

- **An installation that goes on with a damaged store.** The object store does not open, so the
  installation does not start. Nothing here repairs a store. A person puts back a copy, or removes it.
- **Learning which record is damaged.** `Damaged` says that one is. The records before it have arrived by
  then, and may not be acted on, because `StoreOpened` never comes.

## What this corrects

- ADR-025, "Storage": the version, where the records begin, and "the first one whose … ends the store
  there". Its "What this forecloses" said that damage in the middle can't be told from a torn end.
- ADR-035: a file this build can't read is `Damaged` and not `Failed`; a file being made is as long as an
  empty store and not as its header; and "Surviving damage in the middle" no longer holds.

## How it was checked

- **`StoreLogTests`, on a simulated disk.** Each byte of the durable records is changed, one at a time, is
  made unreadable, and is cut off with all that follows. Each time the store is refused and the file is as
  it was. 400 stores live through 25 crashes each, some of the process alone, and none is ever taken for
  damaged. That disk leaves unreadable sectors only where a test puts them, and not in a crash.
- **Faults put in, one at a time:** a mark written over the newer one, damage not refused, no flush before
  a mark, and a crash's end taken for damage. Each made two or more tests fail.
- **`Fuzz/StoreFuzz`** changes the last byte of every file that opens, and requires that it is refused.
- **On the real port**, a file one byte shorter than it was is refused and left alone. That a real disk
  reports a bad sector with one of the four errors the port takes for damage was read in Windows's list
  of errors and never seen.
- **Nobody cut the power of a real machine.**
