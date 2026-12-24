# ADR-114 — The object store is written anew under its other name

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P41). It changes [ADR-054](ADR-054-what-the-object-store-keeps.md) (the store has two names, and four more kinds of entry)
and [ADR-055](ADR-055-when-the-object-store-answers.md) (a receipt is no count of records), and corrects a sentence each in
[ADR-080](ADR-080-the-index-holds-places-and-not-bytes.md) and [ADR-117](ADR-117-what-a-cache-device-keeps.md).

## Context

The store's file only grew. A value that was replaced, a key event that was dropped, a chunk that gave way on a cache
device and an item that a crash cut off all stayed on the disk. The port can't rename a store or cut one in the middle; it
can open a second one, and remove one ([ADR-113](ADR-113-reading-back-and-removing.md)).

## Decision

### What is written

**The store has two names, `Objects` and `Objects2`, and is under one of them.** When enough of it is of no use, everything
of use is written under the other name, and the old store is removed. The next time it goes the other way.

**The new store is written from the index, and not from the old records.** The index holds everything a commit ever
brought that still counts, so what it does not hold is not written: that is the whole rule for what goes. Items are read
from the old store, held against the names they have, and written in the order they stood in. Then the index writes what
it holds beside items as commits that another index takes to hold the same (`ObjectStoreCore/IndexRecords.h`): links,
credentials and key events in the order of their lists (ADR-062), every object's changes in the order they came, the
other signatures, served intents and kept values.

What goes:

- a kept value that was replaced or forgotten, and a served intent that was forgotten (ADR-115);
- a key event that was dropped, and its signatures unless they are the last on their chain (ADR-054). Its link stays;
- a chunk that a cache device dropped;
- an item that a crash cut off before its last piece;
- signatures that a later record for the same subject replaced;
- **a chunk that no change names, unless it was stored or stored again while this process had the store.** A program stores
  its chunks first and names them in the commit that follows. So a chunk has to be named, or stored again, in the life of
  the process it was stored with. Storing one again that is still there costs nothing. P47, which lets an app write large
  content, has to keep to this.

