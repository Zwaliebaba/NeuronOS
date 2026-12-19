# The failure model

**Status:** first design, agreed with the owner on 2026-12-06, revised the same day after the
[walkthroughs](Walkthroughs.md) and after the external architecture review; walkthrough 3
added the outcomes *busy* and *conflict*, and walkthrough 4 the rules for where a retry goes. It
gathers into one model the failure vocabulary that
[Identity.md](Identity.md), [Objects.md](Objects.md) and [Execution.md](Execution.md) each
introduced. AGENTS.md R20 and R22 are the coding rules that come from it.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. Entries marked *(review)* were adopted from the external architecture review. Both are
written down so that they can be challenged.

## The principle

The vision says that partition, latency and partial trust are visible in the API. Concretely:

- **Partition:** an operation never hangs or silently queues because another machine is away. It
  reports *which* kind of not-happening occurred.
- **Latency:** every operation that may leave the machine takes a **deadline**. The shared
  description of your machines ([Execution.md](Execution.md#placement)) gives the expected latency
  before a call is made, not only after it is late. A deadline bounds how long the caller waits, **not
  when the effect happens**: an effect can still land after the caller has stopped waiting, which is
  why intents exist ([below](#intents-and-safe-retries)).
- **Partial trust:** a result carries evidence of how it was produced, and the caller says what
  evidence it needs.

## Outcomes

An operation that may involve another machine ends in exactly one of these. An operation across a
splittable link between two components of one app is such an operation, wherever the two are
running ([Components.md](Components.md#components-and-links)). The set is **fixed by NeuronOS**.
An app may attach its own typed detail to a failure, but cannot add a kind, so every caller
handles every kind.

**Every outcome states plainly what happened to the effect** *(review)*: *none* (nothing happened),
*done*, or *unknown*. Callers don't have to infer it from the outcome's name.

| Outcome | Effect | Meaning | Comes from |
|---|---|---|---|
| **Done** | done | Complete. A result from untrusted compute comes with its evidence. | — |
| **Not yet synced** | done locally | A merge write was accepted locally and reaches your other devices when they meet. | merge objects |
| **Not confirmed** | unknown, pending | An outside system, such as an airline or a bank, has not confirmed yet. | outside systems |
| **Waiting for approval** | none yet | An agent's action needs your approval and hasn't had it, for example because you are offline. Nothing has been sent. | agents ([Workspace.md](Workspace.md#approval)) |
| **Not available offline** | none | No reachable device holds the object. | cache devices |
| **Not committed** | none | The object's deciding device is unreachable. | objects decided by one device, egress, the effects journal |
| **Conflict** | none | The deciding device was reached, and refused the write because another write it had already put in order came first. | objects decided by one device |
| **Busy** | none | The receiver did not start the work, because it had too much waiting. Trying again later is safe. | active objects ([ActiveObjects.md](ActiveObjects.md#calls)), any receiver |
| **Unreachable** | none | The target machine could not be contacted at all, so the request was never sent. | calls between machines |
| **Rejected** | none | The capability presented is invalid, expired or revoked. | every capability check |
| **Unsupported version** | none | The data or the call uses an encoding version this device doesn't support. | [Objects.md](Objects.md#what-an-object-is) |
| **Not trusted** | done remotely, nothing committed | The work ran on untrusted compute, but its evidence doesn't meet the caller's policy, so its result is withheld and nothing is committed. | untrusted compute |
| **Timed out** | unknown | The deadline passed with no answer. **The operation may or may not have happened.** Whether a retry is safe depends on the receiver. | calls between machines |

**Unreachable promises that nothing was sent.** A request that was sent and never answered may have
arrived, and is *timed out*. So the transport confirms, with a round trip, that the other machine is
there before it sends any request; that requirement is part of the networking design
([Vision.md](Vision.md#open-topics)).

**Not committed and unreachable both mean that nothing happened**, and a caller may treat them
alike. They differ in what they tell you: *unreachable* is about the machine you called, *not
committed* about a deciding device that the work needed further along.

## Intents and safe retries

A timeout is the failure that leaves the outcome unknown with nobody due to report it: the request
may have run, with only the reply lost. A request ID on its own doesn't make a retry safe. The
receiver may restart and forget it, and two sibling instances may start the same booking under two
different IDs. So retries rest on **intents** *(review)*:

- **One intent per logical action, recorded before anything is sent.** The caller creates an intent
  ID for the action — this booking, not this attempt — and stores it durably first. Every attempt
  and every retry carries the same intent ID. A sibling instance that wants the same action finds
  the existing intent instead of making a second one.
- **The intent is bound to what it asks for.** It records the caller, the operation and a
  fingerprint of the request's contents. The same intent ID arriving with different contents is
  rejected.
- **A receiver commits the effect and its record of the intent together**, in one durable step, so a
  crash leaves either both or neither. After a restart it still recognizes the intent.
- **A repeated intent gets the original answer, after a fresh authority check.** The receiver
  re-checks that the caller is still allowed before returning a stored result: a suspended device
  doesn't get one by retrying.
- **Retries stop at a horizon.** A receiver remembers intents for a stated retention period, and a
  caller retries only within it. After that, a timed-out intent becomes **unknown, needs checking**,
  as for outside systems below.
- **"Timed out" therefore means "outcome unknown, and a retry within the horizon is safe".**
- **A retry goes to the receiver the request was sent to.** Where several machines could answer —
  the hosts of a merge active object — a timed-out intent is retried only at the same one. Another
  host may not have heard of the intent yet and would run it a second time. A different host is
  tried only after *unreachable*, which promises that nothing was sent.
- **An intent made while serving another is derived from it.** Its ID is computed from the parent
  intent and the position of the call within it, not made up fresh. If the work is run again —
  after a crash, or by mistake on another host — it asks for the same things under the same IDs.
- **A merge write needs no intent.** A change is named by its hash, so applying it twice is applying
  it once.
- **Deadlines propagate.** A call made on behalf of another inherits what is left of the caller's
  deadline, so a chain of calls can't outlive the request that started it.
- **Reads need no intent**, but only operations an interface **declares** free of side effects count
  as reads *(review)*. Anything not declared as a read is treated as a write.

### Outside systems

**No outside system is reachable in the first design.** NeuronOS speaks only its own protocol over
UDP ([Vision.md](Vision.md#scope-of-the-first-design)), and the systems below speak HTTPS. The rules
in this section are kept, and are exercised against **mocks**: NeuronOS machines labelled as outside
systems, which behave as the authority over their own effects. Reaching a real one is not part of
this design.

A hotel, a bank or an airline doesn't run NeuronOS. It is the authority over its own effects, and it
keeps our guarantees only as far as it promises to. Each interface to an outside system therefore
declares *(review)*:

- **Whether it honors an idempotency key**, and if so, its scope and how long the provider remembers
  it. Within that, the intent ID is sent as the key, and a timeout means *retry is safe*.
- **How to look an outcome up**, for example by querying a booking reference.

Where neither applies, or the provider's retention has passed, a timeout means **unknown, needs
checking**. The call is never retried automatically. The outcome is looked up, waits for the
provider's receipt, or is put to you.

## Evidence for results

A result computed on another machine carries **evidence** of how it was produced *(review)*:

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

A result whose evidence falls short is not returned; the call fails as *not trusted*. **Even a result
that qualifies is a proposal**: a device of yours checks it against the caller's policy and only then
commits it into your objects. Meeting a policy says how the result was made, not that it suits every
use, so the policy is chosen per use, not per machine.

## Showing it to you

**Every pending or failed state is shown on the object it belongs to, where you see that object**:

- *not yet synced* on a document;
- *not confirmed* or *waiting for approval* on a booking;
- *not available offline*, and *ready offline* or *not ready offline*, on a task or file;
- *held for review* on changes from a suspended or removed device;
- *suspended* on a device, until a root key lifts it or removes the device
  ([Identity.md](Identity.md#device-lifecycle));
- *pending* on an active object that still has an intent to complete
  ([ActiveObjects.md](ActiveObjects.md#calls));
- *contested* on your identity, if your two root keys conflict;
- the backup's age, and whether a restore is verified, stale, incomplete or of unknown freshness
  ([Objects.md](Objects.md#backup-manifests-and-the-checkpoint)).

Nothing waits in a hidden queue. A central view of everything pending across your devices is not
part of the first design.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Retention.** How long receivers remember intents, and the matching retry horizon for callers.
- **Encoding.** How outcomes, details and evidence are written in an interface
  ([Components.md](Components.md#interfaces)).
- **Attestation policy.** Which secure hardware is accepted, with which measurements and how fresh.
- **Appearance.** How the in-place marks look and behave.
- **A central view** of everything pending, if in-place marks prove too easy to miss.
