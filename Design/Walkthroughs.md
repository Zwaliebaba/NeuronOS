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
| J | 5 | Two devices stolen together could co-sign their way to your whole identity, while you, with no device, could do nothing. | **Suspend fast, change slowly.** Any one device suspends another at once, reversibly. Adding or removing a device takes a root key, or two interactive devices and a waiting period that **any** device may cancel — even a suspended one. A root key lifts suspensions. *Refined by the external architecture review: a two-device addition grants nothing until every device has acknowledged it, and suspension bites on each device when it learns of it. The two-device path and its waiting period were then removed by walkthrough 3, gap V.* | [Identity](Identity.md#device-lifecycle) |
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

## 3. Center and edge

**Run:** 2026-12-06, after three decisions by the owner: NeuronOS is a closed world over UDP only,
with no outside systems; the off-site backup moves from cloud storage to a storage node; and objects
can be run on central and edge nodes ([ActiveObjects.md](ActiveObjects.md)). It tests what neither
earlier walkthrough touched: code that runs on machines you are not sitting at, and what a cut
between them does.

**Setup:** a laptop and a server as home devices, a phone, a central node on a rented machine, an
edge node at a site, and two storage nodes elsewhere.

**Scenario:**

1. In a task, you create two active objects: a merge object for the site, and an object decided by
   the central node.
2. You place them: the merge object on the edge node and the central node, the other on the central
   node.
3. At the site, your phone calls the merge object on the edge node, which calls the central object.
4. The site's link is cut. The phone keeps calling.
5. The link returns.
6. The edge node is stolen.
7. Walkthrough 2, step 6, again: a fire and a stolen bag, recovering from a storage node.

**Gaps found, and how they were closed.** Gaps Q, S and V to Y were put to the owner as questions
and closed by the owner's answers.

| Gap | Step | Problem | Resolution | Where |
|---|---|---|---|---|
| O | 1 | "Service" already names an operating-system process in AGENTS.md §2, so a second meaning would make every sentence about one ambiguous. | The thing you run is an **active object**; a service stays what it was. | [ActiveObjects](ActiveObjects.md#what-an-active-object-is) |
| P | 1 | Nothing said how many instances of an active object may run, or where. | **Activation follows the consistency mode**: any host for a merge object, the one fixed device for the other two. | [ActiveObjects](ActiveObjects.md#where-it-runs) |
| Q | 2 | Placement ranked every machine of yours, so the ranking could hand a node the keys to anything. | A node is **cleared only for what is placed on it**, and a **hosting set**, decided by the task's deciding device, is the only way in. Placement ranks inside it. | [ActiveObjects](ActiveObjects.md#hosting) |
| R | 2 | A central node holding everything would be a trusted off-site copy in a datacenter, which the storage-node decision had just ruled out. | **A central node is scoped like an edge node.** | [ActiveObjects](ActiveObjects.md#nodes) |
| S | 3 | An active object calls other objects, but a token is bound to its holder's key, and an object hosted on two machines has no key that isn't copied. | **No key; the host signs**, presenting the object's capability and its own hosting decision. | [ActiveObjects](ActiveObjects.md#authority) |
| T | 4 | The edge object's call to the center fails, and nothing said where the unfinished work waits. | The **intent stays in the edge object's own state**, shown as pending on it, and is retried within the horizon. | [ActiveObjects](ActiveObjects.md#calls) |
| U | 7 | Cloud storage is reachable only over HTTPS. | The off-site copy is a **storage node** speaking the NeuronOS protocol, with the checkpoint on a second one. It has a key of its own, which you keep with its address. | [Objects](Objects.md#off-site-backup), [Identity](Identity.md#recovery-from-total-loss) |
| V | 4 | A two-device addition was final only once every device had acknowledged it. A cut-off edge node can't, so the path would rarely finish, and a stolen node could cancel your changes. | **A root key for every change to your devices.** The two-device path, its waiting period, acknowledgments and cancels are removed. Any interactive device still suspends. | [Identity](Identity.md#device-lifecycle) |
| W | 3 | An activation handles one call at a time, and a caller kept waiting could only time out, with the effect *unknown* when it was *none*. AGENTS.md R20 named a conflicting write that the outcome set lacked. | Two outcomes, both with effect *none*: **busy** and **conflict**. | [Failure](Failure.md#outcomes), [ActiveObjects](ActiveObjects.md#calls) |
| X | 4 | A device stayed fresh by syncing with any other device, including a suspended one hiding its own suspension. | For a privileged call, a sync counts only with a device **other than the caller**. Two stolen devices vouching for each other is the accepted limit. | [Identity](Identity.md#when-a-suspension-bites) |
| Y | 7 | The backup sends the ciphertext of sensitive tasks off your devices, and AGENTS.md R23 allowed no byte out except through the egress check. | **The backup passes the egress check under a rule of its own**: only to the storage nodes you named, only ciphertext and signed metadata. | [Execution](Execution.md#egress), AGENTS.md R23 |

**What held without change:** sibling instances for the merge object during the cut (step 4);
*unreachable* for the central object, with effect *none* (step 4); merging and a single completion of
the pending intent under its intent ID (step 5); suspending and removing the stolen node, a new key
epoch for exactly the objects it could read, and its unseen changes held for review (step 6); a
frozen object and a new one for anything a lost machine decided, which is the accepted cost of no
failover (step 6); and the whole of recovery, with a storage node where the cloud provider was
(step 7).

**Walkthroughs 1 and 2 under the closed world.** In walkthrough 1, the hotel (step 3), the cloud AI
model (step 3) and the edge machine (step 4) are mocks: NeuronOS machines labelled as an outside
system or as untrusted compute. Every resolution there holds against the mocks. In walkthrough 2,
"ordinary cloud storage" in gap L reads as a storage node, by gap U above. Its steps 2 to 4 use a
root key for every addition and removal, which they already did. In step 5 the thief with your
laptop and phone can suspend your server and nothing more, and you need a root key before a newly
bought device can join.
