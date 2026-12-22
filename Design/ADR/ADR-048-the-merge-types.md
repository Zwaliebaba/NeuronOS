# ADR-048 — The merge types

**Status:** chosen while building, 2026-12-22, for the owner to confirm. The owner asked for the
design to be built without pausing, so the code follows this text, and each point under
[For the owner to confirm](#for-the-owner-to-confirm) can be overturned.

## Context

[Objects.md](../Objects.md#crdt-types) fixes five types — counter, register, set, map and
sequence — and says what each shows when a change is held for review. It leaves the algorithm behind
each type to an ADR ([Objects.md](../Objects.md#deferred)). Sync rests on these types: two devices
that hold the same changes must show the same value, whatever order the changes came in and however
often each came (AGENTS.md R21).

Three facts of the design shape the answer.

- **A change is an operation, not a snapshot**, and every change stays in the history.
- **Held is not a property of a change.** It is computed from the change's place on its signer's
  chain and from the key-event log ([Identity.md](../Identity.md#held-for-review)), and it flips:
  a suspension holds changes that counted yesterday, and an acceptance makes held changes count.
  A value that had folded a change in could not take it out again.
- **A change names by hash the changes it follows**, so a change has a hash that names it and a
  place in a history that every device sees the same way.

## Decision

### The shape of every type

- **A merge object's state is the set of operations it has been given, and nothing else.** Applying
  an operation puts it in the set. Applying it twice changes nothing, and no operation is ever
  taken out.
- **The value is computed from that set and from which changes are held, when it is read.** No type
  keeps a value that it updates as operations arrive. Two replicas with the same set and the same
  held changes therefore show the same value by construction, in whatever order the set was built,
  and a change that becomes held or is accepted needs nothing undone. This is the whole argument
  for convergence, and each type's rule below is written as a function of the set.
- **Which changes are held is given to a reader, as `HeldChanges`.** The merge types do not work it
  out and do not store it. The rules that do are those of
  [Identity.md](../Identity.md#held-for-review).
- **An operation is named by `OperationId`: the height of its change, the change's hash, and its
  number within the change.**
  - The **height** of a change is 1 for a change that follows nothing, and otherwise one more than
    the greatest height among the changes it follows. Whoever hands an operation to a merge type
    computes the height from the history and does not take it from the change's signer.
  - Ids are ordered by height, then by the hash's bytes, then by the number. That order is total,
    the same on every device, and puts an operation after everything its change followed.
- **An operation names what it acts on by id, and never by position or by "what is there now".** A
  remove names the adds it removes, a write names the writes it replaces, an insertion names the
  element it goes after. What an operation saw is then part of the operation, and does not depend
  on what the device applying it holds.
- **A name must point backwards.** An operation may name only an id that comes before its own: one
  of a lower height, or an earlier operation of its own change. An operation that names anything
  else is refused, on every device alike, because the rule looks at the operation alone. No chain
  of names can then come back to where it started.
- **A list of names is in ascending order with no id twice**, so that one operation has one form,
  and it holds at most `NAMED_OPERATIONS_MAX` ids, which is 4096. An operation that needs more is
  written as several.
- **A value is bytes, at most `VALUE_BYTES_MAX`, which is 65,536.** The merge types give them no
  meaning. Anything larger is a blob, and the value is its hash.
- **A name that points at an operation the set does not hold has no effect, until it holds it.**
  Nothing is refused for arriving early, so the order of delivery never decides what is kept.
- **An id that arrives a second time with different content is reported as a mismatch**, and the
  first content stays. It can't happen while an id's hash is the hash of the change that holds the
  operation. It is reported, not hidden, because it would mean the store handed over something
  other than what was signed.

### Counter

- **An operation adds a signed 64-bit amount.** A decrement adds a negative amount.
- **The value is the sum of the amounts whose changes are not held.**
- **The sum is exact, and a reader gets it clamped to what 64 bits hold.** The sum is taken in 128
  bits, which no number of 64-bit amounts can overflow, so it does not depend on the order of the
  additions. A sum outside the range of a signed 64-bit number reads as the nearest end of that
  range.

### Register

- **An operation writes a value and names the writes it replaces**: every write its signer held
  that no other write it held had replaced, held for review or not.
- **A write's past is every write it names, and every write those name, and so on.**
- **The register shows each write that is not held and is in the past of no write that is not
  held.** So a write replaces everything in its past, held or not, a held write is not shown and
  replaces nothing, and two writes that did not see each other are both shown.
- **The shown writes are given in the order of their ids.** One is chosen by writing a value that
  names them all.

### Set

- **An add puts one element in, and a remove names the adds it takes out.** A remove names every
  add of the element that its signer held, held for review or not.
- **An element is in the set when some add of it is not held and is named by no remove that is not
  held.** So a remove takes out only what it saw, an add that a remove did not see wins, a held add
  is not in the set, a remove that named only held adds takes effect when they are accepted, and a
  held remove removes nothing.
- **The elements are given in the order of their bytes**, each once.

### Map

- **A map's key holds what a register holds, and each thing it holds is a value, a nested object
  or nothing.** An operation puts one of the three under a key and names the puts under that key
  that it replaces, as a register's write does. Putting nothing is how a key is removed.
- **Putting a nested object creates it**: a counter, a register, a set, a map or a sequence. The
  object is named by the id of the put that created it, and the map itself by the id of height 0.
  An operation on a nested object names its object, so two devices that each create a counter
  under one key have made two counters, and the key shows both until one is chosen.
- **A key shows what a register would show**, with the puts of nothing left out. A key that shows
  nothing is not in the map.
- **A nested object is shown only where a shown put created it, in an object that is itself
  shown.** A held put therefore hides the object it created with everything written inside it,
  and so does a put that replaced it.
- **An operation whose object the map does not hold yet waits, and is applied when the put that
  creates the object arrives.** An operation of the wrong kind for its object has no effect on any
  device.

### Sequence

- **An insertion carries one element and names the element it goes after**, or the start. **A
  remove names the elements it takes out**, by the ids of their insertions.
- **The elements form a tree**: each one is a child of the element it goes after. The children of
  one element are ordered from the greatest id to the least, and the sequence is the tree read
  parent first, then each child with everything below it.
  - Typing forwards makes a chain, so two runs typed at one place on two devices do not mix.
  - An element inserted later at a place, by a device that held what was there, has the greater
    height and comes first, which is where it was put.
- **An element is shown when its insertion is not held and no remove that is not held names it.**
  An element that is not shown keeps its place in the tree, so that what was inserted after it
  stays where it was put: a held insertion is such an anchor, and so is a removed element.
- **An insertion after an element the sequence does not hold yet is kept, and takes its place when
  that element arrives.**

### What is tested

- **Every order of delivery.** For each type, histories of up to seven operations are applied in
  every order, and each order must give the value the first one gave, under each choice of which
  changes are held.
- **Duplication.** The same histories are applied with operations repeated, and the value must not
  change.
- **Longer histories from a generator.** Several devices write, meet and part under a generator
  that is seeded and written here, and their operations are applied in many shuffled orders with
  repeats. Nothing in the generator comes from `<random>`'s distributions (AGENTS.md R21).
- **Each line of [Objects.md](../Objects.md#crdt-types) about a held change** is a test of its own.

## For the owner to confirm

1. **The value is computed when it is read**, at a cost that grows with the history. This is the
   simplest thing that can't diverge. Keeping a value up to date as operations arrive is an
   optimization for later, and the tests here would hold it to the same answers.
2. **A counter that leaves 64 bits reads as the nearest end**, and does not wrap or refuse.
3. **Two devices that each create a nested object under one key make two objects.** The other
   answer, one object per key and type that both write into, does not fit "a value created by a
   held change stays invisible".
4. **Removing a key hides a nested object together with what another device wrote into it at the
   same time.** That work stays in the history and is not shown.
5. **Only a map nests.** A register's value, a set's element and a sequence's element are bytes,
   as [Objects.md](../Objects.md#crdt-types) has it. A list of records is a sequence of keys into
   a map.
6. **Text is a sequence with one element per character**, and the merge types do not say what a
   character is. Storing a typed run as one element is an optimization for later.
7. **The ceilings**: 4096 names in one operation and 65,536 bytes in one value.

## What this forecloses

- **Merging two states.** There is no function that takes two replicas' values and joins them:
  replicas exchange operations, and the object store already holds them as the history.
- **Dropping an operation.** A held or refused change can't be taken out of an object, and history
  can't be pruned here, until pruning is designed ([Objects.md](../Objects.md#deferred)). The
  number of operations an object may hold is the object store's to bound, with the history.
- **An operation that acts on what is there when it is applied**: "remove whatever is at position
  3", "add 1 unless the value is 10". Each would give different results in different orders.
- **Moving an element or a nested object.** A move is a remove and a new insertion, and what was
  written to the old one at the same time stays with the old one.
- **Checking that an operation saw what it names.** The backwards rule is the only check here. That
  a named operation is really in the past of the change that names it is for whoever holds the
  history to check.
- **The encoding of an operation**, which [ADR-053](ADR-053-the-content-of-a-change.md) decides.
