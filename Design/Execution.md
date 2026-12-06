# Execution and placement

**Status:** first design, agreed with the owner on 2026-12-06, and revised the same day after the
[walkthrough](Walkthroughs.md). It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design), and builds on [Identity.md](Identity.md) for
principals, capabilities and trust, and on [Objects.md](Objects.md) for state.

Entries marked *(follows)* were not asked as separate questions. They are consequences of a decision
above them, written down so that they can be challenged.

## Components

- **An app is a Wasm component**, stored as a blob and fetched by hash like any other object
  ([Objects.md](Objects.md#what-an-object-is)).
- **It is signed by its publisher, and the signature is checked before it runs.** Apps are trusted
  for now ([Identity.md](Identity.md#trust-and-threats)), and for now the only accepted publisher is
  you. An app you didn't write runs once you **countersign** it, which is how you say you trust it
  *(follows)*. Accepting other publishers' signatures directly is a later extension.
- **Its typed interface is its request for authority.** The interfaces a component imports (its WIT
  imports) list what it needs. Starting it means handing it a capability for each of them, and it
  can reach nothing it wasn't handed (AGENTS.md R19).

## Instances

An **instance** is a component, the capabilities it was handed, and the machine it runs on.

- **No state lives only in an instance.** Everything an app needs to keep is written to objects.
- **Moving an instance means restarting it elsewhere.** The instance stops on one machine and starts
  fresh on another, and its state is already wherever its objects are. There is no live migration.
- **Work done since the instance's last object write is lost on a move** *(follows)*. Apps write their
  progress to objects as they go, and a long computation records checkpoints.
- **When an app's work is unreachable, the device you are on starts its own.** If your phone is
  offline and the task's work is running on the laptop, the phone starts a second work instance
  locally. The task's objects are already there, because unfinished tasks are pinned everywhere
  ([Objects.md](Objects.md#where-data-lives)). The two instances write the same objects, merge
  objects reconcile their changes when the devices meet, and an object decided by one device fails
  as *not committed* on the side that can't reach its deciding device.
- **Every app must therefore tolerate a sibling instance** running on another device at the same
  time, writing the same objects. Because no state lives only in an instance, this is the same
  discipline that makes moving an instance possible, not a new one.

## Machines

| Machine | Trusted | Holds data | Example |
|---|---|---|---|
| **Your devices** | Yes | Home: everything. Cache: recent and pinned objects. | laptop, phone, server |
| **Untrusted compute** | No | Only what an instance placed there is given | an edge node, a cloud VM |

Untrusted compute sees everything it is given, so the sensitivity rule below decides what it may be
given at all. What it is given is content, never an object's key
([Objects.md](Objects.md#encryption-and-keys)).

## Placement

**The device you start an app on decides where it runs.** There is no central scheduler, so placement
works offline and has no single point of failure. To decide, each device reads a shared description
of your machines: their hardware, trust, measured latency, cost and current energy state. That
description is itself a merged object, synced across your devices *(follows)*.

A placement is made in two steps:

1. **Hard constraints filter the candidate machines:**
   - Sensitive data never goes to an untrusted machine. Sensitivity is set per task
     ([Workspace.md](Workspace.md#sensitivity)).
   - The machine can reach the objects the instance needs.
   - The machine has any hardware the component requires, such as a GPU.
   - The capabilities the instance needs are valid there.
2. **The remaining candidates are ranked** by latency, cost and energy, with weights you set. Weights
   can depend on the situation: a phone on battery weights energy more heavily.

**"Run where the data is"** is the default ranking, and it settles most cases by itself.

**Every placement explains itself**, for example "ran on server: the data lives there, and the phone
is on battery". You can override any placement, and the override is recorded.

## Calls between machines

**A call to a service on another machine uses the same typed WIT interface as a local call.** What
differs is that a call which may leave the machine is never allowed to look local (AGENTS.md R20):

- It takes a deadline.
- It can return the failure kinds that only remote calls have: timed out, unreachable, not trusted.
- Its result carries a trust label when it was computed on untrusted compute.

The capability the call exercises travels with it as a signed token, which the identity broker on
the receiving machine checks ([Identity.md](Identity.md#capabilities)). The exact failure
vocabulary is the subject of the failure-model design.

## Checking results by re-running

A result from untrusted compute can be checked by running the same component on the same inputs
somewhere trusted and comparing. That only works if execution is deterministic, so **a component
whose results are to be checked must run deterministically** *(follows)*:

- It is given no wall-clock time and no randomness, or only values recorded and replayed with its
  inputs.
- It uses none of Wasm's few non-deterministic corners: threads, relaxed SIMD, and NaN bit patterns.

## The runtime

**The Wasm runtime is an interpreter first.** It is smaller, easier to get right in-house
(AGENTS.md R14), and easy to make deterministic. A compiler is added later where measurements show
speed matters, and is an ADR with those measurements in it.

The runtime is a user-space service ([AGENTS.md §2](../AGENTS.md#2-repository-shape)), not part of the
kernel.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **The WIT interfaces the OS offers** to components.
- **Formats.** The component binary format and the component signature format.
- **Isolation.** How instances are isolated from one another on one machine: one instance per
  process, or many instances inside one runtime process.
- **Measurement.** How latency, cost and energy are measured, and how often.
- **Untrusted compute.** How it is found, paid for and connected to. For the prototype it can be a
  machine you label untrusted.
- **The compiler**, and when it is worth having.
- **Accelerators.** GPU and other accelerator access.
