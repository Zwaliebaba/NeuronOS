# ADR-115 — Forgetting served intents

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P41). It adds a kind of entry to [ADR-054](ADR-054-what-the-object-store-keeps.md) and carries out the store's
part of what [ADR-116](ADR-116-looking-an-outcome-up.md#what-p41-owes-this) asks. The runtime's half followed on
2026-12-24 and is the second part of this document.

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

## The runtime's half

Built on 2026-12-24, the package's third step.

**The time is the broker's.** A receiver judges the end of an intent by what the broker takes the time to be, which is
never behind its time floor, and no longer by the port's wall clock. The broker says it with every call it hands over
(`ServeCall::timeNanoseconds`) and with the keeping key (`KeepingKeyFound::timeNanoseconds`), which the runtime asks for
before it does anything. Between two words of the broker the runtime adds the steady time that passed. The latest word
stands, also where it is earlier than the one before: only a root key lowers the floor. A time of zero is not read. The
ends the runtime gives to what it sends itself, for a program and for a kept intent, are counted from the same time.

**The mark is read at each start, before a call is served.** After the keeping key the first thing asked of the store is
the mark (`ListServedIntents` with no time, call 13). The store answers one caller in the order asked, so the mark is
here before any record is, and a call that comes earlier waits for it as it waits for the key. The core takes the higher
of the store's mark and the one in its settings.

**A record stays thirty days after the end and the skew** (`RuntimeSettings::keepRecordsSeconds`). The skew is the time in
which a copy of the request may still be started somewhere. After it a lookup is the only thing a record is for: it is
told what happened and not that nobody knows any more. Thirty days is longer than a device is usually away, and a record
is a few hundred bytes. It is a setting and no format.

**What is looked through, and when.** Two hours after a start and then once a day the runtime asks the store for the served
intents that ended by *now less the skew less thirty days*, and reads its own kept values for activations' records whose
intent ended by then. An activation's record carries the end of its intent for this (`ActivationRecord::endsAtNanoseconds`;
none for a program the installation starts, whose record never goes). It then forgets all of it in one `ForgetIntents`
(call 14), with the latest end among them as the mark. Three things stay:

- **An activation's record that noted a write as sent and has no answer.** Its answer is in the record, or it is the
  served intent, and then the two go in the same record of the store. Where neither is there the record stays for good,
  as ADR-116 asks. There is one such record for each call that sent a write on and whose activation never came to an
  end, so their number is the number of such failures over the life of the device, a few hundred bytes each. Nothing
  bounds it but a person's decision, which no interface has yet.
- What a call is being served under at that moment.
- What one record of the store can't name: 4096 intents and 4096 kept values go at a time, and the rest a second later.

**The mark is raised in memory before the store is asked**, so from that moment nothing that ended by it is started,
whether the store has forgotten yet or not. If the store never answers, the device is stricter until its next start and
nothing else.

**A stored *never* goes the same way, with the mark over it.** It is an activation's record with an answer and no write.
Without the mark a first send that comes after a lowered floor would run what the caller was told never happens.

### A clock that was far ahead

The mark is the latest end of something that was forgotten, and that is forgotten only when the time is past its end by
the skew and the thirty days. **So the mark is always more than thirty-one days behind the time the device had when it
forgot.** From this:

- A clock that ran ahead by up to thirty-one days and is put right shuts nothing out: every request made after that ends
  after the mark.
- A clock that ran ahead by more, say by a year, and is put right by a root key lowering the floor, leaves a mark that may
  lie ahead of the true time. Then a request with no record that ends by the mark is answered *needs checking*, because it
  may be one that was forgotten. One that ends after the mark runs. The device refuses for no longer than until the mark,
  which is at most the time the clock was ahead less thirty-one days, and only requests that end by then: a caller that
  gives its intent a later end, within the seven days a receiver accepts, is served at once where the mark is less than
  seven days ahead.
- What is not bounded: a clock a year ahead that forgot something ending eleven months ahead. That needs a request with
  such an end to have been served first, and a receiver accepts no end further than seven days from its own time, so the
  wrong clock must have lasted from the serving to the forgetting. A device in that state refuses honest requests for up
  to that long. The way out would be a mark that a root key may lower together with the floor; nothing builds that.

### What was tested

`Tests/RuntimeServiceCoreTests/ForgettingTests.cpp`: a record stays for its time and then goes with the mark over it; a
lookup before is told what happened and after is told that nobody knows; **what was forgotten never runs again in every
sequence of four steps of restart, lowered floor and late copy, 81 sequences**; the same test's ground, that without the
mark a lowered floor runs it again; an activation that sent a write and has no answer is never forgotten, also after a
start; a stored *never* goes with the mark over it; a clock ahead by the skew and the time records stay shuts nothing
out, and one further ahead shuts out only what ends by the mark. `LookUpTests` of the runtime runs with forgetting on, a
second after each start and every five. The rule's own search, `Tests/RulesTests/IntentHarnessTests.cpp`, has had
forgetting, the mark and a lowered floor among its steps since ADR-032. `RewriteTests` holds the two calls against a
running store.

## What this leaves open

- **An activation that sent a write on and never answered stays for good**, as above.
- **A served intent whose activation's record could not be read in the same look** goes without it, and that record then
  reads as unanswered and stays. It costs its bytes and answers lookups *still unknown*, which is what a forgotten intent
  is answered too.
- **The first look is two hours after a start**, so that a start is not made slower by it and because what goes is a
  month old. A device whose runtime never runs for two hours forgets nothing.
- **Each look reads every kept value of the runtime.** That is one read for each record once a day. A device with very
  many records would want them listed by their end, which the store does not do.
- The mark is one number for the device. An intent with a far end, once forgotten, shuts out every request that ends
  before it and has no record. That is the price of one number; the thirty-one days keep it behind the time.
- A mark that lies ahead after a clock was far ahead can't be lowered, as above.
