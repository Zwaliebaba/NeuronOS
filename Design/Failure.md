# The failure model

**Status:** first design, agreed with the owner on 2026-12-06, and revised the same day after the
[walkthrough](Walkthroughs.md). It gathers into one model the failure
vocabulary that [Identity.md](Identity.md), [Objects.md](Objects.md) and
[Execution.md](Execution.md) each introduced. AGENTS.md R20 and R22 are the coding rules that come
from it.

Entries marked *(follows)* were not asked as separate questions. They are consequences of a decision
above them, written down so that they can be challenged.

## The principle

The vision says that partition, latency and partial trust are visible in the API. Concretely:

- **Partition:** an operation never hangs or silently queues because another machine is away. It
  reports *which* kind of not-happening occurred.
- **Latency:** every operation that may leave the machine takes a **deadline**. The shared
  description of your machines ([Execution.md](Execution.md#placement)) gives the expected latency
  before a call is made, not only after it is late *(follows)*.
- **Partial trust:** a result says how far it can be believed, and the caller says how far it needs
  to be.

## Outcomes

An operation that may involve another machine ends in exactly one of these. The set is **fixed by
the OS**. An app may attach its own typed detail to a failure, but cannot add a kind, so every
caller handles every kind.

**The operation went ahead:**

| Outcome | Meaning | Comes from |
|---|---|---|
| **Done** | Complete. A result from untrusted compute carries its trust level. | — |
| **Not yet synced** | A merge write was accepted locally and reaches your other devices when they meet. | merge objects |
| **Not confirmed** | An outside system, such as an airline or a bank, has not confirmed yet. | outside systems |
| **Waiting for approval** | An agent's action needs your approval and hasn't had it yet, for example because you are offline. | agents ([Workspace.md](Workspace.md#approval)) |

**The operation failed, and nothing happened:**

| Failure | Meaning | Comes from |
|---|---|---|
| **Not available offline** | No reachable device holds the object. | cache devices |
| **Not committed** | The object's deciding device is unreachable. | objects decided by one device |
| **Unreachable** | The target machine could not be contacted at all. | calls between machines |
| **Rejected** | The capability presented is invalid, expired or revoked. | every capability check |

**The operation failed, and its effect is uncertain:**

| Failure | Meaning |
|---|---|
| **Not trusted** | The work ran, but its result is below the trust level the caller required, so it is withheld. |
| **Timed out** | The deadline passed with no answer. **The operation may or may not have happened.** Whether a retry is safe depends on the receiver ([below](#outside-systems)). |

## Timeouts and request IDs

A timeout is the one failure whose outcome is unknown: the request may have run, with only the reply
lost. So:

- **Every write that may leave the machine carries a unique request ID.**
- **The receiver remembers the IDs it has handled**, and answers a repeated ID with the original
  result instead of doing the work again.
- **"Timed out" therefore means "outcome unknown, and a retry is safe".** Retrying with the same ID
  either does the work once or returns the answer that was lost.
- **Reads need no request ID** *(follows)*. Repeating a read changes nothing.

### Outside systems

A hotel, a bank or an airline doesn't run NeuronOS and doesn't know about our request IDs, so the
guarantee above holds only where the receiver keeps it:

- **An outside system that honors an idempotency key** — many payment and booking interfaces do —
  is sent the request ID as that key, and a timeout there means *retry is safe*, as above.
- **An outside system that doesn't** makes a timeout mean **"unknown, needs checking"**. The call
  is never retried blindly. The caller checks the outcome — for example by looking up the
  booking — or asks you.
- **An interface to an outside system declares which of the two it is** *(follows)*. The caller
  then knows, before it calls, what a timeout will mean.
- **Deadlines propagate** *(follows)*. A call made on behalf of another inherits what is left of the
  caller's deadline, so a chain of calls can't outlive the request that started it.

## Trust levels

A result from another machine carries one of these trust levels, from strongest to weakest
*(follows: the order)*:

| Level | Meaning |
|---|---|
| **Yours** | Computed on one of your devices, or re-run on one of them and found to match |
| **Attested** | Computed on untrusted compute inside secure hardware that vouched for it |
| **Signed** | Computed on untrusted compute that signed it, with nothing more to back it up |

**Every call that may run on untrusted compute states the minimum trust level it accepts.** A result
below that minimum is not returned; the call fails as *not trusted*. An app cannot use a weak result
by accident, and asking for *yours* on untrusted compute means the result is re-run on your own
device before it is returned.

## Showing it to you

**Every pending or failed state is shown on the object it belongs to, where you see that object**:
a *not yet synced* mark on a document, *not confirmed* or *waiting for approval* on a booking,
*not available offline* on a file the phone can't fetch, *held for review* on changes from a
suspended or removed device, and *pending, can be cancelled until …* on an identity change that is
waiting out its waiting period ([Identity.md](Identity.md#device-lifecycle)). Nothing waits in a hidden queue. A central view of everything pending
across your devices is not part of the first design.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **Request-ID retention.** How long a receiver remembers handled IDs. It must be at least as long as
  the longest a caller keeps retrying.
- **Encoding.** How outcomes, details and trust levels are encoded in WIT.
- **Appearance.** How the in-place marks look and behave.
- **A central view** of everything pending, if in-place marks prove too easy to miss.
