# NeuronCore — Vision

The owner's statement of what NeuronCore is. It states the target; it does not yet decide how any of
it is built. Each open topic at the end becomes a design document, or an ADR under `ADR/`, when it
is taken up. [`AGENTS.md`](../AGENTS.md) cites this file and the design documents as the sources of
its design-derived rules (R19 onward); a change that changes one of those rules changes AGENTS.md in
the same commit.

## The thesis

NeuronCore is an **internet-native computing layer** that runs on the operating system you already
have: the same identity, objects, apps and workspace on every machine, whatever is underneath. Its
primitives assume the network. The machine is a cache and an execution site, not the place where
your computing lives.

## Five characteristics

### Identity

There is no local UID. People, devices, workloads and agents hold self-certifying cryptographic
identities, with no central authority, and authority comes from scoped, delegable, revocable
capabilities rather than ACLs.

### State

Paths give way to content-addressed, versioned, encrypted objects that are local-first and synced.
NeuronCore exposes the consistency choice: CRDT-style merge for documents, and one deciding device
for anything that needs a single order.

### Execution

Apps are signed components with typed interfaces, fetched on demand. A component is P-code,
compiled from C by NeuronCore's own compiler. The placement scheduler places components on device,
edge or cloud by latency, cost, energy and data residency. An object can be bound to a component
and called, so that code running on central and edge machines delivers something.

### Failure

Partition, latency and partial trust are visible in the API.

### Interface

A persistent workspace follows you across devices, organized around tasks. Agents run as separate
principals with their own budgets, permissions and audit trail.

## The architecture

