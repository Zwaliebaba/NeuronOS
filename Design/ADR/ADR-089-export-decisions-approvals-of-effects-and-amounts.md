# ADR-089 — Export decisions, approvals of effects, and amounts

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P28).

## Context

[Execution.md](../Execution.md#egress) says that data leaves only with an export decision from the owning task's
deciding device: destination, region, fields. [Workspace.md](../Workspace.md#approval) says that an agent's approval
names who, where, what, how much and until, that an approval to spend money needs a touch of a security key
([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)), and that a budget is tracked and not enforced. How either is
recorded, who is asked and when, and what "tracked" means beside an approved amount, was open.
[ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md) has the journal these are checked in.

## Decision

### An export decision

**It names the task, the destination, the regions, the destination's interface, the fields that may leave, and an
end.** A field is an operation of that interface and the place of a parameter in it. The decision lasts 90 days at
most, like an approval to host. It is made by a call to the task's object, on the deciding device, and that device's
broker keeps it under the hash of its bytes.

**It is kept on the deciding device and sent nowhere.** A device that wants to send asks each time. So no device acts
on a decision it heard of long ago, and ending one needs no word to reach anybody.

**Sending data, from the device that holds it:**

1. The runtime hands the broker an order: destination, interface, operation, the fields with their bytes, and the name
   of the decision.
2. The broker turns it into a question to the deciding device, **without the bytes of the fields**. The deciding
   device sees which fields are to leave, not what is in them.
3. The deciding device checks that the task is not sensitive, that the decision is in force and its own, and that
   every field of the order is in it. It answers with a permit: the decision, the regions, and a time one minute on.
4. The sending broker checks the permit against the order, that the time has not passed, and that the destination is
   in one of the regions. Then it sends those fields, and nothing else, through `Outside`.

If the deciding device can't be reached, nothing is sent and the outcome is *not committed*.

**The region is the sending device's knowledge.** `Outside::RegionOf` says where a destination is: what a person wrote down
when they added the machine ([ADR-093](ADR-093-machines-that-are-not-yours.md)).

### The approval of an effect

**An order to cause an effect names two things: the export decision that lets its fields leave, and the approval that
lets its caller cause it.** Both are checked in the journal's first step, with the reservation.

**An approval that spends nothing takes a click.** It names the task, who, the kind (a booking, a message, a payment),
the destination and an end, and is kept like an export decision. Under it the order's cost must be zero.

**An approval to spend is signed by a root key.** It is a third kind of `Approval`
([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)): who, the kind, the destination, the amount in
microcents, an end. It is drafted and given at the owner's door like the other two, and judged by the same two
functions, `IsEnoughToApprove` and `IsApproverInForce`. Both rest on answers the owner gave on 2026-12-23: a touch is
enough without the PIN, and an approval ends when the key that gave it is removed
([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)). One signature covers every effect under the approval, until
its amount is used or it ends. It never counts as an approval to host. It joins version 1 of the record, which no
release has shipped.

**Who** is an active object of the task or a device of yours. An agent as a principal of its own is P29's.

**A click is the runtime's word.** Operations 2, 3, 4 and 6 are taken only from the deciding device itself. The broker
can't tell a person's click from a runtime that was taken over. Such a runtime could decide that the fields of a task
that is not sensitive may leave, and approve effects that cost nothing. It could not spend, and could do nothing with
a sensitive task.

### Ending

**Ending a decision or an approval is a mark on the deciding device**, under the same name. The next order that names
it is refused: *rejected*, detail 231 for a decision and 232 for an approval. The same bytes can't be decided again
(215). It takes a click and no fresh view, like every withdrawal.

**An approval to spend is ended the same way, locally**, because the journal is the only place that uses it. Marking
the task sensitive ends it everywhere, with every other approval of the task.

**What is under way is not called back.** An order that was dispatched before the mark has gone.

### Amounts and budgets

**An approved amount is enforced.** Before an effect is sent, what was spent under the approval, what is reserved by
effects whose outcome is not known, and what this one may cost must together stay within the amount. Otherwise the
effect is refused with detail 233 and nothing is sent. The reservation is committed with the intent, so two effects
can't both take the same rest.

**A budget is tracked and shown, not enforced.** The journal keeps, for each principal of a task, what it reserved and
spent and how many effects it sent. Operation 5 reads those totals, or an approval's. A token's budget caveat is not
held against them: agents are trusted for now ([Workspace.md](../Workspace.md#agents)).

**What an effect spent** is what the destination's answer says, and never more than was reserved. An effect that did
not happen spent nothing, and its reservation is given back. One whose outcome is unknown keeps its reservation.

## What was tested

`Tests/BrokerCoreTests/EffectsTests.cpp` and `ServiceTests.cpp`, on Linux, on simulated machines. One test goes
through every place that hands anything to `Outside`, which are two, and checks that each refuses without a decision.
Data leaves with the decided fields only; a field that was not decided, another operation, another interface, another
destination and a region that is not allowed are refused. A permit whose minute has passed is refused by the code and
has no test of its own. A withdrawn approval and an ended decision stop the next effect. The records
have samples by a second writer and a fuzz entry ([ADR-043](ADR-043-the-canonical-encodings.md)).

## Limits

- **Nothing shows any of this.** The screens that ask and list are P37's.
- **The deciding device sees the fields' numbers, not their meaning.** What a field is called is the interface's, and
  the view has to show it.
- **A kind is what the order says it is.** The broker can't tell a booking from a payment at a destination; it holds
  the kind against the approval.
- **Decisions that ended are kept as marks for ever**, and expired ones are not cleared.
- **An heir starts with no decisions**, and you decide again
  ([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md)).
- **Amounts are in microcents of no named currency.**

## Alternatives

- **Decisions as credentials that every device holds.** A device with an old view would send on a decision that was
  ended, which is what the design rules out.
- **A root key's signature on every effect.** An agent calls on every step; the design asks for one per approval.
- **A withdrawal credential for an approval to spend.** Only one device uses the approval, so a mark there is enough,
  and it adds no matter to the withdrawals that every device keeps.
- **Looking the decision up by destination.** Two decisions for one destination would make the broker pick. The order
  names one.
