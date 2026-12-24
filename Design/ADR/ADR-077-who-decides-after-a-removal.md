# ADR-077 — Who decides after a removal

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P22). The limits under [What this leaves open](#what-this-leaves-open) should be looked at before real data
rests on an heir.

## Context

Some objects are decided, or written, by one device ([Objects.md](../Objects.md)). When that device is removed, a root
key may name another device its heir, with a start: a link of the removed device's chain
([Identity.md](../Identity.md#device-lifecycle)). The rules already say what the order of such an object is
(`Rules/DecidedOrder.h`, [ADR-032](ADR-032-the-rules-for-authority-and-commitment.md)): what the removed device decided at or
below the start stands, what it decided above is held, and the heir's own decisions follow, each citing the event that
named it.

Three things were missing. The object store refused every write to such an object by a device other than the one its
creation names, so an heir could write nothing. The broker judged each change by itself, so a write of the removed
device above the heir's start still counted. And nothing said where an heir's start is, which the event must name.
[ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md) and
[ADR-073](ADR-073-what-the-runtime-service-seals.md) also left open what an heir reads of the answers the removed
device had stored.

## Decision

### The heir is the device that prepares the event, and it starts where its own store ends

**An heir starts at the last link of the removed device's chain, at or below the cut, up to which its own object store
holds every change.** (At first: the item of every link. [ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md) put
the kind of an item into its link, and the start now passes over every link that is no change.) The broker asks its store for that link when it prepares the removal or the naming
([ADR-076](ADR-076-the-owners-door.md)), and takes it only if it is a link of the chain as the broker holds it too.

The reason is that a decider continues an order, and it can only continue what it has seen. Everything at or below the
start is in the heir's store when the event is made, so nothing that arrives later can stand before the heir's first
write. What the removed device made above the start, whether the heir never received it or a thief made it after the
cut, is held for review and counts for nothing in the order.

A start may be the place before the first link. Then nothing of the removed device stands, and the heir begins at the
object as it was created.

### The broker judges an inherited object's order over all of its writes

**An object is inherited when the device its creation names has an heir.** For such an object the broker no longer
judges a write by itself. It reads all of the object's writes from its store (call 12, *read writes*), hands them to
`Rules::JudgeOrder` with the log and the chains, and answers from the result: a write in order is *admitted*, one that
is held in the order is *held*, one that is refused is *refused*, and one that follows a write that is not here yet is
*not yet*. Every other object is judged as before.

The writes are kept in the broker's memory (`BrokerCore/Orders`), at most 65,536 over all objects, and read again from
where they ended for every check, so a check never rests on writes that were read before it began. An object with more
writes than the rules judge at once, 65,536, is not judged: its writes stay *not yet* and nothing is written to it.

### With each write the broker states the head, and the store checks what a lost broker would get wrong

**A write by an heir carries the name of the write it follows, stated by the broker beside it** (`CommitChange`,
`inheritedHead`, [ADR-111](ADR-111-the-calls-between-the-services.md)). The broker makes the statement only when the
version the runtime asked for follows the last write in order as it judges the order at that moment.

The store cannot judge who is an heir: that takes the key-event log, which is the broker's to judge. It checks three
things, all without the log:

1. A write to an object that another device was to decide is refused unless it comes with a statement.
2. The write follows exactly the stated head and nothing else.
3. No write of the same device already follows that head, in the store or in the same commit.

The third is what keeps one order under a broker that lost its place, after a crash or with an old view of the
store's writes: two writes of one heir after the same entry would be a fork of the order, and the rules then let
neither stand.

Sync is unchanged. A write that another device's heir made arrives like any other change, and each broker judges it
by the order.

### The store gives the stated head to whoever reads the object

**When a version does not follow the end of the order, the broker tells its store where the order ends (call 14) and
answers *conflict*, head moved, with that head.** The store keeps the statement in memory and gives that one write as
the object's head to the runtime, in place of the writes nothing follows. An heir's own write moves it.

This is needed because the store's own heads may include a held write: one the thief of a removed device made, or one
that arrives after the heir began. The runtime reads the heads from the store and builds the next version on them. A
store that was started again has forgotten the statement, the next version misses the head, and the broker states it
again. That costs one refused call, which the caller retries.

### Only the line of deciders moves the heads

**In an object that one device decides or writes, the store counts only the writes of that device and of its heirs, each
up to the start of the next one, when it says what the heads are.** Before this, every write moved them, whoever signed
it. A device of yours that decides nothing, a node that was taken over among them, could write to such an object, and the
deciding device then had to make its next write follow that one. Nothing showed until an heir was named: the rules refuse
the stray write, and with it everything that follows it.

The store holds and hands on such a write like any other. It only never becomes a head, so no write of the deciding
device is asked to follow it, and nobody reads it as the object's state. Objects that merge are not touched by this.

Who inherits from whom is the broker's to judge, from the key-event log. It states the whole list to its store (call 15,
*state the heirs*, [ADR-111](ADR-111-the-calls-between-the-services.md)), which keeps it in memory. Until it is stated,
after a start, only the device counts that the object's creation names.

### What an heir reads of the removed device's stored answers: nothing

**An heir never reads an answer that the removed device stored.** A stored answer is sealed by the runtime of the
device that served the call, under a key that never leaves that device ([ADR-073](ADR-073-what-the-runtime-service-seals.md)),
and the record of a served intent is not sent to other devices. So the question the two earlier decisions left open
is settled by leaving it as it is: no key is handed on.

What follows for an intent that was sent to the removed device:

- **An heir runs an intent that was never sent**, as the removed device would have.
- **A retry of an intent that the heir has no record of is answered *needs checking*,** and never run again
  (`Rules::JudgeRequest`, the receiver's role *heir*). The removed device may have served it in a write that the heir
  does not hold.
- **An intent the heir served itself is answered from its own record.**

The runtime service goes by where the intent was bound, which a served call says since
[ADR-116](ADR-116-looking-an-outcome-up.md): a device it was not first sent to, an heir above all, runs no retry
that it has no record of.

### The broker's order passes over what is no decision

**The broker keeps, in the order of an inherited object, only the writes of the deciding line: the device the creation
names and each heir after it, each up to the start of the next.** The attack review of this package found that any
device of yours could sign a write to an object another device decides. Such a write was refused by the rules, and with
it every write the deciding device made after it, so an heir lost them; and 65,536 of them filled the order, after which
the object was never written again.

- A write from outside the line, and a removed device's write above its heir's start, takes no place in the order and
  does not count toward the 65,536. Of an outside device it is *refused*; of a removed device it is *held*, as before.
- **A write that was made to follow such a write is put after what that one followed.** A deciding device whose store
  showed the stray write as the head, before the store was mended, loses nothing by having followed it. At most 4,096
  such writes are remembered for one object; a write that follows one beyond that has no place and stays undecided.
- When the judged log changes, every order is read again, because the line may be another.
- The broker states the heirs to the store when it starts, before any other call, and again whenever the judged log
  gives another list. The calls of one channel are served in order, so nothing the broker asks is answered before it.
  What the runtime reads from the store between the store's start and that call still goes by the creation's device
  alone.
- A line is followed for 64 devices. An object whose deciding device was replaced more often is not written further.

Not yet reviewed by the owner.

## What this leaves open

- **A write the later heir signed before it was the heir counts once it is in the line.** Neither the broker's order
  nor the store asks from which number of its own chain an heir's writes count. Its own broker refused such a write when
  it was made, so it takes a device that was taken over before it was named heir. The store thread offered a first
  counting number per heir in *state the heirs*; it is not built.
- **The broker states the heirs at its own start and on a change of the log**, and never to a store that was started
  alone. That does not happen: when the store ends, everything is started again
  ([ADR-057](ADR-057-what-is-started-again.md)).

- **A link that is no stored item ended an heir's start. Mended by [ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md).**
  The first send of an intent, the manifest of a backup, a grant of a key and a suspension that was dropped as spent
  ([ADR-033](ADR-033-frontiers-in-layers.md)) are links whose item a store does not keep, and a store could not tell
  them from a change it lacks. A link now says what kind of item it is, and only a change that the heir's store lacks
  ends the start.
- **Held work above an heir's start is not brought back by accepting it.** *Accept held work* admits changes above a
  cut, but the rules keep a removed device's decisions above its heir's start held in the order. Naming a new heir
  with a higher start is the only way, and it does not undo what the first heir wrote.
- **Reading goes by the store's heads, not by the order.** Until an heir's first version is refused and the head is
  stated, its runtime reads a held write as the object's state, and a call that changes nothing is answered from it.
  The same was true before this decision for any device that reads an object a removed device decided. Since then the
  runtime asks the broker which writes count before it takes content from one; what a new version follows still comes
  from the heads.
- **Two devices may each be named heir by different events.** The rules let the lower start stand. A device whose
  naming does not stand has its writes held, and its own broker refuses further ones only once it holds the other
  event.
- **An object that the device named in its creation still decides is judged as before:** each write by itself. A write
  by another device to it is refused by its signer's broker and by the deciding device's store, and is held nowhere
  else by an order.
- **65,536 writes.** A decided object with more writes cannot be inherited. Nothing drops old writes yet.

## What was checked

On Linux with g++ 13, AddressSanitizer and UndefinedBehaviorSanitizer; nothing here was built by MSVC before the pull
request.

- `Tests/ObjectStoreCoreTests`: an heir's write is refused without the statement, taken with it, refused when it does
  not follow the stated head or when a second write follows the same head, alone or in one commit; the three new calls
  through the store's conversation.
- `Tests/BrokerCoreTests/HeirTests.cpp`: a device is refused before the removal and writes after it; the start is the
  cut when the store holds everything, lower when it does not, and the place before the first link when it holds
  nothing; a write of the removed device above the start is *held*; the store is told the head when a version misses
  it.
- `Tests/EncodingTests`: each new record against a sample from a second writer (`Build/ServiceCallSamples.py`).
