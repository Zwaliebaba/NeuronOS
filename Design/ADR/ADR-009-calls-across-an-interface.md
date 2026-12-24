# ADR-009 — Calls across an interface, as far as one instance goes

**Status:** in force in the code. Fourteen points are the owner's decisions of 2026-12-19 and are
marked *(owner)*; five of them changed what was first built — three answering the independent
review, two answering what this ADR first left open — and each says so. Everything else was
settled while building, from [Components.md](../Components.md#interfaces), and was
confirmed by the owner, as written, on 2026-12-22.
[ADR-046](ADR-046-splittable-links-in-the-runtime.md) has since built splittable links, handles as
values and outcomes whose effect is unknown, and replaces what this record says of them;
[ADR-116](ADR-116-looking-an-outcome-up.md) added `lookupi`.

## Context

The interpreter stopped at `calli`: it answered *no such handle* for every number
([ADR-006](ADR-006-an-instance-and-the-memory-it-is-handed.md)). What was to be built is a call
across an interface as far as one instance goes: the handle table, protocol states, the call area,
the one decoder that copies a call's values, fused links between the components of one instance,
and an interface that the program embedding the runtime provides, which is how a test supplies
the console. Splittable links and what they need — deadlines, intents, a real `retryi` — are not
part of it, and neither are handles passed as values.

The design says what a call carries and what `calli` reads. It does not say what an instance of
several components is made from, in what order a call is checked, where exactly a value lies in
the call area, or when a call's bytes are counted.

## Decision

**What an instance is made from**

- **An instance is one or more components, each with a memory of its own.** Whoever starts it
  hands in each component, its memory ([ADR-006](ADR-006-an-instance-and-the-memory-it-is-handed.md))
  and one binding for each of its imports, in the order the imports stand in its list.
- **A binding names the far side outright**: an interface another component of the instance
  exports, by that component's number and the interface's place in its list, or an interface the
  embedding program provides, by its number. The runtime looks nothing up by name (AGENTS.md R19).
  It holds each binding against the import by the two interfaces' hashes, and a start with a
  binding that names nothing, or names another interface, is refused.
- **Everything is checked before anything is written.** A start that is refused has written no
  byte of any component's memory.
- **Each component has frame slots of its own**, and the machine's ceiling is held against each,
  not against their sum.
- **A component is handed one handle for each import**, numbered from 1 in the order the imports
  stand, each in its protocol's first state. That was the whole handle table until ADR-046.
- **An instance with a splittable interface is not started**, whichever side of it the component
  is on. *(owner)* **An interface that passes a handle is verified in full, and an instance that has
  one is not started.** *Both are started since ADR-046.*

**What a call is checked against, and in what order**

`calli` is refused or stops the instance at the first of these that applies. Up to and including
*out of order*, nothing about the call's values has been looked at and no state has changed.

1. *No such handle*: the number in the handle's slot is zero or more than the component was
   handed. All 64 bits of the slot count.
2. *Wrong interface*: the handle is of another interface than the one the instruction names. The
   two are compared by hash, so a component that lists one interface twice, once for each of two
   handles, may name either entry with either handle.
3. *Closed*: the handle's protocol has closed it.
4. For `retryi`, *nothing to retry*. When this was written no link was splittable, so no write's
   outcome was ever unknown; since ADR-046 it can be. The protocol is not consulted and the values
   are not looked at.
5. *Out of order*: the protocol does not allow the operation in the handle's state.
6. Fault 6, *call back*: the component the handle leads to is in a call. That includes the caller
   itself, when its import is bound to its own export, and any component further up that is
   waiting.
7. Fault 1 or 2: an address among the call's values is outside the caller's memory, or a result's
   address is where the caller can't write. *(owner)* **Result addresses are checked here, before
   the called function runs.** An array of no elements, and room for none, has no address to
   check.
8. *Too large*: the message is larger than the far side could take whatever it held (below).
9. *Bad value*: the values are not the operation's. From a component that is a bool that is
   neither 0 nor 1, since everything else about a message the runtime writes itself. In a
   message from outside it is also bytes that are too few or too many. The design's table of
   details said only the bool, and says both now *(owner)*.
10. *Too large*: the values do not fit the called component's call area.

- **A fault is reported at the `calli`**, in the component that made the call.
- **From point 7 on the protocol had allowed the call**, so a refusal is a call with no effect and
  the handle moves to the state its protocol names for that. A call that was carried out moves
  it to the state for *done*.
- **A count, and the room for a counted array, are the low 32 bits of their slot.** A bool is the
  low byte of its slot, and a number goes out as the low bytes of its slot.

**The one decoder**

`Runtime/CallValues.h` has four routines and nothing else reads or writes a call's values: a
caller's slots and memory to a message, a message to a called component's slots and call area, a
called component's results to an answer, and an answer to a caller's memory. Each is two passes:
the first checks everything and writes nothing, and the second can't fail.

- *(owner)* **Values lie in the call area in the operation's order, each at the next address that
  is a multiple of 8**: the blocks and arrays among the parameters, then the room for each result,
  and after the room for a counted array the 4 bytes of its count. A value of no bytes is still
  given an address.
- *(owner)* **The room for results is zeroed before the called function runs**, and so is the
  count. What arrives has zeros between its runs.
- *(owner)* **A number that arrives in a slot is widened as the load instructions widen it.**
- **Into the caller's memory only what was returned is written**: the bytes a result's runs cover
  and not the bytes between them, and of a counted array the elements that came back, then the
  count. A result that is refused writes nothing.
- **An answer is checked whoever produced it**: the bytes a called component left in its call
  area are trusted no more than the bytes a provided interface hands back (AGENTS.md R27). To
  the decoder a count larger than the room is *result too large*, and an answer that is not
  exactly the operation's results — cut short, with bytes left over, with a bool that is
  neither — is *bad value*. What follows from either is under *What comes back*, below:
  neither reaches a caller as a detail any more.
- **A message's ceiling is known before it is built** (AGENTS.md R16). Across a fused link it is
  the called component's call area plus 8 bytes for each parameter, since a number takes none of
  the area; a message over that could not fit whatever it held. For a provided interface it is
  the number the embedding program stated.
- **The call area is not wiped when a call returns.** The design already says that what arrives
  is gone then; a component that reads it later finds what the last call left, until the next
  call zeroes what it uses.

**What comes back**

- *(owner)* **An exported function says what became of the call it served.** What it returns
  is an outcome in the low half and a detail in the upper, and any outcome whose effect is *none*
  or *done* is passed on. *Done* and *not yet synced* come with the operation's results, and the
  caller's handle moves to the state for *done*. An outcome whose effect is *none* comes with no
  results — the caller's memory is as it was — and the handle moves to the state for that. The
  detail reaches the caller if it is zero or 256 and up, and a detail from 1 to 255 becomes zero:
  a component must not be able to speak as the runtime. At first the outcome was ignored and
  every call that was carried out read as *done*, so a component in the middle could not hand on
  a failure from below. The component is trusted about its own effect: what it says it did, the
  caller takes.
- **An exported function that returns, across a fused link, an outcome whose effect is unknown, or a
  number that is no outcome, has broken the interface**, and stops the instance as fault 8, *bad
  answer*, at the instruction that returned, like an answer that is not the operation's results.
  *Unknown* leaves a write for the caller to resolve, which needs `retryi`; a number that is no
  outcome says nothing. The owner's answer said such outcomes stay refused; that refusing one is
  this fault, and not something else, is this ADR's.
- *(owner)* **An exported function's first slot is zero for now.**
- *(owner)* **A called component whose answer is not the operation's results stops the
  instance**, as fault 8, *bad answer*. The report names the called component, its exported
  function and the instruction that returned, for a caller that is a component and for a call
  from outside alike. Nothing is delivered and no handle moves, since the instance is over. At
  first the caller got *rejected* with detail 8 or 10 and ran on. The independent review held
  that against the design: the called function had run, and whatever it wrote to its own memory
  stayed written, so *rejected*, whose effect is *none*, was untrue. Caller and called are one
  instance and fail as one. Details 8 and 10 for an answer are left to a splittable link.
- **A fault in any component stops the whole instance, and `end` in any component ends it.** The
  report says which component.
- **An exported function whose frame does not fit is fault 4 in the called component**, at its
  first instruction, as for a function entered by its number.

**Steps**

*(owner)* **A call costs everything the runtime writes for it.** The first build counted the
bytes of the message and of the answer and nothing else; the independent review listed what the
runtime did besides for the same price, and the owner's answer is that all of it is counted.

- **`calli` is one step, like any instruction.**
- **The bytes of the message are added once the runtime has written them**, whether or not the
  call then goes on. A call that ends at points 1 to 8 has written nothing and costs its step.
  One refused at point 9 or 10 costs the bytes of its message as well: at point 9 the buffer
  was made and was being filled when the bad value was met, and its whole length is counted,
  so the count does not depend on where in the message the value stood.
- **The bytes of the called component's call area that the message is laid out in are added when
  it is**: the blocks and arrays among the parameters, the room for each result, and the count
  after the room for a counted array. Zeros are written like anything else and are counted.
- **The frame of the exported function costs its slots**, as any frame does
  ([ADR-007](ADR-007-what-the-interpreter-decides.md)).
- **The bytes of the answer are added when the runtime has read them out of the called
  component**, or when the embedding program's answer is taken.
- **A call from outside costs the same**: its message, the call area it is laid out in, the
  frame, and the answer. A message from outside that is refused leaves the count as it was.
- **The budget is looked at after a call across an interface and after the return from one**, as
  it is after any call and return.

**The embedding program's two doors**

- **A provided interface is named by its hash, with the largest message it takes.** A call of one
  stops `Run` with *calls out*. The program reads the call — which component, which handle, which
  operation, and the message's bytes — and answers it with an outcome, a detail and the results
  as bytes. Until it does, the instance does nothing else.
- *(owner)* **A provided interface answers with any outcome whose effect is known.** *Done* and
  *not yet synced* come with the operation's results, and the handle moves to the state for
  *done*. An outcome whose effect is *none* comes with no bytes, and the handle moves to the
  state for that. At first a provided interface could only answer *done*, which left a console
  that is gone with nothing true to say.
- *(owner)* **A provided interface gives any detail**, NeuronCore's own from 1 to 255 included,
  and the caller sees it as it is: the embedding program is the runtime's own side, so it can
  say that a capability has expired or was revoked. The rule that turns 1 to 255 into zero is
  for a component only. At first a provided interface was held to the component's rule.
- *(owner)* **An outcome whose effect is unknown is not taken**: *not confirmed*, *timed out* and
  *needs checking*. After one of those a handle has a write to resolve and `retryi` has something to
  repeat, and neither was built then. Across a splittable link such an outcome is taken since
  ADR-046. It narrowed the owner's first answer, and the owner confirmed it.
- *(owner)* **An answer that can't be taken is refused to the embedding program, and the call stays
  pending**: a number that is no outcome, bytes that are not the operation's results, bytes with
  an outcome that carries none. Nothing has changed, and the program may answer again. It is
  not a fault of the instance: the embedding program is the runtime's own side, and a mistake
  there is not the app's. Results whose address the caller can't take would stop the instance at
  the `calli`; the check made before the call leaves that branch unreachable, as before.
- **An exported operation can be called from outside**, by the component, the interface's place
  and the operation, with the values as a message. The answer's bytes stay in hand until the next
  call is entered. The program outside holds whatever handle and protocol state there is: the
  instance keeps none for it.
- *(owner)* **Entering a function by its number stays**, as the runtime's own door
  ([ADR-006](ADR-006-an-instance-and-the-memory-it-is-handed.md)). Such a function hands back
  what it returned and no bytes. The bytes of a call it made across an interface are that
  component's, and are dropped when it returns; they were first left in hand, where the program
  outside could read them as if they were an answer. The independent review found that.

**In the code**

- **`Runtime::Member` is one component running**: its frame slots, its records of calls and the
  interpreter, moved out of `Instance` unchanged but for `calli`, which now hands the call up.
  `Runtime::Instance` is the components together: handles, bindings, the calls in progress and
  the step count. `Runtime::Memory` is one component's memory and the two questions asked of it.
- **A value with no gap, no handle and no bool is copied in one piece.** That is a guess about
  speed. Nothing was measured.

## How it was tested

Every test is a component in the text form, assembled in the test, or bytes written out by hand.
Run under clang with AddressSanitizer and UndefinedBehaviorSanitizer at `-O0` and `-O2`, and under
g++ at `-O2`, in the container. MSVC builds and runs them in CI only.

- **The decoder alone** (`CallValuesTests`): every kind and shape against bytes written by hand;
  every refusal; a message cut at every length; nothing written on a refusal.
- **Fused links** (`InterfaceCallTests`): what crosses and where it lands in the call area; the
  outcomes and details an exported function may return and those it may not; each refusal and
  each fault, with the far side's own count of its calls showing whether it was entered; a call
  back between two components, round a ring of three, and into a component's own export; steps
  counted by hand; a run paused at every charge against the same run whole.
- **Handles and protocols** (`HandleTests`): an interface of three states listed twice, with
  every refusal tried before and after each move of the state.
- **The two doors** (`ProvidedInterfaceTests`): a console the test provides, behind one component
  and behind two; each outcome it may answer with and each it may not; answers that are not the
  operation's results, and that the call is still pending after one; calls from outside, good
  and bad.
- **Starting** (`InstanceStartTests`): every refused start, and that it wrote nothing.

Two things were measured beyond the suite, both in the container and neither part of the tree.
Each was measured on the first build, and again after the changes that answer the independent
review; the figures say which.

**Mutation, on the first build.** A script changed `Runtime/Instance.cpp` and `Runtime/CallValues.cpp` one line at a
time — a comparison turned, a condition forced, a statement removed, a constant changed — and ran
the suite against each under the sanitizers: 769 changes, of which 26 did not compile. The first
run killed 689 and let 54 through. Twenty of those were gaps in the tests and are closed: the
component and the interface a call from outside names when they are not the first, an exported
interface that is not first in its list, an operation numbered above 255, numbers passed to a
component with no call area, an array of nothing at the very end of a call area, a call area
that is the whole memory, two arrays coming back from one call, a count in the last four bytes
of a memory, the answer in hand after a call that was refused and after a function entered by
its number, and a component number that names none. One was a defect the gap had hidden: a call
that was refused cleared the answer of the call before it, though a refused call is said to
leave the instance as it was. The 34 that remain change nothing a test could see: the branch
that stops the instance on an answer's address, which the check before the call makes
unreachable, and the two fields only it reads (12); a path that copies plain bytes in one piece
instead of run by run, and copies of no bytes (8); the overflow of a byte count past 64 bits,
which needs a memory no machine has (6); conversions the compiler makes anyway (5); a flag set
on a call from outside that nothing reads (2); and a saturating sum at exactly its limit (1).

**Mutation, after the review's changes.** The same script, with rules added for what is new: 818
changes, of which 35 did not compile. The run killed 738 and let 45 through. One was a gap, in
the new code: nothing held a handle's state after a provided interface answered with an outcome
of no effect. A door of three states does now. The 44 that remain change nothing a test could
see: the branches that stop the instance on an answer's address, or on an answer the runtime
wrote itself, which the check before the call makes unreachable, and the two fields only they
read (18); a path that copies plain bytes in one piece instead of run by run, copies of no
bytes, and a look for bools where there are none (8); the overflow of a byte count past 64 bits
(6); conversions the compiler makes anyway (5); bytes cleared that nothing could have read (3);
a flag set on a call from outside that nothing reads (2); the detail for *result too large*,
which no call is refused with any more (1); and a saturating sum at exactly its limit (1).

**Fuzzing**, with libFuzzer under AddressSanitizer and UndefinedBehaviorSanitizer:

- *The decoder*: an operation written from the input, then every direction of the copying with
  slots and bytes from the input. 1.5 million runs in 3 minutes on the first build and 2.6
  million in 7 minutes after the review's changes, no finding. It holds, among
  others, that a refusal writes nothing, that what was decoded encodes back to the same bytes,
  and — in the last 1.1 million of those runs — that once a message has been made from a
  call's slots, no answer to it stops the caller on an address: that is the claim the
  unreachable branch above rests on. The later run also holds that a message that is refused
  counts no bytes of the call area, and that no more is counted than the area has.
- *The instance*: two components written from the input, each importing from the other and from
  the embedding program, their code arbitrary but accepted by the verifier; calls entered from
  outside, and every call out answered with bytes from the input. Each input is run whole and
  run a few steps at a time, and the two must agree on every result, fault, answer, call out,
  step and byte of both memories. On the first build 320,000 runs in 15 minutes with the
  generator as it then was, and 170,000 with an earlier one, no finding. Its corpus was counted
  for what it reaches: calls across the fused link that return, calls out from behind it, calls
  back, faults in either component, and runs that end. After the review's changes 288,000 runs
  in 15 minutes, no finding, with the outcome of each answer taken from the input as well — any
  of the fourteen, and numbers that are none — and two more things held: an answer that is not
  taken changes neither the state nor the step count, and a pending call always takes an answer
  of no effect and no bytes.

Neither of those two is in the tree. The decoder has a target of its own there since, written anew:
`Fuzz/CallValuesFuzz`, and so has the instance: `Fuzz/InstanceFuzz`
([ADR-022](ADR-022-fuzzing-the-component-reader.md)).

## Open, for the owner

- **An outcome whose effect is unknown**, from a provided interface or from an exported
  function, waits for `retryi`. *Settled for splittable links by
  [ADR-046](ADR-046-splittable-links-in-the-runtime.md), which also starts an instance whose
  interfaces are splittable or pass handles.*
- *(owner)* **On a splittable interface the slot after the handle is the time to wait**, as the
  design says, and the decoder reads the first parameter there. Nothing reaches that today, since
  an instance with a splittable interface is not started. The design stays, and the first
  splittable link moves the parameters up by one. The independent review found it. *Done in
  ADR-046.*
- **A call from outside is not held to a ceiling of its own**: its bytes are already in memory
  when it arrives. Where they come off a channel, the IPC bounds them
  ([ADR-044](ADR-044-the-ipc-between-the-processes.md)).
- **Points 6 and 7 could be the other way round.** A call with a bad address made to a component
  that is waiting is fault 6 here, not fault 1. Both stop the instance.

## What this forecloses

- **An instance whose components are found by name.** Whoever starts it says what is bound to
  what.
- **Two calls in one component at once**, and a call back into a component that is waiting.
- **A called component that sees what an earlier call's results were**, through room that was
  not zeroed.
- **Changing where values lie in the call area** without changing what every compiled component
  expects of the slots it is called with: the layout is part of P-code from here on.
