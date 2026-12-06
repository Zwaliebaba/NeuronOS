# NeuronOS — Vision

The owner's statement of what NeuronOS is. It states the target; it does not yet decide how any of
it is built. Each open topic at the end becomes a design document, or an ADR under `ADR/`, when it
is taken up. [`AGENTS.md`](../AGENTS.md) cites this file as the source of its design-derived rules
(R19 onward); a change here that changes one of those rules changes AGENTS.md in the same commit.

## The thesis

NeuronOS is an **internet-native operating system**: an OS whose primitives assume the network.
The machine is a cache and an execution site, not the place where your computing lives.

## Five characteristics

### Identity

There is no local UID. People, devices, workloads and agents hold self-certifying cryptographic
identities, with no central authority, and authority comes from scoped, delegable, revocable
capabilities rather than ACLs.

*Changed 2026-12-06:* this first read "cryptographic identities in a blockchain". What was wanted
from the blockchain was no central authority, which self-certifying identifiers with per-identity
key-event logs provide without a shared ledger. See [Identity.md](Identity.md).

### State

Paths give way to content-addressed, versioned, encrypted objects that are local-first and synced.
The OS exposes the consistency choice: CRDT-style merge for documents, consensus for anything like a
booking or a payment.

### Execution

Apps are signed Wasm components with typed interfaces, fetched on demand. The scheduler places them
on device, edge or cloud by latency, cost, energy and data residency.

### Failure

Partition, latency and partial trust are visible in the API.

### Interface

A persistent workspace follows you across devices, organized around tasks. Agents run as separate
principals with their own budgets, permissions and audit trail.

## The architecture

A small **capability microkernel in C**, with a **Wasm runtime**, an **object store** and an
**identity broker** above it.

## Scope of the first design

- **A research prototype.** Designed to be buildable, as a demonstrator of the ideas, not as a
  daily-use system. Where purity and practicality conflict, the design leans practical enough to
  build.
- **One person, across their own devices.** For example a laptop, a phone and a server. Sharing
  with other people, and the open internet, are later extensions, and the first design stays
  extensible towards them rather than designing for them.
- **The threat model** is in [Identity.md](Identity.md#trust-and-threats). In scope: lost or stolen
  devices, including several at once; losing every device; untrusted compute; and untrusted storage
  for the off-site backup only. Not in scope yet: untrusted storage in general, and malicious apps
  or agents.

## Settled topics

- **Identity, capabilities and trust** — [Identity.md](Identity.md).
- **Objects, sync and consistency** — [Objects.md](Objects.md).
- **Execution and placement** — [Execution.md](Execution.md).
- **The failure model** — [Failure.md](Failure.md).
- **The workspace and agents** — [Workspace.md](Workspace.md).

The five are checked against each other by scenario walkthroughs in
[Walkthroughs.md](Walkthroughs.md).

## Open topics

Not decided. Listed so that nobody mistakes silence for a decision. Each one is the owner's to
settle, and gets written down before code depends on it.

- **Boot and platform** — how the kernel is loaded, the memory map it is handed, what runs first.
- **The kernel object and capability model** — which kernel objects exist, how a capability is
  derived, narrowed, delegated and revoked, and how kernel memory is accounted.
- **IPC** — synchronous or asynchronous, what a message carries, how capabilities travel in one.
- **Networking and drivers** — the network stack, and the first devices worth supporting.
- **Display and input** — how a view draws and takes input: graphics, windows, fonts and
  accessibility ([Workspace.md](Workspace.md#deferred)).