What stays, though one could ask: **every version of every object, with all its chunks.** The owner decided on
2026-12-23 that history is kept for 90 days ([Objects.md](../Objects.md#deferred)); dropping it is P49. Nothing in this
package drops a version. Signatures that a later one on the same chain covers stay too: whether a peer that is far
behind can still check what it is sent without them was not shown, so they are not touched. An epoch's record, a key
grant or a manifest that nothing names stays as well.

### Two entries make a copy a store

- **`CopyBegunEntry { generation }` is the first record of a copy.** The generation is one more than that of the store it is
  written from; a store that was never written anew has none and counts as 0.
- **`CopyWholeEntry { generation, recordCount }` is written last**, once the index of the copy holds what the store's index
  holds. That is checked, part by part, before it is written. A copy that would differ is given up and removed, and the
  store goes on as it is.
- Until the second follows the first, the records are **half a copy, which no start takes for a store**.
- Either stands only where a copy has it. Anywhere else the store is one this build can't take (status 101). Nobody can
  commit one.
- `ChainSignaturesKeptEntry { subjects }` says which signatures are kept for their chains though their key events are gone.
  A drop said that before, and drops are not copied.

Each is the only entry of its commit. They are kinds 11, 12 and 13 of a store entry, at version 1, which changes in place
while nothing real is stored.

### The steps, and what a crash leaves

1. The chunks that changes name are marked, once in the life of a process. Nothing is written.
2. The other name is opened and has to be empty. Its first record begins the copy.
3. Items are copied. **Commits go on meanwhile**, into the store as ever.
4. **Then nothing is taken.** The items that came meanwhile are copied, then what the index holds beside items. Calls that
   arrive wait, reads as well, so that each is answered after the writes before it.
5. Once the old store holds everything durably, the last record is written to the copy and made durable. **Now there are
   two whole stores that hold the same**, and the copy is the store.
6. The old store is removed. **Only then is anything taken again.**

A crash before step 5 leaves the store and half a copy, which the next start removes. A crash after it leaves two whole
stores or one. Up to step 5 a copy can be given up, and is: when its store fails or the disk has no room for both, when it
stands still for two minutes, or when step 4 takes more than a minute. From step 5 on a failure ends the process, and the
next start decides.

**Only one of the two ever takes records, and the other is whole only when it holds the same.** That is why step 5 waits for
the old store and step 6 comes before anything else.

### Which of the two a start takes

Both names are opened and read.

| Under the two names | The store |
|---|---|
| Nothing and nothing | `Objects`, empty |
| A whole store, and nothing | The whole one |
| A whole store, and half a copy of it | The whole one. The half is removed before anything is taken |
| Two whole stores, one written from the other | The one that was written last. The other is removed before anything is taken |
| Half a copy, and nothing or another half | None: status 101, nothing is changed |
| Two stores that were not made from each other | None: status 101, nothing is changed |
| **A damaged store, whatever is beside it** | **None: status 100, nothing is changed** (ADR-112) |

**A damaged store is never passed over for the other one.** Beside half a copy this is the case the plan names: the store
is damaged, and the copy does not hold all of it. Beside a whole store the whole one does hold everything, by the rule
above. It is still not opened, because the owner decided that a damaged store is not, and the line on the console says
that the whole one lacks nothing and that removing the damaged one is safe. **Opening it without a person would be a
change to that decision, and is the owner's.**

### When

A store is written anew when it has at least 64 MiB and at least half of it is of no use. What is of use is estimated from
the index, a little too high. After a store was written anew, or could not be, it has to grow by a quarter before it is
tried again. The numbers are `RewriteRule`'s, and chosen, not measured.

### What else changes

- **A receipt is no count of records** (ADR-055), since the new store has fewer. It never goes down, and everything that
  was answered stays durable across the change.
- **Every item is in another place afterwards.** A read that was under way is begun again. Nothing of the new store was read
  back, so what is *ready offline* (ADR-117) is read back once more before it is called that.
- An object's use was remembered by the order of its versions in the file; after this, an object that was not used in this
  life of the process gives way in the order of the copy.

## What was tested

`Tests/ObjectStoreCoreTests`: an index that writes itself and is taken again holds the same; every row of the table above;
a store that is written anew holds what one that never was holds, and answers the same after a start; **the machine is
switched off after every step of a script whose store is written anew several times while commits come in, in two orders,
and each time one whole store opens with all that anybody was told**; two whole stores are held to hold the same wherever a
test finds two; the hardest sync tests run with stores that are written anew whenever they grow by a tenth, with machines
going down, among them the ones with dropped key events and with a cache device's chunks. A copy whose store fails is given
up, and the store goes on.

Two faults of this package were found by these tests and are closed: an object's epochs were listed in another order after
a copy, and the old store was not made durable before the copy was called whole.

## What this leaves open

- **How long nothing is taken was measured through the simulated port only**: 2.0 s for an index of 96 MB (60,000 signed
  changes), at `-O2`, where filling the same store took as long. On a disk it is the disk's speed for what the index
  holds, at most 1 GiB. Calls wait that long, and one whose caller waits no longer is refused.
- **Memory doubles for the index while a copy is written.** The copy has an index of its own until it is the store.
- **The disk has to hold both.** If it can't, the copy is given up, and the store grows until something else makes room.
  Nothing tells a person yet but a line on the console.
- **A start still reads and hashes the whole file** (ADR-080). A stored index was to come with this package and does not:
  an index that is read and not made again has to be bound to the exact records it was made from, also after a crash that
  cut the file's end, and a wrong one would be believed. That was not shown safe in the time there was, so it is left out.
  A store that was written anew is smaller, which is all the help a start gets.
- **Chunks that nothing names do not make a store due.** They go when it is written anew for another reason.
- **A copy that would differ from its store is given up every time**, and such a store is never made smaller. One case is
  known and not closed: signatures for one subject that were replaced by a record with fewer key groups. Every case shows
  as a line on the console, and the tests hold that none occurs in what they do.
- **Old versions, and signatures that later ones cover**: see above. Both are the larger part of what a busy store holds.
- The store notices nothing if somebody puts an older whole store under the other name by hand, as it notices no store
  that was cut back (ADR-054).
