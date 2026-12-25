# ADR-054 — What the object store keeps, and what it judges

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.
The records are permanent from the first store that is kept. Three later records change it:
[ADR-077](ADR-077-who-decides-after-a-removal.md) has the store take an heir's writes,
[ADR-114](ADR-114-the-store-is-written-anew.md) has it written anew under a second name, and
[ADR-115](ADR-115-forgetting-served-intents.md) lets it forget a served intent.

## Context

[Objects.md](../Objects.md#durability) asks that an effect and its intent are there together or not at all, and that no
change refers to a chunk that isn't stored. The port keeps an order within one byte store and none between two, takes
records of at most 4 MiB, and handed them back only when the store was opened
([ADR-025](ADR-025-the-platform-contract.md), [ADR-035](ADR-035-byte-stores-on-windows.md)).

## Decision

### The records

- **There is one byte store, `Objects`**, or `Objects2` after the store was written anew (ADR-114). With a second one
  for chunks, a crash could keep a change and lose the chunk it refers to, although the chunk was written first.
- **A record is a piece of an item or a commit** (`Encoding/StoreRecord.h`). An item is a chunk, a manifest, a
  component, an epoch's record or a key grant ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)),
  named by its hash. One larger than a record is several pieces with nothing in between. An item whose last piece is
  missing is not there.
- **A commit is one record, so it is there whole or not at all.** It is a list of entries, each after those it rests on:
  a change, a key event, a credential, signatures, a link of a chain, a served intent, a kept value of the broker's or
  the runtime's, or a drop of key events, which goes alone. A commit that does not fit in a record is refused, and never cut in two.
- **The head is not stored.** The heads of an object are the changes that nothing here follows, so the changes give
  them. A head in the record would say the same a second time, and could say something else.
- **A manifest is an item, written before the commit.** A crash in between leaves a manifest that nothing names, as it
  can leave a chunk that nothing names. Both do no harm and take room.

### What the store judges

**It judges whether a commit fits with what is here, and not whether anyone was allowed to make it.** That everything a
commit names is here, that names are the hashes of the bytes, that a manifest is its change's, and that a chain goes on
from its end. Whether a signature holds, a signer had the authority or a change counts is the identity broker's to say,
which has the keys, the log and the rules ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md)).

A commit is judged whole before any of it is taken. There are two ways to come in:

| | This device makes it now | It is settled: from another device, or read again after a restart |
|---|---|---|
| Place on the chain | The next number, after the end of the line | Any. Gaps are filled later, and of two entries with one number both are kept |
| An object that one device decides, or only one writes | Follows exactly the present heads, and the creation names this device | Not asked |
| What is here already | Refused, for an intent; otherwise passed over | Passed over |

- **A refusal has used no number.** It carries the present end of the chain, the heads and the served intent that was
  known, so that the broker goes on from there with no second question.
- **What a signature is over is the link** for an item with a place on a chain
  ([ADR-043](ADR-043-the-canonical-encodings.md)), and the name for a key event or a credential without one.
- **A key event or a credential comes with its signatures in the same commit, or is refused.** A change is taken without
  its signature, because one signature covers the links before it too.

### An heir was refused at first

The store takes the deciding device from the object's creation. After a removal that names an heir, the heir decides,
and which entries are in order depends on the key-event log. The store does not judge that log, so **it refused the
heir's writes** as *not decided here*. Since ADR-077 the broker states the head with each such write, by its rules, and
the store takes it. Without that statement it still refuses.

### What is in memory

Places and sizes of items, and all of what commits bring, 1 GiB of it at most. This was all of the store, with the bytes
of its items, until [ADR-080](ADR-080-the-index-holds-places-and-not-bytes.md).

A store that is full refuses with *not committed* and the detail *no room*, and goes on answering reads.

### Key events are dropped when the rules leave them out

The rules leave out events that are void or say no more than another
([ADR-033](ADR-033-frontiers-in-layers.md)), so that a flood of them can't fill the log. The broker judges that, and
names them to the store.

- **A drop is a commit of its own.** What is dropped together may rest on each other. If an event that stays rests on one
  that would go, all of it is refused. A name that isn't here is passed over.
- **A drop names what it was judged by**, and is refused while that is not here. Otherwise a crash could keep the drop and
  lose the event that caused it.
- **The event and its signatures leave the store, and the list of key events with them.** One that counts again later is
  taken again, at the end of the list, and so after what it rests on.
- **A suspension's link stays on its signer's chain**, because what follows it can't be checked without it. So does its
  signature, while it is the last one on that chain.
- **A store that is full takes a drop too.**

**This bounds the log and not the file.** The bytes that were written stay on disk until the store is written anew
([ADR-114](ADR-114-the-store-is-written-anew.md)). A stolen
device that signs one suspension after another leaves a link in memory for each, counted at 512 bytes, until it is removed.

### Chunks are dropped by a cache device's store alone

Two entries, each alone in its commit: one says that this store is a cache device's, and one names up to 4,096 chunks that
are no longer here ([ADR-117](ADR-117-what-a-cache-device-keeps.md)). The second is refused, and the store does not open,
where the first does not stand before it.

### Nothing else is thrown away

- **A store only grows.** Values that were replaced, items that nothing names and the pieces a crash cut off stay, until
  the store is copied to a new one without them and removed (ADR-114).
- **A served intent is forgotten when the runtime says so.** Its end is judged against the broker's time, which the store
  does not have (`Rules/Intent.h`). The runtime asks once a day, thirty days after the end and the skew, and the store
  keeps the latest end it forgot durably (ADR-115).

## How it was tested

- `Tests/ObjectStoreCoreTests` takes each rule above and breaks it alone, with fixture records and no real key.
- `Tests/EncodingTests` holds a sample of every entry against `Build/EncodingSamples.py`, a writer that shares no code
  with `Encoding/`. `Fuzz/EncodingFuzz` runs the reader of these records with the others.

## What this forecloses

- **A part of a commit.** Whatever must be true together has to fit in 4 MiB, reply and kept values included.
- **A second process that reads the store**, because the index is in this one and the port lets one open it.
- **Another reader of `Objects` that skips what it does not know.** An entry of an unknown kind is an unknown
  version, and the store is then left as it is ([ADR-055](ADR-055-when-the-object-store-answers.md)).

## What is left open

- Records of a key epoch and wraps handed out later are kept since P20, as items on their signer's chain. The store
  refuses a version that names an epoch it does not hold, and a chunk that is not sealed
  ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)).
- Sync is in [ADR-062](ADR-062-what-object-stores-say-to-each-other.md) and
  [ADR-063](ADR-063-how-a-sync-round-runs.md).
