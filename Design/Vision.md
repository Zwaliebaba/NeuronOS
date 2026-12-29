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
  untrusted storage for the off-site backup only; and a quantum computer later on, for
  what is stored and for the identity itself. Not in scope yet: untrusted storage in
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
  ([open topics](#open-topics)). What else that assurance has to include is an open topic of its
  own.
- **Not every device has a port yet.** The owner decided on 2026-12-29 that a phone is to be a
  full device with its own port, after milestone 2 ([BuildPlan.md](BuildPlan.md), D25). Until that
  port exists the designs speak of "your phone" and no phone takes part. Whether Apple's store
  rules allow it on an iPhone is not sure, and is settled before that port is begun.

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

**The rules that decide authority and commitment are written as code**, with the harness that runs
them ([ADR-032](ADR/ADR-032-the-rules-for-authority-and-commitment.md)). What was asked of them is to
run against every ordering: identity events with their cuts and heirs, freshness, key
epochs, the status of a write, and retries under intents. The rules are C functions that keep no
state, with no clock and no I/O in their signatures, and they are the same functions the first
stage of the prototype links, so the prototype runs them as they stand. A harness enumerates every
ordering of partitions, crashes and clock skew up to a stated bound, and checks what must always
hold. It is a unit test and needs no port. That is a bounded search and not a proof; a model in
another notation may be added beside it, and is not required.

- **What the platform contract leaves open** — confinement on Linux
  ([Platform.md](Platform.md#deferred)). The interface a port implements for the first stage, how
  Windows confines a process, and how a channel pushes back on its sender are settled
  ([ADR-025](ADR/ADR-025-the-platform-contract.md)). So are the framing, canceling and backpressure
  of the IPC between NeuronCore's processes
  ([ADR-044](ADR/ADR-044-the-ipc-between-the-processes.md)), the calls between the first services
  ([ADR-111](ADR/ADR-111-the-calls-between-the-services.md)), and what a call carries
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

  Decided and built since: the datagrams and the session
  ([ADR-052](ADR/ADR-052-datagrams-and-the-session.md)), the handshake
  ([ADR-040](ADR/ADR-040-the-session-handshake.md)), who is at each end
  ([ADR-074](ADR/ADR-074-who-is-at-each-end-of-a-session.md)), and new keys and changed addresses
  ([ADR-075](ADR/ADR-075-new-keys-and-a-new-address.md)). Relays, NAT, finding a device and the clock
  are still open.

  From a review of the designs (2026-12-19), before any of that was decided:

  - **QUIC is out for two reasons, and the second matters more.** Its handshake is TLS 1.3, which
    would have to be written here (AGENTS.md R14) or taken from the platform (R24). And it is built
    around ordered streams, which nothing here needs: a write is an intent that is safe to repeat,
    and large data is fetched by hash. What is needed is datagrams that are authenticated and
    encrypted.
  - **WireGuard and the Noise framework are the closer pattern.** UDP only; peers whose long-lived
    keys are known before the first datagram, as your devices' are from your key-event log; a
    handshake whose analysis is published and machine-checked; and a specification small enough to
    write from (R14, R15). PQ-WireGuard and PQNoise are published variants whose key agreement
    holds against a quantum computer.
  - **What the session has to give.** Keys agreed with two schemes together, one of today's and one
    that holds against a quantum computer, because traffic can be recorded now and opened later.
    Forward secrecy, so that a device stolen tomorrow does not open what was recorded yesterday.
    New keys at intervals. A window against datagrams that are sent again. And both ends shown to
    be the devices your key-event log names.
  - **A handshake that holds against a quantum computer does not fit in one datagram.** A datagram
    that gets through everywhere carries about 1,200 bytes. An ML-KEM-768 public key has 1,184
    bytes and its ciphertext 1,088; an ML-DSA-65 signature has 3,309. So the handshake is split,
    and its pieces arrive before anyone has been authenticated. Whoever puts pieces together for
    strangers can be made to hold memory for them, and whoever answers a small datagram with a
    large one can be used to flood somebody else.
  - **The round trip the failure model already asks for can pay for that.** If that round trip is
    a cookie — a short answer that only a machine at the claimed address receives, and that is
    checked without keeping anything — then pieces are put together only for an address that has
    shown it is there. The network gate does this, and holds no key
    ([Platform.md](Platform.md#the-network-gate)).
  - **Three things are worth taking from QUIC.** Never sending an address that is not yet validated
    more than three times what has arrived from it. A connection ID in every datagram, so that a
    session survives a change of address. And its loss recovery and congestion control (RFC 9002),
    once bulk data crosses the internet.
  - **The first stage's datagrams should already have the final header**: a connection ID, a packet
    number and a key phase, with the null cipher that stage uses
    ([ActiveObjects.md](ActiveObjects.md#what-the-first-stage-is-made-of)), and its round trip
    should already be the cookie. Otherwise the first session is thrown away when the real one is
    written.
  - **None of this touches NAT, relays or finding a device.** ICE remains the pattern for those.
- **Assurance for the cryptography** — what has to be true before a real secret is handled
  ([scope](#scope-of-the-first-design)). AGENTS.md R15 asks for known answers and for a review by
  someone other than the author. From the same review, still to be settled:
  - **A second implementation to test against.** R14 binds what ships, and a test suite may use the
    platform (R13). So each primitive can be run against the platform's own cryptographic library
    on the same inputs, random ones included, without NeuronCore ever shipping or calling that
    library. *Done for every primitive Windows has*
    ([ADR-100](ADR/ADR-100-comparing-with-the-platforms-cryptography.md)).
  - **Timing, measured on the build that ships.** Nothing in MSVC shows that code runs in constant
    time, and an optimizer can turn source without a branch into code with one. Whether a secret
    decides how long an operation takes has to be measured, on the optimized build. *Done on x64, and not on ARM64*
    ([ADR-101](ADR/ADR-101-secrets-and-the-optimized-build.md)).
  - **CI builds Release for `Crypto` and `CryptoTests` alone** (AGENTS.md §6; *owner's decision,
    2026-12-22*, which narrows the one of 2026-12-19). Constant time, and a wipe that the optimizer
    does not remove, are properties of the optimized build.
  - **How much is written here.** A signature scheme, a key agreement, an encryption construction
    and a session come next, and after them the schemes that hold against a quantum computer.
    ML-KEM and ML-DSA are where practiced implementers have shipped faults in timing: KyberSlash
    was a division whose time depended on a secret. R14 holds for them too, and nothing
    that ships uses the platform's own *(owner's decision, 2026-12-22)*.
  - **Published test vectors are content**, and need the owner's approval with their licence
    (R14).
- **Installing and updating** — how NeuronCore gets onto a machine and stays current: a
  signed release and signed app manifests, version and revocation metadata with a floor below which
  nothing may roll back, an update that leaves a working installation if interrupted, and a way to
  replace a compromised release key. The Update Framework is the pattern to weigh. What each
  platform's own signing rules demand is part of the topic.
- **Platforms without a port** — for a phone this is decided: a full device with its own port,
  after milestone 2 (D25, 2026-12-29), and not a narrow client. Still open: whether Apple's store
  rules allow an app that runs apps which arrive by sync, what a phone's platform lets run in the
  background, and whether it keeps a count that its own backup does not put back
  ([ADR-154](ADR/ADR-154-off-unreachable-and-handing-over.md)). A browser can't be a device,
  because a web page can't send a UDP datagram.
- **Storing data on one machine** — how the object store lays data out in the stores its port
  gives it. The stores only grow, and one durable step is one appended record
  ([Objects.md](Objects.md#durability)); the durability order and the intent rule in AGENTS.md R22
  both rest on that. Decided since: the layout
  ([ADR-054](ADR/ADR-054-what-the-object-store-keeps.md)), how a cache device makes room
  ([ADR-117](ADR/ADR-117-what-a-cache-device-keeps.md)), and what Windows needs for a flush to be
  durable ([ADR-035](ADR/ADR-035-byte-stores-on-windows.md)). Still open: repairing a damaged store.
- **Hardware keys** — how the device key is made and used through each platform's key hardware,
  how a security key is reached, and what a machine without key hardware does
  ([Platform.md](Platform.md#deferred)). Time and randomness come from the platform, through the
  port.
- **P-code and the compiler** — optimization, debugging, and upgrading one component of an app
  ([Components.md](Components.md#deferred)). The instructions, the component format, the verifier's
  rules and the compiler are decided and built ([Compiler.md](Compiler.md)).
- **Machines that are not in your key-event log** — how an account with a real provider works. A
  storage node is settled ([ADR-082](ADR/ADR-082-the-storage-node-and-who-may-use-it.md)), and so are
  untrusted compute and the mocks ([ADR-093](ADR/ADR-093-machines-that-are-not-yours.md)).
- **Display and input** — accessibility, and text that is composed. That NeuronCore draws everything
  itself on a surface the port provides is the *owner's decision, 2026-12-22*, and how a view draws
  and takes input is settled ([ADR-120](ADR/ADR-120-what-a-view-hands-over-to-be-drawn.md),
  [ADR-122](ADR/ADR-122-a-window-keys-and-the-pointer.md)). What is left is in
  [Workspace.md](Workspace.md#deferred) and [Platform.md](Platform.md#deferred).
- **More than one person** — sharing with other people, trust between owners, isolation between
  them, and federation ([Identity.md](Identity.md#deferred)).