A **runtime**, an **object store**, an **identity broker** and a **placement scheduler**, written
in C++ and running as ordinary, confined processes on the **platform** — the operating system
underneath ([Platform.md](Platform.md#what-neuroncore-is-on-a-machine)). Three contracts
keep NeuronCore the same everywhere: the one an app sees, the one between two machines, and the one
between NeuronCore and the platform, which is implemented once per platform
([Platform.md](Platform.md#three-contracts)).

## Scope of the first design

- **A research prototype.** Designed to be buildable, as a demonstrator of the ideas, not as a
  daily-use system. Where purity and practicality conflict, the design leans practical enough to
  build.
- **One person, across their own devices.** For example a laptop, a phone and a server, and the
  central and edge nodes that person runs active objects on. Sharing with other people, and the open
  internet, are later extensions, and the first design stays extensible towards them rather than
  designing for them.
- **On Windows first.** For now it is the only platform. Linux is the next port, and macOS and
  phones are later ones ([Platform.md](Platform.md#deferred)).
- **Sealed from the platform.** An app sees only NeuronCore objects and interfaces. It can't open a
  file from the platform's folders or save one there, and getting data in and out is a later design
  ([Platform.md](Platform.md#sealed-from-the-platform)).
- **A closed world, over UDP only.** Machines running NeuronCore talk to each other in its own
  protocol, carried in UDP. NeuronCore itself uses no TCP, no TLS and no HTTP (AGENTS.md R24).
  Nothing that is not NeuronCore is reachable: a hotel, a bank, a cloud AI model and ordinary cloud
  storage are all outside the first design, and appear in it only as mocks. Networks that block UDP
  are networks NeuronCore does not work on, which is the accepted limit.
- **The threat model** is in [Identity.md](Identity.md#trust-and-threats). In scope: lost or stolen
  devices, including several at once and including a node; losing every device; untrusted compute;
  and untrusted storage for the off-site backup only. Not in scope yet: untrusted storage in
  general, the operator of a rented node, and malicious apps or agents. Never in scope: the
  platform itself, whoever administers the machine, and other programs running under your account
  on it ([Platform.md](Platform.md#what-is-trusted)).
- **The first prototype is small on purpose, and comes in two stages.** Both show the
  same thing: two machines explicitly enrolled as each other's peers, one standing in as the center
  and one as the edge; one owner-signed component reached through one interface; one merge
  active object hosted on both and one active object decided by the central machine; fixture keys;
  and a link between them that can be cut, so that the edge is seen carrying on alone
  ([ActiveObjects.md](ActiveObjects.md#the-demonstrator)).
  1. **On one machine.** The two machines are two installations on a development machine, each a
     set of processes, talking in the NeuronCore protocol over UDP. The object store, the identity
     broker, the runtime and the session are the processes they will be on any machine; what each
     leaves out or fakes in this stage is listed in
     [ActiveObjects.md](ActiveObjects.md#what-the-first-stage-is-made-of).
  2. **On two machines.** One stands in as the center and one as the edge, with a link between
     them that can be cut, and the same signed component runs on both. For now both run Windows.
     When a second port exists the center becomes a machine on that platform, which is what shows
     that nothing in an app or on the wire knows which platform is underneath
     ([Platform.md](Platform.md#the-prototype)).

  Mock outside systems are not in either stage: they need a third machine, agents and the effects
  journal, and follow later. It is enough to show the thesis — a program working with an object
  across machines, with authority, sync, deadlines and uncertainty in its interface. The first
  stage is as small as that allows, and it is not small: the compiler stands in front of it,
  because the component it runs is C. The open internet and real secrets each need their own
  evidence first.
- **No real secrets before the assurance exists.** The prototype uses fixture keys and test
  networks until the in-house cryptography has been reviewed by someone other than its author, as
  AGENTS.md R15 requires, and a way to install and update NeuronCore that can be checked exists
  ([open topics](#open-topics)).
- **Not every device has a port yet.** A phone in particular may first take part as a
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

## Open topics

Not decided. Listed so that nobody mistakes silence for a decision. Each one is the owner's to
settle, and gets written down before code depends on it.

**The next design step** is to write the rules that decide authority and commitment as code, and
to run them against every ordering: identity events with their cuts and heirs, freshness, key
epochs, the status of a write, and retries under intents. The rules are C functions that keep no
state, with no clock and no I/O in their signatures, and they are the same functions the first
stage of the prototype links, so the prototype runs them as they stand. A harness enumerates every
ordering of partitions, crashes and clock skew up to a stated bound, and checks what must always
hold. It is a unit test and needs no port. That is a bounded search and not a proof; a model in
another notation may be added beside it, and is not required.

- **The platform contract, IPC and confinement** — the exact interface a port implements, the IPC
  between NeuronCore's processes, and how each platform confines a process
  ([Platform.md](Platform.md#deferred)). For IPC: its framing, how a call is cancelled, and how
  backpressure works; what a call carries is settled
  ([Components.md](Components.md#what-a-call-carries)). A handle is invalidated explicitly when
  the service holding it restarts.
- **Networking and peer sessions** — the session between your devices. The platform carries IP;
  NeuronCore opens UDP sockets through its port and nothing else
  ([scope](#scope-of-the-first-design)). The prototype uses explicitly enrolled peers on an isolated
  network. Reaching your devices across the internet needs: an authenticated, encrypted transport
  whose endpoint keys are bound to your identity, a versioned negotiation, relays with a bounded
  forwarding role, behavior for NAT, address changes, IPv4 and IPv6, reconnection and a missing
  relay, and no side-effecting request in data an attacker could replay. ICE, and QUIC's loss
  recovery and congestion control, are the patterns to weigh, written in-house under R14; QUIC
  itself is ruled out by its TLS handshake. Because writes are intents and large data is fetched by
  hash, whether a general byte stream is needed at all is part of the question. One requirement
  comes from the settled designs: the session confirms with a round trip that the other machine is
  there before any request is sent, because *unreachable* promises that nothing was sent
  ([Failure.md](Failure.md#outcomes)). Whether the platform's name lookup is used is part of this
  topic. Without it, a machine is found by a raw address, including the storage nodes you must
  remember for recovery. So is the clock: the platform sets it from outside, in a way NeuronCore
  does not control, and expiry and freshness rest on it.
- **Installing and updating** — how NeuronCore gets onto a machine and stays current: a
  signed release and signed app manifests, version and revocation metadata with a floor below which
  nothing may roll back, an update that leaves a working installation if interrupted, and a way to
  replace a compromised release key. The Update Framework is the pattern to weigh. What each
  platform's own signing rules demand is part of the topic.
- **Platforms without a port** — what a phone can do as a narrow client that speaks the
  NeuronCore protocol before its platform has a full port: which capabilities it holds, what it
  keeps offline, and how its credentials are revoked. A browser can't be one, because a web page
  can't send a UDP datagram.
- **Storing data on one machine** — how the object store lays data out in the stores its port
  gives it. The stores only grow, and one durable step is one appended record
  ([Objects.md](Objects.md#durability)); the durability order and the intent rule in AGENTS.md R22
  both rest on that. Still open: the layout inside a store, how a cache device makes room, and
  what each platform needs for a flush to be durable.
- **Hardware keys** — how the device key is made and used through each platform's key hardware,
  how a security key is reached, and what a machine without key hardware does
  ([Platform.md](Platform.md#deferred)). Time and randomness come from the platform, through the
  port.
- **P-code and the compiler** — the list of instructions, the component format, the verifier's
  rules, and the compiler that turns C into P-code ([Components.md](Components.md#deferred)). The
  compiler is the largest single piece of work in the project.
- **Machines that are not in your key-event log** — how untrusted compute, a storage node and a mock
  are told who you are, and how each checks a capability of yours.
- **Display and input** — how a view draws and takes input: whether NeuronCore draws everything
  itself on a surface the port provides, or uses each platform's own controls; fonts and
  accessibility ([Workspace.md](Workspace.md#deferred), [Platform.md](Platform.md#deferred)).
- **More than one person** — sharing with other people, trust between owners, isolation between
  them, and federation ([Identity.md](Identity.md#deferred)).
