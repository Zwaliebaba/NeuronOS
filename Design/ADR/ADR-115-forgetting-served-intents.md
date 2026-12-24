# ADR-115 — Forgetting served intents: the store's half

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P41). It adds a kind of entry to [ADR-054](ADR-054-what-the-object-store-keeps.md) and carries out the store's
part of what [ADR-116](ADR-116-looking-an-outcome-up.md#what-p41-owes-this) asks. **The runtime's half is not built**: see
the end.

## Context

A served intent stayed in the store for ever. It may go once it has ended and the skew has passed (R22), and then a late
copy of the same request has to be refused and not run a second time. The rule for that is `Rules::JudgeRequest`, which
goes by `forgottenThroughSeconds`: the latest end of any intent that this device has forgotten. ADR-116 found that the
mark was held in memory only and asked that it be durable before anything is forgotten.

## Decision

**The mark and the forgetting are one entry, so one commit and one record.**

`ForgetIntentsEntry { forgottenThroughSeconds, intents, values }` is kind 14 of a store entry and the only entry of its
commit. `intents` names served intents and `values` kept values of the runtime's, each in ascending order. A record is
taken whole or not at all, so after a crash either the intents are there and the mark is where it was, or they are gone and
the mark covers them. **No state has an intent gone and the mark behind it.**

The store judges it:

- **Every intent named has ended by the mark**, its end rounded up to the second. If one has not, nothing is forgotten
  and the answer is *rejected* with detail 249.
- **The mark never goes down.** An entry with a lower one forgets what it names, if the entry's own mark covers it, and the
  store keeps the higher.
- A name that the store does not hold is passed over, so the same entry twice does no harm.
- What the runtime's kept values are records of, the runtime knows and the store does not: an activation's record, a
  stored *never*. They are forgotten as named. That the mark is moved for them too is the runtime's to see to.

**The store refuses a served intent that ends no later than the mark**, with *rejected* and detail 248. The runtime asks
the rule before it serves, so this is the second lock on the same door: it holds if the runtime did not ask, and it is in
the commit that would carry the effect.
A served intent that another device settled and sync brings is taken whatever its end: it is a
record of what happened there, and nothing runs here because of it.

**A store that is written anew keeps the mark** (ADR-114): it is the last thing the index writes into the copy, and a
copy whose mark differs is given up. What was forgotten is not copied, which is where the disk gets the room back.

**Nothing comes from another machine.** The entry is made by this device's store from a call of this device's runtime.
Sync carries no such entry, and the mark of one device says nothing about another's.

## What was tested

`Tests/ObjectStoreCoreTests/RewriteTests.cpp`, `ForgettingTests`: an intent is forgotten only with a mark that covers it;
the mark stays up when a lower one follows; a served intent that the mark covers is refused, and so after a start and
after the store was written anew, when the record is gone from the disk. **The power-cut test of ADR-114 forgets no
intent**: a crash between forgetting and the next record is covered only by a record being whole or absent, which the byte
store's own tests hold. The encoding has its samples and goes through the fuzzed reader of a store's record.

## What this leaves open

- **The runtime's half.** No call reaches this entry yet: the two calls of `RuntimeToStore` (13 and 14 are kept for them),
  the reading of the mark at a start, the choice of what to forget and when, and the tests of the plan (intents and
  lookups with forgetting on) are the package's third step. It changes `RuntimeCore`, which P28 and P31 change first,
  so it starts when they are on main. **Until then nothing is forgotten in an installation.**
- What ADR-116 asks of that step stays as it is written there: a record is kept some time after end and skew, and an
  activation's record that noted a write and has no answer is not forgotten, or the mark is moved past it.
- The time is the port's wall clock, as for every end of an intent (ADR-116). A clock that is set forward lets intents be
  forgotten early; then the mark covers them, and a late copy is refused and not run.
- The mark is one number for the device. An intent with a far end, once forgotten, shuts out every request that ends
  before it. That is the price of one number, and the runtime forgets in the order of ends to keep it low.
