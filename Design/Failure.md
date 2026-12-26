# The failure model

**Status:** first design, agreed with the owner; last changed 2026-12-19. It gathers into one model
the failure vocabulary that [Identity.md](Identity.md), [Objects.md](Objects.md) and
[Execution.md](Execution.md) each introduced. AGENTS.md R20 and R22 are the coding rules that come
from it.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## The principle

The vision says that partition, latency and partial trust are visible in the API. Concretely:

- **Partition:** an operation never hangs or silently queues because another machine is away. It
  reports *which* kind of not-happening occurred.
- **Latency:** every operation that may leave the machine takes a **deadline**. The shared
  description of your machines ([Execution.md](Execution.md#placement)) gives the expected latency
  before a call is made, not only after it is late. A deadline bounds how long the caller waits,
  **not when the effect happens**: an effect can still land after the caller has stopped waiting,
  which is why intents exist ([below](#intents-and-safe-retries)).
- **Partial trust:** a result carries evidence of how it was produced, and the caller says what
  evidence it needs.

## Outcomes

An operation that may involve another machine ends in exactly one of these. An operation across a
splittable link between two components of one app is such an operation, wherever the two are
running ([Components.md](Components.md#components-and-links)). The set is **fixed by NeuronCore**.
An app may attach its own typed detail to a failure, but cannot add a kind, so every caller
handles every kind.

**Every outcome states plainly what happened to the effect**: *none* (nothing happened),
*done*, or *unknown*. It is one of those three and nothing else, so callers don't have to infer it
from the outcome's name.

| Outcome | Effect | Meaning | Comes from |
|---|---|---|---|
| **Done** | done | Complete. A result from untrusted compute comes with its evidence. An active object that has kept an intent says in its result that work is owed ([ActiveObjects.md](ActiveObjects.md#calls)). | — |
| **Not yet synced** | done | A merge write was accepted on this device, and reaches your other devices when they meet. | merge objects |
| **Not confirmed** | unknown | An outside system, such as an airline or a bank, has not confirmed yet. | outside systems |
| **Waiting for approval** | none | An agent's action needs your approval and hasn't had it, for example because you are offline. Nothing has been sent. | agents ([Workspace.md](Workspace.md#approval)) |
| **Not available offline** | none | No reachable device holds the object. | cache devices |
| **Not committed** | none | The object's deciding device is unreachable, or the component that was serving the call faulted before it had sent any write of its own ([Components.md](Components.md#components-and-links)). | objects decided by one device, egress, the effects journal |
| **Conflict** | none | The deciding device was reached, and refused the write because another write it had already put in order came first. Not the answer of an active object that had sent a write of its own before its commit was refused: that is *needs checking*. | objects decided by one device |
| **Busy** | none | The receiver did not start the work, because it had too much waiting. Trying again later is safe. | active objects ([ActiveObjects.md](ActiveObjects.md#calls)), any receiver |
| **Unreachable** | none | The target machine could not be contacted at all, so the request was never sent. | calls between machines |
| **Rejected** | none | The capability presented is invalid, expired or revoked, or the call is not one its protocol state allows ([Components.md](Components.md#handles-and-protocol-state)). | every capability check |
| **Unsupported version** | none | The data or the call uses an encoding version this device doesn't support. | [Objects.md](Objects.md#what-an-object-is) |
| **Not trusted** | none | The work ran on untrusted compute, but its evidence doesn't meet the caller's policy, so its result is withheld and nothing is committed. | untrusted compute |
| **Timed out** | unknown | The deadline passed with no answer. **The operation may or may not have happened.** Whether a retry is safe depends on the receiver. | calls between machines |
| **Needs checking** | unknown | The operation may have happened, and no retry is allowed: the intent's end has passed, the receiver has no record of a retry, an outside system can't promise a safe one, or the component that was serving the call faulted, or had its own write refused, after it had sent a write of its own. It is looked up or put to you, never sent again by itself. | intents past their end, an heir, outside systems |

**Unreachable promises that nothing was sent.** A request that was sent and never answered may have
arrived, and is *timed out*. So the transport confirms, with a round trip, that the other machine is
there before it sends any request; that requirement is part of the networking design
([Vision.md](Vision.md#open-topics)).

**Conflict and not committed say that nothing happened, and that covers what the call sent on.** A
caller told either is right to start again under a new intent. An active object's activation that
has sent a write to another object and then finds its own commit refused can't say so: started
again under a new intent, it would send the inner write a second time under a new ID. Its caller is
answered *needs checking* ([ADR-060](ADR/ADR-060-the-runtime-service.md)). The owner decided this on
2026-12-22.

**Not committed and unreachable both mean that nothing happened**, and a caller may treat them
alike. They differ in what they tell you: *unreachable* is about the machine you called, *not
committed* about a deciding device that the work needed further along.

## Intents and safe retries

A timeout is the failure that leaves the outcome unknown with nobody due to report it: the request
may have run, with only the reply lost. A request ID on its own doesn't make a retry safe. The
receiver may restart and forget it, and two sibling instances may start the same booking under two
different IDs. So retries rest on **intents**:

- **One intent per logical action, recorded before anything is sent.** The caller creates an intent
  ID for the action — this booking, not this attempt — and stores it durably first. Every attempt
  and every retry carries the same intent ID. A sibling instance that wants the same action finds
  the existing intent instead of making a second one.
- **The intent is bound to what it asks for, and to where it was sent.** It records the caller,
  the operation, a fingerprint of the request's contents and, before the first send, the receiver
  chosen. The same intent ID arriving with different contents is rejected.
- **A receiver commits the effect and its record of the intent together**, in one durable step, so a
  crash leaves either both or neither. After a restart it still recognizes the intent.
- **A repeated intent gets the original answer, after a fresh authority check.** The receiver
  re-checks that the caller is still allowed before returning a stored result: a suspended device
  doesn't get one by retrying.
- **An intent says when it ends.** The intent records the time after which it must no longer be
  started, and every request under it carries that time beneath the caller's signature. A receiver
  never starts a request past that time: it answers from its record where it has one, and *needs
  checking* otherwise. It forgets an intent only once that time has passed on its own clock, which
  never runs behind its time floor ([Identity.md](Identity.md#when-a-suspension-bites)), plus the
  skew the freshness rule allows. So an intent is never forgotten while a request for it could
  still be started, and both halves of the rule are judged on one clock: the receiver's. A caller
  with a slow clock can no longer retry into a receiver that has forgotten. A receiver states the
  longest end it accepts, and refuses an intent that asks for more.
- **"Timed out" therefore means "outcome unknown, and a retry before the intent's end is safe".**
  After the end, a timed-out intent becomes *needs checking*, as for outside systems below.
- **A retry goes to the receiver the intent is bound to.** Where several machines could answer —
  the hosts of a merge active object — a timed-out intent is retried only at the same one. Another
  host may not have heard of the intent yet and would run it a second time. *Unreachable* promises
  that nothing was sent, but it frees the intent for a different host only if no earlier attempt
  was sent. Once one attempt has ended as anything else, the intent stays with that receiver until
  it is resolved, however often the receiver is unreachable afterwards.
- **A retry says that it is one.** The caller records with the intent that it has sent it. Only the
  first send goes unmarked, and a caller that can't be sure, after a restart, marks the send. A
  send that ended *unreachable* does not count, since nothing was sent.
- **A receiver that is not the one an intent was first sent to — an heir, another host — never
  runs a marked retry it has no record of.** It answers *needs checking*. An heir that took over
  from a start below the first attempt is the case this is for
  ([Objects.md](Objects.md#the-deciding-device-is-fixed)).
- **An intent made while serving another is derived from it.** Its ID is computed from the parent
  intent and the position of the call within it, not made up fresh. If the work is run again —
  after a crash, or by mistake on another host — it asks for the same things under the same IDs.
- **A merge write needs no intent.** A change is named by its hash, so applying it twice is applying
  it once.
- **Deadlines propagate.** A call made on behalf of another inherits what is left of the caller's
  deadline, so a chain of calls can't outlive the request that started it. The one exception is an
  intent that an active object has kept as pending: its caller has been answered, and each later
  attempt takes a deadline of its own ([ActiveObjects.md](ActiveObjects.md#calls)).
- **Reads need no intent**, but only operations an interface **declares** free of side effects count
  as reads. Anything not declared as a read is treated as a write.

### Looking an outcome up

After *needs checking* no retry is allowed, and the caller can still ask what became of its write
*(follows, [ADR-116](ADR/ADR-116-looking-an-outcome-up.md))*. A lookup never starts the work, also
where the receiver has no record of it. It needs the same authority as a retry, checked afresh, and
goes to the receiver the intent was first sent to. There are three answers:

- **It happened**, with the reply that was given then.
- **It did not, and never will.** Only that first receiver says so, and only when the intent's end
  and the allowed skew have passed on its own clock, nothing of the work is still open, and it has
  forgotten nothing that could have been this intent. It records the answer durably before it gives
  it, so a late copy of the request finds it and is not started. The caller may then ask for the
  same thing again, as a new intent.
- **Still unknown**: everything else. An heir or another host that has no record gives this answer,
  and so does a receiver nobody can reach.

The first two resolve the intent. After the third the caller may ask again later, or you decide.

### Outside systems

**No outside system is reachable in the first design.** NeuronCore speaks only its own protocol over
UDP ([Vision.md](Vision.md#scope-of-the-first-design)), and the systems below speak HTTPS. The rules
in this section are kept, and are exercised against **mocks**: NeuronCore machines labelled as
outside systems, which behave as the authority over their own effects. Reaching a real one is not
part of this design.

A hotel, a bank or an airline doesn't run NeuronCore. It is the authority over its own effects, and
it keeps our guarantees only as far as it promises to. Each interface to an outside system therefore
declares:

- **Whether it honors an idempotency key**, and if so, its scope and how long the provider remembers
  it. Within that, the intent ID is sent as the key, and a timeout means *retry is safe*.
- **How to look an outcome up**, for example by querying a booking reference.

Where neither applies, or the provider's retention has passed, a timeout means *needs checking*.
The call is never retried automatically. The outcome is looked up, waits for the provider's
receipt, or is put to you. What an interface can promise, and what a lookup makes of each answer, is in
[ADR-093](ADR/ADR-093-machines-that-are-not-yours.md) (not yet reviewed).

## Evidence for results

A result computed on another machine carries **evidence** of how it was produced:

- which machine computed it, and its signature over the result;
- the hash of the component that ran, and of the inputs it was given;
- when it was computed;
- for secure hardware, the attestation report, which is checked for freshness and against a policy
  saying which hardware and which measurements are acceptable.

**Every call that may run on untrusted compute states the evidence it requires.** Three common
policies have names, from strongest to weakest:

| Policy | Requires |
|---|---|
| **Yours** | Computed on one of your devices, or re-run on one of them with the recorded inputs and found to match |
| **Attested** | A fresh attestation, for this component and these inputs, that passes the attestation policy |
| **Signed** | The executing machine's signature over this component, these inputs and this result |

A result whose evidence falls short is not returned; the call fails as *not trusted*. **Even a
result that qualifies is a proposal**: a device of yours checks it against the caller's policy and
only then commits it into your objects. Meeting a policy says how the result was made, not that it
suits every use, so the policy is chosen per use, not per machine. What is checked for each policy, and
what stays the machine's word, is in
[ADR-092](ADR/ADR-092-evidence-and-what-each-policy-checks.md) (not yet reviewed).

## Showing it to you

**Every pending or failed state is shown on the object it belongs to, where you see that object**:

- *not yet synced* on a document;
- *not confirmed* or *waiting for approval* on a booking;
- *not available offline*, and *ready offline* or *not ready offline*, on a task or file;
- *held for review* on changes from a suspended or removed device, and on an object whose removed
  deciding device made a decision above its heir's start;
- *suspended* on a device, until a root key lifts it or removes the device
  ([Identity.md](Identity.md#device-lifecycle));
- *forked* on a device whose signing chain has two links with one number, and *wrong clock* on a
  device whose signed times the others refuse;
- *pending* on an active object that still has an intent to complete, with the host that owns it
  ([ActiveObjects.md](ActiveObjects.md#calls));
- *needs checking* on the object an intent was made for, when its outcome is unknown and no retry
  is allowed, with what its interface offers: look it up, wait for a receipt, or say yourself
  whether it happened;
- *contested* on your identity, if your two root keys conflict;
- the backup's age, and whether a restore is verified, stale, incomplete or of unknown freshness
  ([Objects.md](Objects.md#backup-manifests-and-the-checkpoint)).

How the marks look, and which of them something can already say today, is in
[ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md#where-a-state-is-shown).

Nothing waits in a hidden queue. A central view of everything pending across your devices is not
part of the first design.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Retention.** The longest end a receiver accepts for an intent, and how a caller chooses one.
- **Attestation policy.** Which secure hardware is accepted, with which measurements and how fresh.
- **A central view** of everything pending, if in-place marks prove too easy to miss.
