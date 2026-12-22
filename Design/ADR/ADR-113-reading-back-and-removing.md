# ADR-113 — Reading a stored record back, and removing a store

**Status:** taken by the session that built it, 2026-12-22, for package P40 of the
[build plan](../BuildPlan.md). It is for the owner to confirm.

## Context

The port handed a store's records over only while the store was opened. An owner that needs one later
has to keep all of them in memory, which holds the object store to 1 GiB. And a store could only grow:
the contract had no call to remove one, so nothing could copy what is worth keeping into a new store and
drop the old one, which P41 will do.

## Decision

### Reading back

- **A record has a place, a `RecordPlace`.** `Append` returns it, and `RecordRead` carries it while the store
  is opened. It stays the record's as long as the store exists. It is an opaque number: on Windows where
  the record begins in the file, in the simulation something else.
- **`ReadRecord` asks for a record by its place, and `RecordRead` answers**, in the order of the asking. It is
  an event because a disk has to be waited for. A record can be read back before it is durable, and
  having been read says nothing about that.
- **A record that is not whole is refused alone, with `RecordRefused`.** The fault is `Damaged`, or `Failed` if
  the platform could not read it. The store stays open, because what is appended to it is no worse for
  it. It won't open again once it is closed, by ADR-112, if the record was durable. The owner of the
  store decides whether to go on.
- **At most `STORE_READ_COUNT_MAX`, 64, are asked for and not yet given**, and one more is `Full`. The port
  reads the next one only when the last was taken, so at most one record waits in memory for each store.
  64 is chosen, not measured.
- **Reads take turns with writes on the store's thread.** A read waits for the batch and the flush before it,
  and a flush waits for one read at most.
- **On Windows it goes around the cache**, as recovery does, so it finds what the disk holds. A read that goes
  on where the last ended takes 1 MiB from the disk, and any other takes 64 KiB.

**A place is trusted.** The port checks that it lies in the store and that a whole record is there. A place
the port did not give could name bytes inside a record that look like one. A process that would do that
can already write anything it likes to its store.

### Removing

- **`RemoveStore` takes a name, and `StoreRemoved` says that the store is gone.** A store that does not exist
  is removed at once, so whoever does not know whether a removal finished asks again. The store has to be
  closed: a name this process has open is `Invalid`. A damaged store can be removed.
- **A crash before `StoreRemoved` leaves the store whole or gone, and after it the store stays gone.** What
  decides is one mark of 16 bytes in the file, made durable before anything else is touched. Part of a
  mark, which a crash can leave, is none. Making the file shorter comes after it, because nothing
  promises that a crash leaves a long file either cut or not. Part of a store would be a damaged one.
- **The file stays, 16 KiB long.** Deleting it would need a right that the object store's process does not
  have on the `Stores` folder, by ADR-035. If the store is opened again, the file is made an empty store. Its
  mark goes last, once the rest is durable.
- **If a crash comes after the mark and before the cut, the space is freed when the store is next opened or
  removed**, and not by itself. An owner that removes stores asks again for each that it does not expect,
  after a restart.
- **A file that does not begin as a store of this version is not removed**: `StoreFailed` with `Damaged`, and
  it is left alone. It may be anything.

### One set of tests for both ports

`Tests/PlatformTests/StoreContract.h` holds what the contract says of both calls, once.
`PlatformTests` runs it on real files, and `SimulatedPlatformTests` in 20 simulated orders. Until now the
two suites said the same things in two texts, "held together by hand"
([ADR-045](ADR-045-a-simulated-platform.md)). `SimulatedPlatformTests` includes that one header of the
other suite and links nothing of it.

## What it forecloses

- **Listing the stores there are.** An owner knows its stores by name. A file of a store that was removed
  and never used again stays, 16 KiB for each name.
- **Taking back a read.** Closing the store does it, for all of them.
- **Freeing part of a store.** It is copied into a new one, and removed as a whole.

## How it was checked

- **`StoreLogTests`** stop a removal, and then the opening after it, at each of their calls, on 600 simulated
  disks. The store is whole or empty each time, never something else, and empty for certain once the
  removal had answered. Leaving out the flush after the mark, or the one before the mark is cleared, made
  that test fail.
- **`Fuzz/StoreFuzz`** reads each record of each store it opens back, removes each file that can be, and
  requires an empty store afterwards. It found two faults: a removed store whose first page kept bytes of
  what had been there, and a removal mark written past the end of a file that was too short for it.
- **The shared tests** pass on both ports. On Windows the test harms a record through the port's own handle
  to the file, because the port lets nobody else write to it.
- **The Windows port's tests ran under Wine so far**, cross-compiled, and not yet on Windows. What a confined
  process may do is unchanged and was not run again.
