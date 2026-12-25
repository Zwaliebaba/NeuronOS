# ADR-117 — What a cache device keeps, and when a task is ready offline

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P24). It changes one sentence of [ADR-063](ADR-063-how-a-sync-round-runs.md): on a cache device a store may hold
a change without the chunks of its version.

## Context

[Objects.md](../Objects.md#where-data-lives) gives devices three roles, and every store kept everything. A phone can't. The
same section promises that a chunk is fetched by hash from any device that has it, that a request which nobody can answer
ends as *not available offline* and never hangs, that pinning has a budget, and that *ready offline* is verified and not
hoped. It does not say what a cache device may drop, or how it knows that somebody else still has it.

## Decision

### Fetching one item

**A read of something that is not here asks the other devices for it, and is answered when it has come or when each of them
was tried.** The store asks through the broker, as a sync round does and beside it, with the same question (ADR-062, *fetch
items*). Nothing new goes over the network.

- **Any device can go on where another stopped.** An item comes in pieces, and a question names the place to start at. A
  device that goes away half way costs the piece that was under way.
- **Nothing is kept until the whole has the hash it is named by.** If it does not and one device gave all of it, that device
  is not asked for this item again. If several gave parts, nobody can say who lied: the item is taken again, from one
  device alone, and then it can be said.
- **One question at a time to each device.** What somebody waits for goes first, then what is begun. At most 512 items are
  wanted at once, and nothing new is begun while 32 MiB of unfinished ones are here. Items that no device could give make
  way for those that somebody waits for now.
- **A node is asked for one object at a time.** The broker refuses a whole question when one object in it is not placed there.
- **It does not hang.** A device that is not reached, or says that it has none of it, is passed over until it is heard from
  again. When all are, the answer is *not available offline*. A caller that set a time hears so 100 ms before it is up,
  and the fetch goes on, so asking again later can succeed.

### What a cache device's store may lack

**A store becomes a cache device's when the broker says which device this is, and that device's own key event has the role.**
A root key signed that event. The broker states only the name (call 15, *state the heirs*), and the store reads the role
itself. It writes an entry that says so, once and for good, because a store that lacks chunks must be read
as one when it opens. A device that changes its role is removed and added again, and starts with an empty store.

**Such a store takes every change and every manifest, and no chunk that nobody asked for.** So it knows every object there is
and every version, and can say *not available offline* of the content and not of the object. **What this device writes
itself is still whole**, or it is refused.

**In any other store a missing chunk is still a fault**, and an entry that drops chunks makes a home device's store refuse to open.

### What gives way

**Only a chunk that a home device has shown it holds.** A home device's sync statement says up to where it holds each
device's chain, and it holds a change only with all its chunks. So a chunk gives way only if a change that names it is
covered by the statement of another device that is a home and was never suspended. The statement of a cache device
says that it has the change and not that it has the content, so it does not count. A chunk that no change names is never dropped.

**What is not pinned gives way when there is more of it than the runtime allows**, by object, the one used longest ago first,
down to seven eighths of what is allowed. An object that was read or written in the last minute stays, and so does a
chunk of it that another object names too. When an object was used is in memory only: after a start, the order is that in
which the versions came. **Until the runtime has stated what is pinned, nothing gives way**, so a start never drops
something for want of being told.

Dropped chunks are gone from the index at once. **The disk gets its room back when the store is written anew** ([ADR-114](ADR-114-the-store-is-written-anew.md)), which
happens when half of at least 64 MiB is of no use, so a budget
limits what is kept and not yet what the file takes.

### Pinning, and its budget

**The runtime states the pinned tasks, the one that matters most first, each with its objects, and two sizes**: how much
pinned tasks may take together and how much everything else may. The list takes the place of the one before, and the store
keeps no record of it. The app that an active object is bound to is added by the store, since its components are in the
app's versions (ADR-096).

**A task that does not fit beside those before it is not pinned at all.** It is *over budget*, nothing more is fetched for it,
and what had come gives way like anything else. A later, smaller task may still fit. A manifest does not say how large
a chunk is, so a size is learnt with a chunk's first piece, and a task can turn out not to fit half way. The sizes are
remembered for as long as the task is pinned, so that it is not fetched again and again. On a home device there is no
budget: everything is there anyway.

### Ready offline

**A task is ready when everything it needs was read back from the disk in this life of the store and had the hash it is named
by, and this device holds the key to every epoch in it.** It needs, for each of its objects: of a merge object every
version, and of any other its heads; of each version the manifest and every chunk; every epoch's record; and a wrap of
the epoch's key for this device, either in the record or in a grant.

**A grant counts only if this device signed it, or if its broker has opened it since the store was opened.** The store can't
open a grant. One that another device signed may wrap anything, and one that came later would stand in front of the real one
(finding 46 of the review of [ADR-137](ADR-137-locks-that-the-backup-proves.md)). The broker says that a grant opens by asking the store to keep it (call 9), which it does
only after it opened it. After a start it says so again, the first time that each key is asked for. The store does not write
this down. So a device that got its keys from others is *key missing* after a start until the runtime has asked for them. Its
broker opens them from the store, and no other device is needed for that. When the broker reads an epoch, it
is given the grant that counts, if there is one.

| State | |
|---|---|
| 1 Ready | nothing is missing |
| 2 Arriving | something is not here, is not durable, or was not read back yet. How many items are needed and how many are ready goes with it |
| 3 Key missing | everything is here, and this device was not handed a key. The answer names up to 64 of them, and the broker's *find an epoch* asks a home device for one |
| 4 Over budget | it does not fit |
| 5 Unknown | the store has never heard of one of the objects |

- What was in the store when it opened was read and hashed then (ADR-080). What came later is read back once it is durable,
  one item at a time and only while no call waits. An item that is wrong ends the store, as in ADR-080.
- **It is withdrawn by itself.** The state is worked out again whenever the store takes something, so a new version, or a drop,
  makes the task *arriving* until the rest is here. The runtime is told whenever a task becomes ready or stops being it.

### What the runtime does with it

`RuntimeServiceCore/TaskPinning` states the tasks and follows them. It is told which ones there are, and it is the same on
every device, since a home device answers the same question.

- **Nothing is stated before the workspace was read**, however long that takes, and an empty list never is.
- **The workspace itself comes first, as if it were a task.** Without it no task is found, and with it there is something to
  state when every task is finished, so that old content still gives way. The description of your machines
  ([ADR-094](ADR-094-how-placement-chooses-and-says-why.md)) goes with it, because placement reads it while the devices are apart.
- **A home or cache device does all this with or without a screen.** A node does it only where it has one.
- **After it come the unfinished tasks in the order in which the screen lists them**, by their words. Nothing on a device says when
  a task was last worked on, and this order a person can at least see: what stands last is the first that does not fit.
- **A task's objects are** itself, its body, what the body owns and refers to, what may run for it, and its apps.
- **It is not shown as ready while its body can't be read here to the end.** The store knows only of the objects that were
  named to it, and such a body may name more.
- **What is stated is stated again only when it differs**, and after five seconds if the store refused it.
- **A task that needs more than 16,384 objects is left out whole**, and so is what comes after 1,024 tasks or 262,144 objects
  together. Stated in part, it would be called ready with something missing.
- **How a task stands is what the store said last.** If the store does not answer, nothing is said of the task, and not what
  was true before. One that is on its way is looked at every ten seconds, for the counts.
- **A missing key is asked for at most four at a time**: at once, after ten seconds, and then each time twice as long after,
  up to ten minutes. When another device is heard from it is asked for again, but no sooner than ten seconds after the last
  time. The key that the broker answers with is not used. The store keeps the grant, and only the store says that the key is here.
- **The two sizes are 8 GiB for pinned tasks and 2 GiB for the rest. Both are guesses.** They are in one header, and the person
  is to choose them later.

## What this leaves open

- **A wrap in an epoch's own record counts though nobody opened it.** Whoever began the epoch, a device that may write the object,
  can put junk there and make a task look ready. The broker would have to name the epochs that it opened.
- **A task whose key is missing says only that it is not ready.** The store names the missing keys, and the screen does not
  say so.
- **At most 4,096 objects are read for the screen**, and what is not read names no further objects.
- **Synced says more than it did.** That a change reached a phone says that the phone knows of it, and not that its content is
  there. *Not yet synced* therefore goes by home devices, on the screen and for an app that watches an object.
- **A version that is held for review.** Of an object that one device decides, the store needs the heads it knows. If the
  broker does not admit the newest, the version before it is what is shown, and this does not check that one.
- **A home device that was suspended once does not count again after a lift**, for what gives way. That errs on the side of
  keeping, and a new enrolment mends it.
- **A home device that lost its store and lied by saying nothing.** What it showed once is believed until it states something
  else. With two home devices a chunk can still be dropped that only one of them has.
- **Metered connections.** Pinned content is fetched whenever a device can be reached. The port does not say what a connection
  costs.

## Alternatives

- **The broker says the role.** The store would then drop content on the word of a process that holds the network. The event
  that a root key signed is in the store anyway.
- **Ask a home device before each drop whether it still has the chunk.** It is a stronger proof and costs a round trip while the
  phone is running out of room, which is often when it is away. The statement is what sync goes by already.
- **Count an item as checked because it was hashed when it came.** Then a disk that wrote it wrong would be found on the train.

- **Write down which grants were opened.** Then a task would be ready right after a start. It takes a new entry in the store's
  log, and it would be an old word on something that the broker can check again in a moment.
- **Have the device sign a grant for itself for each key it was given**, as a home device does after an unlock (ADR-137). It would put
  an item for each epoch on a phone's chain, which every other device then takes.

## How it was tested

On Linux with g++ 13, AddressSanitizer and UndefinedBehaviorSanitizer, on the simulated platform. MSVC runs in CI.

- `Tests/ObjectStoreCoreTests/ItemFetchingTests.cpp`: pieces from two devices, one that lies alone and one that lies in part,
  pieces from the wrong place, a size that changes, and items that are lost everywhere or begun with a device that left.
- `Tests/ObjectStoreCoreTests/CacheDeviceTests.cpp`: whole stores with a cache device among them. A fetch goes on with another
  device where it stopped. A read of what nobody can give ends, in time for its caller. What was used longest ago gives
  way, the pinned stays, and the only copy there is stays until a home device has shown that it holds it; another cache
  device's word does not do. *Ready offline* is refused for an unknown object, a chunk, a key, the app of an active
  object and the budget, and withdrawn when a new version comes. The power is cut at 24 places while chunks come and go.
- `StoreRecordTests`, `RuntimeStoreCallsTests`, `BrokerStoreCallsTests`: the new entries and calls, the calls against the
  second writer.
- `Tests/RuntimeServiceCoreTests/TaskPinningTests.cpp`: nothing is stated before there is something to state, the order, a
  store that refuses, a task that is too large, a state that could not be read, and how often a key is asked for.
- `Tests/SystemTests/ScreenTests.cpp`: a task made on a home device becomes ready on a cache device. The link is cut and the
  cache device is switched off and on: the task opens, and is ready again. One made meanwhile comes when the link is back. A finished
  one is ready no more.
