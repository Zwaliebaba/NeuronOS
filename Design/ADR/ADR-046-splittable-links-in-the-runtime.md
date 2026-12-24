# ADR-046 — Splittable links, retries and handles as values in the runtime

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged. How an app's C asks for a retry is ADR-047; the two were agreed
together.

## Context

[ADR-009](ADR-009-calls-across-an-interface.md) carried calls as far as one instance goes. It did
not start an instance with a splittable interface or with one that passes handles, answered every
`retryi` with *nothing to retry*, and refused an outcome whose effect is unknown. The design says
what those have to do ([Components.md](../Components.md#handles-and-protocol-state),
[Failure.md](../Failure.md#intents-and-safe-retries)). It left open where the work is divided
between an instance and the process around it, what exactly makes two calls the same, which answers
a retry may have, and who holds a handle given with a call that was not done.

## Decision

**Where a splittable link goes**

- **It always leaves the instance.** Its far side is placed on its own, so an import across one is
  bound to an interface the embedding program provides, and never to a component of the same
  instance: a start that tries is refused. An export across one is called from outside.
- **The instance has no clock, no key and nothing durable, and gets none.** The embedding program,
  which is the runtime's service, holds the deadline, makes the intent and stores it before it sends
  anything. The instance says what those are made from, and enforces what an app may do about an
  outcome that is unknown.
- **The time to wait** is read from the slot after the handle, and is not part of the message. The
  pending call reports it as the app gave it. `PendingDeadline` takes what the clock says now and
  gives the earlier of now plus that time and the deadline of the call being served. The clock
  enters no slot, no memory and no step count.
- **A call from outside across a splittable link must state its deadline**, or it is not entered.
- **A call is named by two numbers**: which call into the instance is being served, from 1, and how
  many writes across splittable links came before it meanwhile, from 0. Reads were counted too until
  [ADR-116](ADR-116-looking-an-outcome-up.md) found a write repeated by it. The embedding
  program derives the intent from its record of the first and from the second. A retry carries the
  numbers of the call it repeats and takes none of its own, so the calls after it are numbered as
  they would have been. The hash that makes an intent's ID needs a kind of its own (AGENTS.md R28)
  and belongs with the call record's encoding, not here.

**After an outcome that is unknown**

- **A write is then unresolved, and its handle allows only `retryi`, and after *needs checking*
  `lookupi` ([ADR-116](ADR-116-looking-an-outcome-up.md)).** Any `calli` on it, a read included, is
  *rejected* as *unresolved*. The handle keeps the state it had, and moves by the operation's *done*
  or *none* when a retry resolves it.
- **A read leaves nothing to resolve.** It has no intent. The handle moves as for *none*, and the app
  calls again. Where a read's protocol moves the state, the two sides may then disagree, and the
  receiver's check is the one that counts.
- **After *needs checking* a retry is answered inside the instance**, with *needs checking* and the
  same detail, and nothing goes out: that outcome means that the write is never sent again by
  itself. The handle stays unresolved until the outcome is looked up
  ([ADR-116](ADR-116-looking-an-outcome-up.md)).
- **Only a splittable link carries an unknown outcome.** Across a fused link one is still refused from
  a provided interface, and from a component still stops the instance as fault 8, because a fused
  link has no retry. A component in the middle resolves its write or says so in a result of its own.
  An exported function called across a splittable link may return any of the fourteen.

**The same call**

- **Two calls are the same when the handle, the operation, the bytes of the message and the things
  its handles lead to are the same.** The message holds the room for each counted result, so that
  counts. The time to wait and the addresses of results do not.
- **The message itself is kept, and not a hash of it.** Nothing then rests on a hash, and none is
  taken outside the one function that takes a kind. It costs up to the provided interface's largest
  message for each handle with an unresolved write.
- **`retryi` is checked in this order:** no such handle, wrong interface, closed, nothing to retry,
  needs checking, another operation, the addresses, the message, the handles it passes. A retry that
  is refused leaves the handle as it was. A bad address stops the instance, as in any call.

**The answer to a retry speaks of the write and not of the attempt**

- **An outcome whose effect is *none* says that the write did not happen.** An attempt that was not
  sent, or was turned away before the receiver looked for the intent, does not show that: the first
  attempt may have run. If the app saw *unreachable* there it would believe that nothing happened,
  and book twice.
- **So the runtime does not take, as the answer to a retry,** *unreachable*, *busy*, *waiting for
  approval*, *unsupported version*, or *rejected* with a detail that says the capability is invalid,
  expired or revoked. The embedding program is told, the call stays pending, and *timed out* or
  *needs checking* is the answer, with the detail if it helps.
- **Every other outcome is taken as the receiver's word on the intent.** The runtime can't tell a
  *conflict* that was stored from one made up on the way. That is for the protocol between machines.

**What the caller of an instance is told**

- **A result that breaks the interface does not stop an instance called across a splittable link.** The
  design gives the caller *rejected* with a detail. That promises that nothing happened, so it is
  given only when the call had sent no write of its own; otherwise it is *needs checking* with the
  same detail.
- **When the instance has stopped, `StoppedAnswer` is what its runtime answers**: *not committed* if
  the call sent no write, *needs checking* if it did, with *faulted* if it faulted. An app that ended
  itself while serving gets the same two outcomes without that detail; the design did not say.
- **A write counts as sent whatever came back**, except *unreachable* and *waiting for approval*,
  which promise that it was not. Only writes across splittable links count. What a call did through a
  fused interface the embedding program provides is that program's to know.

**Handles as values**

- **A handle leads to an endpoint, and the state of the protocol is the endpoint's.** The receiver
  gets a number of its own. Inside an instance a lent handle is a second number for one endpoint, so
  what is done through it is seen by its owner. Going out, the embedding program gets the binding and
  the state. A binding has a tag, by which that program tells two handles of one interface apart.
- **A lent handle ends when the call returns.**
- **A given handle changes hands when the call is *done*, and not before.** Until then the receiver
  may use it and lend it on, and may not give it on, except back as a result of the same call. With
  *none* the giver still has it. This settles what the design deferred.
- **With an unknown outcome the write holds every handle it passed**, lent or given: none can be used
  or passed until the write is resolved, and a retry passes the same ones. A lent handle is released
  when the component that borrowed it can no longer name it.
- **A component passes only what it holds.** A number that names nothing is *no such handle*, one of
  another interface is *wrong interface*, one that is closed is *closed*, and one with an unresolved
  write is *unresolved*. Giving what was only lent, giving one handle twice, or giving the handle the
  call is made on is *bad value*: no detail of NeuronCore's says it better, and a new one was not
  worth a number. A result that breaks these rules is a bad answer.
- **Numbers are never used twice.** A number that named a handle once is *closed*, whatever became of
  that handle. A handle that is closed leaves the table, but for an import's, which stays.
- **A component holds as many handles beside its imports as the machine allows**
  (`receivedHandleCountMax`, zero unless it is stated). A call that could overfill either side's table
  is *rejected* as *too large* before the other side runs, counting every counted result as full.
- **Each handle costs 8 steps and 8 bytes of the largest message**, the size of its number.
- **Two interfaces are not started.** One that returns a handle that is only lent, since the call it
  would be lent for is over; and a splittable one that passes a handle of a fused interface, whose
  calls would then cross machines without a deadline (AGENTS.md R20).
- **An exported function's first slot is still zero.** No instruction makes a handle, so there is
  nothing a component could be told there that it could use.

## How it was tested

- **`SplittableLinkTests` and `HandleValueTests`**, with a test each in `CallValuesTests` and
  `InstanceStartTests`: every rule above that a component or the embedding program can break, with
  the test standing in for everything on the far side. The whole of `RuntimeTests` was run in a
  container, built with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, behind a
  stand-in for the test framework. MSVC builds and runs it in CI only.
- **At random, outside the tree.** Two components that pass handles, with a fused and with a
  splittable token, called with random functions, numbers and answers: 1.5 million calls into them,
  145,000 calls out and 4,800 retries, on the same sanitizers, with no finding. It looked for memory
  errors and failed calls only, not for wrong outcomes.
  The decoder on its own read 3.4 million made-up messages with handles and took 1.4 million: one that
  is refused wrote nothing, and one that is taken encodes back to the same bytes and handles.
- **In the tree.** `Fuzz/CallValuesFuzz` holds the decoder to what is said above, with handles, in
  every CI run, and `Fuzz/InstanceFuzz` does the same for the instance, retries included
  ([ADR-022](ADR-022-fuzzing-the-component-reader.md)).

## Open

- **A handle can stay held for ever** when a component passes it with a write on a handle it was lent
  from outside, and that call ends before the write is resolved. The embedding program knows of the
  write; the component can no longer ask.
- **Whether a component may give on, within one call, what it was given in it.**

## What this forecloses

- **Two components in one instance joined by a splittable link.** Two instances on one machine are.
- **An app that learns the time**, or that its wait was shortened.
- **A retry that asks for anything else than the first attempt did.** Only its deadline may differ.
- **An app that takes "the retry was not sent" for "nothing happened".**
