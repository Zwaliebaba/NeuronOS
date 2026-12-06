# Walkthroughs

A walkthrough traces one concrete scenario step by step through every design document, to find the
places where documents written one at a time don't fit together. Each gap it finds is fixed in the
documents, and recorded here with where the fix landed.

**Run the walkthroughs again after any significant design change.** A scenario that passed before a
change and gets stuck after it has found a regression in the design, at the cheapest moment to find
one.

## 1. The Lisbon trip

**Run:** 2026-12-06, over the first designs of [Identity](Identity.md), [Objects](Objects.md),
[Execution](Execution.md), [Failure](Failure.md) and [Workspace](Workspace.md).

**Setup:** a laptop and a server as home devices, a phone as a cache device, the root key on a
hardware security key at home.

**Scenario:**

1. You start the task "Plan the Lisbon trip" on the laptop, and take notes in it.
2. You continue on the phone, on a train with no signal.
3. An agent, delegated to the task with a budget, books a hotel using a cloud AI model.
4. The agent ranks hotel options on an untrusted edge machine.
5. You lose the phone.

**Gaps found, and how they were closed:**

| Gap | Step | Problem | Resolution | Where |
|---|---|---|---|---|
| A | — | The key-event log is written from several devices and fit none of the three consistency modes. Conflicts in it are a security question. | The log may branch and merges by its own rule: **a removal overrides** anything the removed device signed that the removers hadn't seen. | [Identity](Identity.md#concurrent-identity-events), [Objects](Objects.md#consistency) |
| B | 2 | A task started on the laptop wasn't on the phone when it went offline. | **Unfinished tasks are pinned on every device**, objects and app components both. | [Objects](Objects.md#where-data-lives), [Workspace](Workspace.md#tasks-not-apps) |
| C | 2 | The task's work ran on the laptop, which the phone couldn't reach offline. | The device you're on **starts its own work instance** when the existing one is unreachable, and every app tolerates a sibling instance. | [Execution](Execution.md#instances), [Workspace](Workspace.md#views-and-work) |
| D | 3 | Nothing said who decides what is sensitive. | **Sensitivity is per task and defaults to sensitive**. Objects inherit it, and an object in several tasks takes the strictest. | [Workspace](Workspace.md#sensitivity) |
| E | 3 | An agent calls its model every step, so approval per call would make agents unusable. | **Scoped, remembered approvals**: per agent, per task, per kind of effect, until the task ends. | [Workspace](Workspace.md#approval) |
| F | 3 | The hotel doesn't run NeuronOS, so our request IDs don't make retries safe there. | Outside systems declare whether they honor an **idempotency key**. If not, a timeout means *unknown, needs checking*, and the call is never retried blindly. | [Failure](Failure.md#outside-systems), AGENTS.md R22 |
| G | 4 | Giving edge compute an object's key exposed every version of that object, past and future. | **Untrusted compute gets content, never keys.** Your device writes its results. | [Objects](Objects.md#encryption-and-keys) |
| H | 5 | A headless server can't confirm a removal, so "two devices" collapsed to one device or to the root key. | Removal takes **two interactive devices, or one device and the hardware security key**. Headless devices never co-sign. Carry the spare key when travelling. *Superseded by walkthrough 2, gap J.* | [Identity](Identity.md#device-lifecycle) |
| I | 5 | A removed phone coming back online offers changes that may be yours or a thief's. | Those changes are **held for your review**, neither merged nor dropped. | [Identity](Identity.md#device-lifecycle), [Objects](Objects.md#consistency) |

**What held without change:** placing work where the data is, merge writes while offline (*not yet
synced*), *not confirmed* for the booking, trust levels on edge results, lazy re-keying after a
removal, and the accepted limit that a stolen device keeps what it already had.

**Also new:** the outcome *waiting for approval* ([Failure](Failure.md#outcomes)), for an agent's
action whose approval hasn't arrived yet.

## 2. From nothing, and back from nothing

**Run:** 2026-12-06, over the designs as revised by walkthrough 1. It tests what walkthrough 1
barely touched: creating an identity, adding and replacing things, and recovering from losses up to
losing almost everything.

**Setup:** day zero. You own a laptop and two hardware security keys; a phone and a home server
follow.

**Scenario:**

1. You create your identity on the laptop with a security key.
2. You add the phone, then the headless server.
3. You replace the laptop with a new one.
4. One security key goes missing.
5. Travelling, your bag is stolen: the laptop and the phone together.
6. The worst case: a fire at home destroys the server and the other security key, while the bag is
   gone. One security key survives.

**Gaps found, and how they were closed:**

| Gap | Step | Problem | Resolution | Where |
|---|---|---|---|---|
| J | 5 | Two devices stolen together could co-sign their way to your whole identity, while you, with no device, could do nothing. | **Suspend fast, change slowly.** Any one device suspends another at once, reversibly. Adding or removing a device takes a root key, or two interactive devices and a waiting period that **any** device may cancel — even a suspended one. A root key lifts suspensions. *Refined by the [review](Reviews.md), finding 1: a two-device addition grants nothing until every device has acknowledged it, and suspension bites on each device when it learns of it.* | [Identity](Identity.md#device-lifecycle) |
| K | 6 | Object keys were wrapped only for devices, so with every device gone nothing could read your data, even from a copy. | Every object key is also wrapped for a **recovery key** that either root security key can unlock. | [Objects](Objects.md#encryption-and-keys), [Identity](Identity.md#recovery-from-total-loss) |
| L | 6 | Every full copy of your data and key-event log was in one house. | An **off-site backup on ordinary cloud storage**, trusted with nothing: ciphertext named by hash, the signed key-event log, and the locked recovery key. | [Objects](Objects.md#off-site-backup) |
| M | 1, 4 | Security keys can't copy keys, so the "spare" was a different key with undefined powers. | **Two equal root keys**, either acting alone, each with its own pre-rotation. Losing one, the other replaces it. | [Identity](Identity.md#principals) |
| N | 2 | A headless server could not be paired securely: nothing proved the joining machine was yours. | It shows a **pairing code** on its console, which you type into the approving device. | [Identity](Identity.md#device-lifecycle) |

**What held without change:** creating an identity with no central party, adding the phone, and
replacing the laptop — including the lazy re-keying of objects after the old laptop's removal.

**What changed in scope:** untrusted storage is now in the threat model, **for the off-site backup
only** ([Identity](Identity.md#trust-and-threats)).

**Also new:** the states *suspended* and *pending, can be cancelled until …*
([Failure](Failure.md#showing-it-to-you)).
