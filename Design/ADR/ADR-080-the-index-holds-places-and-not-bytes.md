# ADR-080 — The object store's index holds places and not bytes

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P24). It replaces *All of it is in memory* in [ADR-054](ADR-054-what-the-object-store-keeps.md).

## Context

The object store held the bytes of everything in memory, 1 GiB at most, because the port could not read a record back.
It can now ([ADR-113](ADR-113-reading-back-and-removing.md)). A photo library or a build tree is larger than that, and
its bytes are of no use to the store: it judges names and sizes.

## Decision

### What stays in memory

**Of an item, a chunk, manifest, component, epoch's record or key grant, the index holds where it is and how large it
is.** Its pieces are whole records one after another, so the number of the first record says where all of them are. The
storage keeps the port's place of every record beside it, 8 bytes each.

**Of a manifest it also holds what a commit is judged by:** its object, device, number and type, and the names of its chunks
and epochs, each once. So a commit is judged, a store opened and another store's question answered without reading a
manifest back.

**Everything a commit brings stays in memory**: changes, key events, credentials, signatures, links, served intents
and kept values. They are small and are asked for at every turn.

| What | Counts for | |
|---|---|---|
| An item, whatever its size | 192 bytes | measured on Linux with g++ 13: 96 on the heap for a chunk, and 8 for its place |
| A manifest, beside that | 256 bytes, and 32 for each chunk and epoch it names | estimated |
| An epoch's record or a key grant, beside that | 512 bytes | estimated; they are found by three more names |
| A link of a chain | 512 bytes | as before |
| What a commit brings | its bytes | as before |

The index takes 1 GiB of these. That is 4.8 million items that one version each names,
or 4.8 TB in chunks of 1 MiB. **What fills it first is signed changes**: one commit with its signature is about 4 KB, so
some 250,000 of them. Signatures that a later one covers are not dropped: P41 left them, because it was not shown that a peer far behind can
do without them ([ADR-114](ADR-114-the-store-is-written-anew.md)). **A large blob that changes often fills it
too**: every version names all of its chunks, so one of 10,000 chunks takes 320 KB for each version. **All old versions
stay for now.** The owner decided on 2026-12-23 that they are kept for 90 days ([Objects.md](../Objects.md#deferred));
P41 drops none (ADR-114), and what does is P49.

A store that is full still opens. What it counts when a record is read again can differ from what it counted when the
record was written, so reading again may pass the bound by an eighth. Before this, a store that was filled with links
to its last byte did not open again.

### An answer is made in passes

**An answer that needs an item's bytes asks for them, and is made again from the start once they have come.** What was read
is kept for that answer alone (`ObjectStoreCore/ItemReading.h`). An item never changes, so what was read stays right, and
everything else is taken from the index as it is in the last pass. An answer that changes the store needs no item, so
nothing is done twice.

**Reads are served one after another.** So the memory for them is one answer's, 16 MiB at most, however many are asked.
Calls that need no item are not held up by them: a commit made after a read was asked can be answered before it.

**Every answer still waits until what it rests on is durable** ([ADR-055](ADR-055-when-the-object-store-answers.md)). An
item can be read before it is durable, from memory while the port has not taken it, and the answer that carries it waits
all the same.

### An item that can't be read back ends the store

**The store answers nobody and ends**, with *damaged* where the record is not whole and as a failure of the port
otherwise. It would not open again by [ADR-112](ADR-112-a-damaged-store-is-refused.md), and going on would mean telling
other devices that it holds what it does not. Telling the runtime *not available offline* and taking the item from
another device would be kinder. It needs a store that can be repaired, which nobody has built.

## What a start costs

**Opening reads the whole file and hashes every item**, as before. Taking the records again ran at about 260 to 290 MiB
a second on one thread of a cloud machine, with g++ at `-O2`, without the disk. So 100 GiB take six minutes or more,
and nothing is answered until then.

Two things would mend it, and neither is here: the port handing over only the head of a large record, or an index that is
stored beside the file and checked against its end. P41 copies what is kept into a new store (ADR-114) and left the second out:
it was not shown safe. Until then a store is as large as the wait that its owner accepts.

## What this leaves open

- The file only grows until the store is written anew (ADR-114), which drops what the index no longer holds. Old versions
  and their chunks are not among that.
- A disk that is full ends the service, which the launcher starts again, as before.
- An item is read whole for one component or chunk. 16 MiB is the most an item has.

## How it was tested

On Linux with g++ 13, AddressSanitizer and UndefinedBehaviorSanitizer. MSVC runs in CI.

- `Tests/ObjectStoreCoreTests/LargeStoreTests.cpp`: a store with an index of 64 KiB takes more than twenty times that,
  is switched off, opens and reads all of it back. One that was filled opens again. A record that is damaged while the
  store is open ends it, unanswered. Items are read before the port has them and after, more at once than the port takes.
- `SyncConvergenceTests`: two stores each larger than their index exchange everything through loss and crashes.
- `CrashTests` cut the power at every step of a script that also reads items, and what was answered is there.
- `ItemReadingTests`: pieces that come in any part, and a record that is not what the index says.
