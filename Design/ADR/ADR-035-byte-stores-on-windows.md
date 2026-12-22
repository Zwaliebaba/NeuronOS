# ADR-035 — Byte stores: what is durable, and in which order

**Status:** taken by the session that wrote the storage row, 2026-12-22, under the owner's request to
build the whole design without pausing. It is for the owner to confirm. It fills in what
[ADR-025](ADR-025-the-platform-contract.md) left open about storage, and corrects it in the places
listed under "What this corrects". [ADR-112](ADR-112-a-damaged-store-is-refused.md) corrects it in
turn, about damage and about a file this build can't read, and
[ADR-113](ADR-113-reading-back-and-removing.md) adds reading back and removing.

## Context

ADR-025 fixes the shape of a store: one file that only grows, records framed with a length and a
CRC-32C, a torn end cut when the store is opened, and `StoreDurable` after a flush.
[Objects.md](../Objects.md#durability) builds on it: chunks first, then one record that moves the
head, and "a durable write that fails is a crash of that store". Everything about objects and
commitment assumes that a record reported durable is there after any crash, and that no record is
there without those before it.

Written that way, the contract leaves room for four defects that no ordinary test shows, because a
test's disk keeps what it was given:

1. **A record that was read but is not on the disk.** When a process ends without the machine
   stopping, what it wrote and never flushed is still in the platform's cache. The next process
   reads it, and a loss of power after that takes it away again.
2. **An old record that comes back.** If the cut of a torn end can still be undone by a crash, a
   new record written over the torn one can end exactly where an old whole one begins, and the old
   one is then read as if it followed.
3. **A write that failed where nobody was told.** The platform's cache writes in its own time. A
   write it fails to make after `WriteFile` has succeeded is reported to no call that is certain to
   be made, and a later flush may find nothing left to write and succeed.
4. **A recovery from memory.** After such a failure the cache may still hold what the disk does
   not, so a store read through it looks whole.

## Decision

### The order

- **Opening a store always ends with a flush, before `StoreOpened`**, whether or not anything was
  cut. So every record it counts is durable, and until it arrives a record that was read may still
  be lost. This answers 1 and 2.
- **A flush that failed is never repeated.** After any failure the store does nothing more to its
  file: it is closed, `StoreFailed` follows, and the store is opened again from the file.
- **A read that fails is not the end of the store.** Only bytes that were read and are no whole
  record are cut. A disk that does not answer ends in `StoreFailed`, with the file left as it is.
- **A new file's header is durable before its store takes a record**, by the same flush. So a file
  no longer than its header, each byte of which is the header's or still zero, is one a crash
  interrupted, and is made again. Any other file that does not begin with the header is not a store
  this build can read: `StoreFailed` with `Failed`, and nothing in it is changed. (ADR-112: with
  `Damaged`, and the same holds for all 16 KiB of an empty store.)

### On Windows

- **Each open store has a thread of its own, and everything done to the file is done there**, one
  thing after another and not overlapped. Microsoft documents that a write to an overlapped file
  may still block its caller, and names a write that makes the file longer as one that does. Every
  write here is one of those, so overlapped writes would have made the process's own thread wait.
- **Writes use `FILE_FLAG_WRITE_THROUGH`**, and `FlushFileBuffers` follows them. A write the disk
  refuses then fails in the `WriteFile` that made it, which answers 3. It costs a trip to the disk
  for each write, so waiting records are written together, up to 1 MiB at a time.
- **Recovery reads with `FILE_FLAG_NO_BUFFERING`**, through a second handle, which answers 4.
- **The first handle allows others to read and not to write.** That is what lets the second one
  in, and it keeps a second store off the file.
- **A store named `Chunks` is `Stores\store-_chunks.ncstore`** in the installation. Windows takes
  two names that differ only in case for one, and keeps names such as `NUL` for devices whatever
  extension follows. The prefix and the marked capitals keep both out of the contract.

### The contract

- **`StoreWritable`** is added. `Append` could answer `Full` and nothing said when to try again,
  the gap `ConsoleWritable` closed for the console. It comes once a record of the largest size fits.
- **One `StoreDurable` may answer several flushes**, and a flush with nothing new is answered too.
- **At most `STORE_COUNT_MAX`, 16, stores are open in a process**, because each has a thread and up
  to 16 MiB waiting. It is chosen, not measured. A store that was closed counts until it has let go
  of its file.
- **`CloseStore` promises nothing about what was not yet durable.** The Windows port writes it and
  does not flush. What is found later is always the records in order up to some point.
- **Faults.** A name this process has open is `Invalid`. One another process has open ends in
  `StoreFailed` with `Failed`. A full disk is `Exhausted`. A process started without the storage
  grant is `Denied`, before the platform is asked.

### The grant

- **A program started with the storage grant gets an entry on the `Stores` folder** for its
  AppContainer: list, make files, read and write, and neither delete nor change the access list.
  The folder's path reaches it in the start-up record, which is version 2 for that reason.
- **Starting the same program without the grant takes the entry away.** The entry belongs to the
  program and not to one process, so without this a grant once given would never end. A program
  that ran with and without the grant at the same time would lose it for both; the launcher gives
  each program one row, so none does.

### Where the code is

`Platform/StoreLog.h` holds the framing and the order. It names no platform, and works on a
`Platform/StoreFile.h`, which has five calls: size, read, write, cut and flush. The next port writes
those five. The split exists so that the order can be tested on a disk that misbehaves.

## What this corrects in ADR-025

- The file is not opened "for appending only", because cutting needs the right to write. It is not
  overlapped, and it is shared with readers.
- "Everything from it to the end is cut off and flushed": the flush happens with nothing cut too.

## What it rests on

- **That a flush is a flush.** `FlushFileBuffers` has to reach the disk's own medium. A disk that
  answers before it has, or a virtual machine whose host does, loses what it said it kept.
- **NTFS.** That a file's making is durable once the file has been flushed, and that bytes the file
  is long enough for and that were never written read as zeros. A store on another file system has
  not been considered.
- **No test cut the power of a real machine.** The order is tested on a simulated disk, and the
  Windows calls only with processes that end.

## What it forecloses

- **Removing a store**, until ADR-113 added it.
- **Surviving damage in the middle.** (No longer so: ADR-112 refuses such a store.) As ADR-025 decided, the first bad record ends the store. One
  damaged byte early in a large store therefore cuts off every record after it, durable ones
  included, and the cut is made before the store's owner hears of it. `cutBytes` says how much
  went. A torn end is never longer than what can be waiting, so a cut far larger than that is
  damage, and a port could refuse to make it. That is a change to the contract, and the owner's.
- **A store that closes while its disk hangs.** Closing the port waits for each store's thread.

## How it was checked

- **`StoreLogTests`** run the log on `SimulatedDisk`, which keeps any part of what was not
  flushed, in any order and down to single bytes, at any length the file had since the last flush.
  400 stores each live through 25 crashes, at a call picked beforehand: while being made,
  recovered, written and flushed. Four defects were put in, one at a time: no flush on opening, no
  cut, no CRC and no remaking of an unfinished file. Each made at least two tests fail, the crash
  test among them.
- **`StoreTests`** run the real port on real files. `PortProbe`, confined and granted storage, is
  stopped three times in the middle of writing, and every record it was told was durable is there.
  The same program is refused the folder without the grant, before and after having had it.
- **`Fuzz/StoreFuzz`** opens made-up files. Every byte of one it accepts is in a record or was cut,
  and opening it again gives the same records and cuts nothing.
