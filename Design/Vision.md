# NeuronOS — Vision

The owner's statement of what NeuronOS is. It states the target; it does not yet decide how any of
it is built. Each open topic at the end becomes a design document, or an ADR under `ADR/`, when it
is taken up. [`AGENTS.md`](../AGENTS.md) cites this file and the design documents as the sources of
its design-derived rules (R19 onward); a change that changes one of those rules changes AGENTS.md in
the same commit. Entries marked *(review)* were adopted from the external architecture review.

## The thesis

NeuronOS is an **internet-native computing layer** that runs on the operating system you already
have: the same identity, objects, apps and workspace on every machine, whatever is underneath. Its
primitives assume the network. The machine is a cache and an execution site, not the place where
your computing lives.

*Changed 2026-12-19:* this first read "an internet-native operating system". Nothing in the five
characteristics needs a kernel of its own, and a kernel would have had to be built, booted and given
drivers before any of them could be shown. The name stays. See [Platform.md](Platform.md).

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
NeuronOS exposes the consistency choice: CRDT-style merge for documents, and one deciding device for
anything that needs a single order.

*Changed 2026-12-06:* this first read "consensus for anything like a booking or a payment". The
first design has no consensus among your devices, and a booking or a payment is decided by the
outside system it is made with. See [Objects.md](Objects.md#consistency).

### Execution

Apps are signed components with typed interfaces, fetched on demand. A component is P-code,
compiled from C by NeuronOS's own compiler. The placement scheduler places components on device,
edge or cloud by latency, cost, energy and data residency. An object can be bound to a component
and called, so that code running on central and edge machines delivers something.

*Changed 2026-12-06:* the last sentence was added. NeuronOS is not only a place where data lives; see
[ActiveObjects.md](ActiveObjects.md).

*Changed 2026-12-19:* this first read "signed Wasm components". Apps are now P-code, their
interfaces are C headers, and an app may be several components that are placed separately. See
[Components.md](Components.md).

### Failure

Partition, latency and partial trust are visible in the API.

### Interface

A persistent workspace follows you across devices, organized around tasks. Agents run as separate
principals with their own budgets, permissions and audit trail.

## The architecture

A **runtime**, an **object store** and an **identity broker**, written in C and running as
ordinary, confined processes on the **platform** — the operating system underneath. Three contracts
keep NeuronOS the same everywhere: the one an app sees, the one between two machines, and the one
between NeuronOS and the platform, which is implemented once per platform
([Platform.md](Platform.md#three-contracts)).

*Changed 2026-12-19:* this first read "a small capability microkernel in C" with the three services
above it. The kernel is dropped, not postponed.

## Scope of the first design

- **A research prototype.** Designed to be buildable, as a demonstrator of the ideas, not as a
  daily-use system. Where purity and practicality conflict, the design leans practical enough to
  build.
- **One person, across their own devices.** For example a laptop, a phone and a server, and the
  central and edge nodes that person runs active objects on. Sharing with other people, and the open
  internet, are later extensions, and the first design stays extensible towards them rather than
  designing for them.
- **On Linux and Windows first.** Those are the first two platforms. macOS and phones are later
  ports ([Platform.md](Platform.md#deferred)).
- **Sealed from the platform.** An app sees only NeuronOS objects and interfaces. It can't open a
  file from the platform's folders or save one there, and getting data in and out is a later design
  ([Platform.md](Platform.md#sealed-from-the-platform)).
- **A closed world, over UDP only.** Machines running NeuronOS talk to each other in its own
  protocol, carried in UDP. NeuronOS itself uses no TCP, no TLS and no HTTP (AGENTS.md R24).
  Nothing that is not NeuronOS is reachable: a hotel, a bank, a cloud AI model and ordinary cloud
  storage are all outside the first design, and appear in it only as mocks. Networks that block UDP
  are networks NeuronOS does not work on, which is the accepted limit.
- **The threat model** is in [Identity.md](Identity.md#trust-and-threats). In scope: lost or stolen
  devices, including several at once and including a node; losing every device; untrusted compute;
  and untrusted storage for the off-site backup only. Not in scope yet: untrusted storage in
  general, the operator of a rented node, and malicious apps or agents. Never in scope: the
  platform itself, whoever administers the machine, and other programs running under your account
  on it ([Platform.md](Platform.md#what-is-trusted)).
- **The first prototype is small on purpose, and comes in two stages** *(review)*. Both show the
  same thing: two machines explicitly enrolled as each other's peers, one standing in as the center
  and one as the edge; one owner-signed component reached through one interface; one merge
  active object hosted on both and one active object decided by the central machine; fixture keys;
  and a link between them that can be cut, so that the edge is seen carrying on alone
  ([ActiveObjects.md](ActiveObjects.md#the-demonstrator)).
  1. **On one machine.** The two machines are two installations on a development machine, each a
     set of processes, talking in the NeuronOS protocol over UDP. The object store, the identity
     broker, the runtime and the session run as they will on any machine.
  2. **On two platforms.** A Linux machine stands in as the center and a Windows machine as the
     edge, with a link between them that can be cut. The same signed component runs on both, which
     is what shows that nothing in an app or on the wire knows which platform is underneath
     ([Platform.md](Platform.md#the-prototype)).

  Mock outside systems are not in either stage: they need a third machine, tasks and the effects
  journal, and follow later. It is enough to show the thesis — a program working with an object
  across machines, with authority, sync, deadlines and uncertainty in its interface — and the first
  stage is small enough for one developer to reach soon. The open internet and real secrets each
  need their own evidence first.

  *Changed 2026-12-06:* the prototype was two QEMU guests only, with mock outside systems. Nothing
  in it could have been shown before a boot loader, a kernel, drivers and a network stack existed
  ([Walkthroughs.md](Walkthroughs.md), gap AI).

  *Changed 2026-12-19:* the second stage was the same code as services on the microkernel, in two
  QEMU guests. With the kernel dropped, it is the second platform that the second stage shows.
- **No real secrets before the assurance exists** *(review)*. The prototype uses fixture keys and test
  networks until the in-house cryptography has had the independent review AGENTS.md R15 requires and
  a way to install and update NeuronOS that can be checked exists ([open topics](#open-topics)).
- **Not every device has a port yet** *(review)*. A phone in particular may first take part as a
  narrow client, holding reduced capabilities, before its platform has a full port. The designs
  speak of "your phone" either way; which it is, is an open topic.

## Settled topics

- **Identity, capabilities and trust** — [Identity.md](Identity.md).
- **Objects, sync and consistency** — [Objects.md](Objects.md).
- **Execution and placement** — [Execution.md](Execution.md).
- **The failure model** — [Failure.md](Failure.md).
- **The workspace and agents** — [Workspace.md](Workspace.md).
- **Active objects and nodes** — [ActiveObjects.md](ActiveObjects.md).
- **The platform, and the three contracts** — [Platform.md](Platform.md).
- **Components, P-code and the compiler** — [Components.md](Components.md).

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

*Changed 2026-12-19:* the topics for boot, the kernel's objects and capabilities, drivers and the
network stack went with the kernel. The platform does that work, and what NeuronOS needs from it is
the first topic below.

- **The platform contract, IPC and confinement** — the exact interface a port implements, the IPC
  between NeuronOS's processes, and how each platform confines a process
  ([Platform.md](Platform.md#deferred)). For IPC the review asks *(review)*: what a message carries,
  how capabilities travel in one, how a call is cancelled, and how backpressure works. A handle is
  invalidated explicitly when the service holding it restarts.
- **Networking and peer sessions** — the session between your devices. The platform carries IP;
  NeuronOS opens UDP sockets through its port and nothing else
  ([scope](#scope-of-the-first-design)). The prototype uses explicitly enrolled peers on an
  isolated network. Reaching your devices across the internet needs *(review)*: an
  authenticated, encrypted transport whose endpoint keys are bound to your identity, a versioned
  negotiation, relays with a bounded forwarding role, behavior for NAT, address changes, IPv4 and
  IPv6, reconnection and a missing relay, and no side-effecting request in data an attacker could
  replay. ICE, and QUIC's loss recovery and congestion control, are the patterns to weigh, written
  in-house under R14; QUIC itself is ruled out by its TLS handshake. Because writes are intents and
  large data is fetched by hash, whether a general byte stream is needed at all is part of the
  question. One requirement comes from the settled designs: the session confirms with a round trip
  that the other machine is there before any request is sent, because *unreachable* promises that
  nothing was sent ([Failure.md](Failure.md#outcomes)). Whether the platform's name lookup is used
  is part of this topic. Without it, a machine is found by a raw address, including the storage
  nodes you must remember for recovery. So is the clock: the platform sets it from outside, in a
  way NeuronOS does not control, and expiry and freshness rest on it.
- **Installing and updating** *(review)* — how NeuronOS gets onto a machine and stays current: a
  signed release and signed app manifests, version and revocation metadata with a floor below which
  nothing may roll back, an update that leaves a working installation if interrupted, and a way to
  replace a compromised release key. The Update Framework is the pattern to weigh. What each
  platform's own signing rules demand is part of the topic.
- **Platforms without a port** *(review)* — what a phone can do as a narrow client that speaks the
  NeuronOS protocol before its platform has a full port: which capabilities it holds, what it keeps
  offline, and how its credentials are revoked. A browser can't be one, because a web page can't
  send a UDP datagram.
- **Storing data on one machine** — how the object store lays data out in the storage its port
  gives it, and what makes a write a single durable step on each platform. The durability order in
  [Objects.md](Objects.md#durability) and the intent rule in AGENTS.md R22 both rest on it.
- **Hardware keys** — how the device key is made and used through each platform's key hardware,
  how a security key is reached, and what a machine without key hardware does
  ([Platform.md](Platform.md#deferred)). Time and randomness come from the platform, through the
  port.
- **P-code and the compiler** — the instruction set, the component format, the verifier's rules,
  and the compiler that turns C into P-code ([Components.md](Components.md#deferred)). The compiler
  is the largest single piece of work in the project.
- **Machines that are not in your key-event log** — how untrusted compute, a storage node and a mock
  are told who you are, and how each checks a capability of yours.
- **Display and input** — how a view draws and takes input: whether NeuronOS draws everything
  itself on a surface the port provides, or uses each platform's own controls; fonts and
  accessibility ([Workspace.md](Workspace.md#deferred), [Platform.md](Platform.md#deferred)).
- **More than one person** — sharing with other people, trust between owners, isolation between them,
  and federation ([Identity.md](Identity.md#deferred)).
