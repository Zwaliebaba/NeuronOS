# ADR-092 — Evidence, and what each policy checks

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-24
(package P30).

## Context

[Failure.md](../Failure.md#evidence-for-results) says that a result computed on another machine carries evidence, and
names three policies: *Yours*, *Attested* and *Signed*. A call has carried its policy since
[ADR-043](ADR-043-the-canonical-encodings.md), and nothing has looked at it. What the evidence is, who checks which
part of it, and how a result is checked by running again was open.

**Evidence that a machine makes about itself proves nothing about the truth of it.** A signature shows who says
something. It does not show that a component ran, when, or where. So this decision says for each part what is checked,
on which device, and what stays a claim.

## Decision

### The question and the statement

**The broker that sends asks a question**: the destination, 32 random bytes of its own, the destination's interface,
the operation, the fields that passed the egress check, and for an effect the intent and its end. It names no task, no
caller, no decision and no device: a machine that is not yours has no use for them.

**The machine answers with a statement and its signature over it**: its own name, the name of the question, the region
it says it is in, when it says it answered, the outcome with its detail and what was spent, the hash of the component
that ran, if one did, the result, and the answers the component was given while it ran. The name of the question is
the hash of all its bytes, so the inputs are in it.

| Part | Checked by the broker that asked | What it shows |
|---|---|---|
| Signature | with the key you wrote down for the machine | that machine said this |
| Name of the question | against the bytes that were sent, random ones included | it is about this question, and not an old answer |
| Component | against the hash of the component that was sent | the machine doesn't claim another one |
| Region | against the region you wrote down | the machine doesn't contradict what you were told |
| Time | not at all | a claim |
| That the component ran and gave this result | only under *Yours*, by running it again | the result is right |

If one of the first four fails, there is no evidence. The answer to a question that only sent data is then *not
trusted* with detail 82. The answer to an effect is *needs checking* with that detail, because the effect may have
happened: a bad signature undoes no booking.

### The three policies

They are held against the answer to data that was sent ([ADR-089](ADR-089-export-decisions-approvals-of-effects-and-amounts.md)),
in the sending device's broker, before anything of the result reaches the runtime.

- **Signed:** the statement holds as above. The machine may still have made the result up.
- **Attested:** nothing meets it. NeuronCore accepts no secure hardware yet, so every such call is *not trusted*. A
  machine that sends an attestation report has no field to put it in.
- **Yours:** the statement holds, and running the component again here gives the same outcome, detail and result.
  What no component computed, such as a cloud model's answer, can't be run again and never meets it.

**The policy that a call has when nobody chose one is *Yours*.** The result is refused whether a check failed or could
not be made: a device that has no room to run the component again doesn't return the result unchecked. Both are *not
trusted*. The detail is 83 where the check gave something else, or the component can give no result that can be
checked, and 82 where no check could be made. That may go better later, but not for a component that isn't of the shape
its order says.

**A policy that no answer could meet is refused before anything is sent**: *Attested* always, and *Yours* for a
destination that runs no component or an order whose terms ask for no run. Otherwise the data would have left for nothing.

**An effect takes no policy.** Whether a hotel was booked is the hotel's to say. Its answer has to be a statement that
holds, and is believed beyond that.

### Untrusted compute is asked through one interface

Untrusted compute that runs components has an interface NeuronCore defines, with one operation and three fields: the
component's bytes, the terms, and the values the operation is called with. The terms are the interface and the
operation to call, the interfaces whose calls the machine may answer itself, and the component's shape, as the
manifest of its app says it. The shape tells the machine nothing that the component doesn't. **They are fields like any others, so
the export decision has to name each**, the component's bytes included. There is no second way for work to leave.

### Checking by running again

The broker hands the runtime the component, the terms, the values, the recorded answers, and the result to compare.
The runtime starts an instance for it, as confined as any app's, and says whether the result is the same.

**The runtime takes the component apart no more than an app's** ([ADR-142](ADR-142-bringing-in-an-app.md)), because it
holds the content keys. It goes by the shape in the terms, and the instance holds the component against that before
anything runs. If the two differ, or the bytes are no component, nothing runs and the check could not be made: the
result is *not trusted*, with detail 82. That stays so however often the same order is sent.
Terms that can't be read, or whose shape doesn't export the operation, are refused before anything leaves.

- **It has no capability.** Every import leads to the check itself, and to nothing else: no object, no other instance,
  no console, no clock and no randomness. Its calls are answered from the record or not at all. So a check can't cause an effect,
  whatever the component tries.
- **A call has to be the recorded one**: the next one in the record, with the same interface, operation and values.
  Then it gets the recorded answer. Any other call, or an answer that nobody asked for, and the result is not the same.
- **A component that passes or takes handles isn't checked this way.** Its result does not meet *Yours*.
- **The component's first attempts alone are recorded.** One that repeats a call or looks an outcome up ends the check,
  and its result does not meet *Yours*.
- **NeuronCore's own details, those below 256, are dropped on both sides before the comparison**, because a machine may
  not send them. An outcome that a machine may not send, such as *timed out*, reads as *needs checking* and so is never
  the same.
- **At most four checks run at once**, each with a time limit. One more is answered as one that could not be made.

**A recorded answer is the machine's word, and running again can't test it.** A machine that may answer a component's
question about the time can choose the time that gives the result it wants. So the caller says beforehand which
interfaces the machine may answer, and has listed none unless it says so. A record with an answer for any other
interface is refused before anything runs. **A result that rests on such an answer comes back with detail 20**
(`NcDetailRestsOnItsWord`), under *Yours* too, so that a caller, an app as well, can tell it from one that rests on the
inputs alone.

### A result is a proposal

What comes back is values, handed to the caller on a device of yours. It is written into an object only when that
caller writes it, with its own rights and through its own device's broker. No machine that is not yours holds a
capability, a token or a place in the key-event log, and no record of an untrusted machine is ever a change.

## What was tested

See the end of [ADR-093](ADR-093-machines-that-are-not-yours.md#what-was-tested): the two were built together.

## Limits

- **Checking costs as much as computing.** *Yours* protects against a machine that lies, and saves no work. It is of
  use where another machine has the time and yours checks later, or for a sample. Neither is offered yet.
- **No app can ask for this yet.** The runtime hands no app's order to the broker (P29). The
  broker, the runtime's check and the mock are there and are tested from the broker's door.
- **Signatures are not kept.** The statement is checked and dropped. A dispute with a provider needs it kept, beside
  the journal's entry.
- **A component's bytes and values are at most 768 KiB together**, as an order is.

## Alternatives

- **Checking in the broker.** It would run a component beside the keys. The runtime runs components in processes that
  can reach nothing.
- **Handing the runtime the result with a mark "not checked yet".** Then a mistake in the runtime returns what
  AGENTS.md R22 says is never returned. The broker holds the result back until the check is done.
- **Refusing every component that calls out.** It is stricter, and leaves the recorded answers of Execution.md
  without a use. The list of interfaces and that detail keep the choice with the caller, and visible.
- **Two machines that must agree.** They may belong to one owner. It can be added as a policy of its own.
