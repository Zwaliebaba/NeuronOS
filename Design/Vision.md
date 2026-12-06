# NeuronOS — Vision

The owner's statement of what NeuronOS is. It states the target; it does not yet decide how any of
it is built. Each open topic at the end becomes a design document, or an ADR under `ADR/`, when it
is taken up. [`AGENTS.md`](../AGENTS.md) cites this file and the design documents as the sources of
its design-derived rules (R19 onward); a change that changes one of those rules changes AGENTS.md in
the same commit. Entries marked *(review)* were adopted from the external architecture review.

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
The OS exposes the consistency choice: CRDT-style merge for documents, and one deciding device for
anything that needs a single order.

*Changed 2026-12-06:* this first read "consensus for anything like a booking or a payment". The
first design has no consensus among your devices, and a booking or a payment is decided by the
outside system it is made with. See [Objects.md](Objects.md#consistency).

### Execution

Apps are signed Wasm components with typed interfaces, fetched on demand. The placement scheduler
places them on device, edge or cloud by latency, cost, energy and data residency. An object can be
bound to a component and called, so that code running on central and edge machines delivers
something.

*Changed 2026-12-06:* the last sentence was added. NeuronOS is not only a place where data lives; see
[ActiveObjects.md](ActiveObjects.md).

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
- **One person, across their own devices.** For example a laptop, a phone and a server, and the
  central and edge nodes that person runs active objects on. Sharing with other people, and the open
  internet, are later extensions, and the first design stays extensible towards them rather than
  designing for them.
- **A closed world, over UDP only.** Machines running NeuronOS talk to each other in its own
  protocol, carried in UDP. There is no TCP, no TLS and no HTTP, in any image (AGENTS.md R24).
  Nothing that is not NeuronOS is reachable: a hotel, a bank, a cloud AI model and ordinary cloud
  storage are all outside the first design, and appear in it only as mocks. Networks that block UDP
  are networks NeuronOS does not work on, which is the accepted limit.
- **The threat model** is in [Identity.md](Identity.md#trust-and-threats). In scope: lost or stolen
  devices, including several at once and including a node; losing every device; untrusted compute;
  and untrusted storage for the off-site backup only. Not in scope yet: untrusted storage in
  general, the operator of a rented node, and malicious apps or agents.
- **The first prototype is small on purpose, and comes in two stages** *(review)*. Both show the
  same thing: two machines explicitly enrolled as each other's peers, one standing in as the center
  and one as the edge; one owner-signed Wasm component reached through one WIT interface; one merge
  active object hosted on both and one active object decided by the central machine; fixture keys;
  and a link between them that can be cut, so that the edge is seen carrying on alone
  ([ActiveObjects.md](ActiveObjects.md#the-demonstrator)).
  1. **On a development machine.** The two machines are two processes, talking in the NeuronOS
     protocol over UDP. The object store, the identity broker, the Wasm runtime and the session run
     as they will later, built for the host as AGENTS.md §3 already requires of everything outside
     `Arch/`. This stage needs no kernel, no driver and no boot, and it is where the ideas are
     tested.
  2. **On the kernel.** The same code runs as services on the microkernel in two x86_64 QEMU
     guests, on an isolated emulated network that can be cut.

  Mock outside systems are not in either stage: they need a third machine, tasks and the effects
  journal, and follow later. It is enough to show the thesis — a program working with an object
  across machines, with authority, sync, deadlines and uncertainty in its interface — and the first
  stage is small enough for one developer to reach soon. Real hardware, the open internet and real
  secrets each need their own evidence first.

  *Changed 2026-12-06:* the prototype was two QEMU guests only, with mock outside systems. Nothing
  in it could have been shown before a boot loader, a kernel, drivers and a network stack existed
  ([Walkthroughs.md](Walkthroughs.md), gap AI).
- **No real secrets before the assurance exists** *(review)*. The prototype uses fixture keys and test
  networks until the in-house cryptography has had the independent review AGENTS.md R15 requires and
  a verified boot and update chain exists ([open topics](#open-topics)).
- **Not every device will run NeuronOS natively** *(review)*. A phone in particular may first take
  part as a narrow client on its existing operating system, holding reduced capabilities, rather than
  as a native device. The designs speak of "your phone" either way; which it is, is an open topic.

## Settled topics

- **Identity, capabilities and trust** — [Identity.md](Identity.md).
- **Objects, sync and consistency** — [Objects.md](Objects.md).
- **Execution and placement** — [Execution.md](Execution.md).
- **The failure model** — [Failure.md](Failure.md).
- **The workspace and agents** — [Workspace.md](Workspace.md).
- **Active objects and nodes** — [ActiveObjects.md](ActiveObjects.md).

They are checked against each other by scenario walkthroughs in
[Walkthroughs.md](Walkthroughs.md), and were revised after an external architecture review.

## Open topics

Not decided. Listed so that nobody mistakes silence for a decision. Each one is the owner's to
settle, and gets written down before code depends on it.

**The next design step** *(review)* is a small formal state-machine specification of the rules that
decide authority and commitment: identity events with their cuts and heirs, freshness, key epochs,
the status of a write, and retries under intents. Each is checked against every ordering of
partitions, crashes and clock skew. Its rules are written so that the first stage of the prototype
can run them as they stand.

- **Boot and platform** — how the kernel is loaded, the memory map it is handed, and what runs
  first. The review asks for *(review)*: a boot manifest, and the initial graph of capabilities — which
  service receives which memory, interrupts, devices and endpoints at start, with no service given
  more than it needs.
- **The kernel object and capability model** — which kernel objects exist (a bounded set), how a
  capability is derived, narrowed, delegated, revoked and deleted, and how retained kernel state is
  charged to whoever caused it. Handles are invalidated explicitly when the service holding them
  restarts. seL4's model is the reference to reason against *(review)*.
- **IPC** — synchronous or asynchronous, what a message carries, how capabilities travel in one, and
  how a call is cancelled and how backpressure works *(review)*.
- **Drivers** — the first devices worth supporting. A driver gets only its own device's registers and
  interrupts. A device that can reach memory directly (DMA) is confined by an IOMMU where the hardware
  has one, and the supported device set is limited to what can be confined *(review)*.
- **Networking and peer sessions** — the network stack, and the session between your devices. Only
  UDP is carried ([scope](#scope-of-the-first-design)). The prototype uses explicitly enrolled peers
  on an isolated network. Reaching your devices across the internet needs *(review)*: an
  authenticated, encrypted transport whose endpoint keys are bound to your identity, a versioned
  negotiation, relays with a bounded forwarding role, behavior for NAT, address changes, IPv4 and
  IPv6, reconnection and a missing relay, and no side-effecting request in data an attacker could
  replay. ICE, and QUIC's loss recovery and congestion control, are the patterns to weigh, written
  in-house under R14; QUIC itself is ruled out by its TLS handshake. Because writes are intents and
  large data is fetched by hash, whether a general byte stream is needed at all is part of the
  question. Two requirements come from the settled designs. The session confirms with a round trip
  that the other machine is there before any request is sent, because *unreachable* promises that
  nothing was sent ([Failure.md](Failure.md#outcomes)). And what IP itself needs in order to work —
  ARP, neighbor discovery and ICMP — is spoken with whatever is on the link, which the closed world
  does not forbid. Whether DHCP, DNS and outside time are used is part of this topic. Without DNS,
  a machine is found by a raw address, including the storage nodes you must remember for recovery;
  without outside time, clocks come only from your own machines.
- **Secure boot and updates** *(review)* — a verified chain from firmware through the boot image and
  the service manifest to each app, signed version and revocation metadata with a floor below which
  nothing may roll back, a recovery image, updates that stay bootable if interrupted, and a way to
  replace a compromised release key. The Update Framework is the pattern to weigh.
- **Devices that can't run NeuronOS** *(review)* — what a phone on another operating system can do
  as a narrow client that speaks the NeuronOS protocol: which capabilities it holds, what it keeps
  offline, and how its credentials are revoked. A browser can't be one, because a web page can't
  send a UDP datagram.
- **Storing data on one machine** — how the object store lays data out on a raw block device, and
  what makes a write a single durable step. The durability order in
  [Objects.md](Objects.md#durability) and the intent rule in AGENTS.md R22 both rest on it.
- **Time and randomness** — where a machine gets its clock and its first random bits, on real
  hardware and under QEMU. Expiry and freshness need the first, and every key needs the second.
- **Building components** — how a Wasm component and its bindings are produced from C and a WIT
  file. An LLVM release builds a Wasm module, and is not known to include what turns one into a
  component; whether that is written here or taken as a development tool is to be decided.
- **Machines that are not in your key-event log** — how untrusted compute, a storage node and a mock
  are told who you are, and how each checks a capability of yours.
- **Display and input** — how a view draws and takes input: graphics, windows, fonts and
  accessibility ([Workspace.md](Workspace.md#deferred)).
- **More than one person** — sharing with other people, trust between owners, isolation between them,
  and federation ([Identity.md](Identity.md#deferred)).
