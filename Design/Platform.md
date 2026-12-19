# The platform

**Status:** first design, agreed with the owner on 2026-12-19. It follows from decisions taken that
day: NeuronOS is not an operating system of its own but a layer on the one you already have; the
capability microkernel is dropped; Linux and Windows are the first two platforms; there are three
separate contracts, one of them between NeuronOS and the platform; every app instance runs in its
own confined process; an app can reach nothing on the platform; and the layer may call only what
the platform itself documents and ships. It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design), and the other design documents build on it.

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## Why

NeuronOS was first designed as an operating system of its own, with a microkernel underneath.
Nothing in its five characteristics needs a new kernel. A kernel does need a boot loader, drivers, a
network stack and a storage layout before any of the ideas can be shown, and it runs only on
machines that were set aside for it. So NeuronOS is now a layer that runs on the operating system a
machine already has. What that gives up is written under [What is trusted](#what-is-trusted).

## Words

- **The platform** is the operating system NeuronOS runs on. The first two are Linux and Windows.
- **A port** is the code that implements the [platform contract](#the-platform-contract) for one
  platform.

*Host* is not used for either. A host is already a machine that an active object runs on
([ActiveObjects.md](ActiveObjects.md#hosting)), and a host call is a component calling the runtime
([Execution.md](Execution.md#checking-results-by-re-running)). A third meaning would make the other
two unreadable.

## Three contracts

NeuronOS is the same on every platform because three things are fixed, each on its own.

| Contract | Between | What fixes it |
|---|---|---|
| **The app contract** | an app and NeuronOS | The Wasm core profile, the pinned Component Model profile and the WIT interfaces ([Execution.md](Execution.md#components)) |
| **The machine contract** | two machines | The NeuronOS protocol over UDP and the canonical encodings (AGENTS.md R21, R24) |
| **The platform contract** | NeuronOS and the platform | One narrow interface, implemented once per platform ([below](#the-platform-contract)) |

- **An app, a signed change and a datagram are the same bytes on every platform.** A component built
  once runs on Linux and on Windows, and a Linux machine and a Windows machine are peers like any
  two others.
- **Nothing in the first two contracts shows which platform is underneath** *(follows)*. No path
  separator, line ending, platform error number, word size or byte order other than the stated ones
  appears in an interface offered to an app, in an encoding, or on the wire.
- **Each contract has its own version** *(follows)*. A new port changes none of them, and a change
  to the platform contract changes nothing an app or another machine can see.

## What NeuronOS is on a machine

- **A set of ordinary processes**, run under one account of the platform. The services are the
  identity broker, the object store, the Wasm runtime, the placement scheduler and the workspace.
- **The session with other machines runs inside the identity broker's process** *(follows)*,
  because that is the only process that holds sockets ([Confinement](#confinement)).
- **Each app instance is a process of its own** ([Execution.md](Execution.md#instances)), and it is
  [confined](#confinement).
- **The processes talk over an IPC of NeuronOS's own**, carried on a channel the port provides. Its
  messages are the same on every platform.
- **A device is one installation** *(follows)*: NeuronOS installed under one account on one machine,
  with its own device key ([Identity.md](Identity.md#principals)). Two accounts on one machine are
  two devices. Copying an installation's files to another machine does not copy the device, because
  the device key stays in the hardware it was made in.
- **A node is the same thing without anyone sitting at it** *(follows)*: a Linux server in a
  datacenter, or a small machine at a site ([ActiveObjects.md](ActiveObjects.md#nodes)).

## The platform contract

What a port provides. This is the first list; the exact interface is an ADR written with the first
port.

| Need | What the port provides |
|---|---|
| **Memory** | Regions of a stated size, so that every allocation above it has an owner and a bound (AGENTS.md R16) |
| **Processes** | Starting a process confined, stopping it, and learning that it ended |
| **Time** | A clock that only moves forward, for deadlines, and the wall clock, which enters replicated logic only as data (AGENTS.md R21) |
| **Randomness** | Bytes from the platform's own generator (AGENTS.md R15) |
| **Network** | UDP datagrams over IPv4 and IPv6, and nothing else (AGENTS.md R24) |
| **Storage** | Byte stores private to the installation, and a write that is durable when the port says it is ([Objects.md](Objects.md#durability)) |
| **Hardware keys** | Making a key that can't be exported and signing with it, for the device key; and reaching a security key, for the root keys ([Identity.md](Identity.md#principals)) |
| **IPC** | A channel between two NeuronOS processes on one machine |
| **Display and input** | A surface to draw on, and the keys and pointer ([Deferred](#deferred)) |
| **A console** | Lines of text out, for a machine with no display: a pairing code, a log |

- **The contract is narrow, and the same on every platform** *(follows)*. Something one platform
  can't do is not papered over in its port: either every port provides it, or it is not in the
  contract.
- **Only the port touches the platform** (AGENTS.md R12). Everything above it is freestanding C
  that is the same on every platform.
- **Nothing of the platform passes upward** *(follows)*. No path, account name, platform handle or
  platform error number crosses the contract. A failure is reported as one of a small fixed set the
  contract defines.
- **A port is mechanism, not policy.** It decides nothing about authority, sensitivity or
  placement.
- **The contract does not have to be something a kernel of ours could implement.** The kernel is
  dropped, not postponed.

## Confinement

Capabilities and the egress check were going to be enforced by the kernel. They are now enforced by
keeping each process to what it was handed.

- **An app instance's process holds no socket, can open no file and holds no key.** It reaches
  everything through the IPC channels it was handed when it started, one for each capability
  (AGENTS.md R19, R26).
- **Only the identity broker's process holds keys and sockets.** Everything that leaves the machine
  therefore passes the broker, which is where the egress check is made
  ([Execution.md](Execution.md#egress)). The object store's process holds the storage *(follows)*.
- **The port does the confining**, with what its platform offers: seccomp and Landlock on Linux, an
  AppContainer on Windows. Each port's ADR says what its mechanism stops and what it does not.
- **A port that can't confine a process is not a port** *(follows)*. Confinement is part of the
  contract, not a hardening step for later. With it, a fault in the interpreter gives an attacker a
  process that can compute and can use the channels it already held, and nothing more.
- **It is not a limit on resources.** Ceilings on CPU and memory are still deferred
  ([Execution.md](Execution.md#instances)). When they come, the port's process limits are how they
  are enforced.

Apps and agents are still trusted for now ([Identity.md](Identity.md#trust-and-threats)).
Confinement puts the structure in place; it is not a claim that a hostile app is contained.

## Sealed from the platform

- **An app sees only NeuronOS objects and interfaces.** No interface offered to an app names a file,
  a folder, the clipboard, a printer, a camera or another program of the platform (AGENTS.md R26).
- **So the first design can't open a file from the platform's folders, and can't save one there**
  *(follows)*. Getting data in and out is a later design.
- **The display, the keyboard and the pointer are the exception** *(follows)*. A view is drawn and
  takes input, or nothing could be used. What is on the screen can be captured by other programs of
  the platform, which is not defended against.

The reason is the egress rule. A bridge to the platform is a way for data to leave NeuronOS's
control without leaving the machine: once it is in an ordinary folder, any program can send it
anywhere.

## What is trusted

Running on a platform means trusting it. The first design does **not** defend against:

- **The platform itself**: its kernel, drivers, system libraries and firmware.
- **Whoever administers the machine.** An administrator can read the memory of any process.
- **Other programs running under your account** *(follows)*. They can read what NeuronOS stores and
  can interfere with its processes. What NeuronOS stores is encrypted, and the device key can't be
  copied out of its hardware, but a program that controls a NeuronOS process can use both.

What still holds is everything that rests on cryptography and not on the machine underneath: a lost
or stolen device, losing every device, a stolen node, untrusted storage for the backup, and
untrusted compute ([Identity.md](Identity.md#trust-and-threats)).

**No ambient authority is true inside NeuronOS, and stops at its edge.** The platform has accounts,
paths and an administrator. None of them is visible from inside, and none of them is defended
against from outside.

## Building for a platform

- **Everything outside the port is freestanding C** and is compiled the same way for every platform
  (AGENTS.md R13).
- **A port calls only what the platform itself documents and ships** (AGENTS.md R14): its system
  calls or its system libraries, its sockets, its key store. A port is the one place a platform's
  own headers are included.
- **LLVM builds every platform.** There is no second compiler for Windows.
- **x86_64 is the first processor.** No code is expected to depend on the processor; if some must,
  that is an ADR.

## The prototype

The first prototype comes in two stages ([Vision.md](Vision.md#scope-of-the-first-design)).

1. **On one machine.** Two installations, as two sets of processes, talking over UDP on a link that
   can be cut.
2. **On two platforms.** A Linux machine stands in as the center and a Windows machine as the edge.
   The same signed component runs on both. This is what shows the app contract and the machine
   contract: nothing in the app or on the wire knows which platform is underneath.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **The platform contract in detail**, and how each port reaches its platform: on Linux, system
  calls directly or through the C library the distribution ships; on Windows, which system
  libraries. Where a platform's headers and link libraries come from when the toolchain is LLVM
  alone is part of it.
- **The IPC** between NeuronOS's processes: what a message carries, how a channel is handed to a new
  process, how a call is cancelled, and how backpressure works.
- **Confinement on each platform**: the exact mechanism, the oldest version of the platform that has
  it, and what it does not stop.
- **Hardware keys on each platform**: how the device key is made and used, how a security key is
  reached, and what a machine without key hardware does — a container, and many rented machines.
  The algorithms both platforms' key hardware can sign with constrain the choice in
  [Identity.md](Identity.md#deferred).
- **Installing and updating**: how NeuronOS gets onto a machine, how a release is signed and checked,
  a floor below which nothing rolls back, and what the platform's own signing rules demand.
- **Display and input**: whether NeuronOS draws everything itself on a surface, or uses each
  platform's own controls. The first is one code base and is weak on accessibility and text input;
  the second is one interface per platform.
- **A simulated platform**: a port for tests that cuts links, stops processes, skews clocks and
  fails writes, so that the rules for authority and commitment can be run against every ordering.
  Whether it is built is to be decided.
- **Storage in detail**: what makes a write durable on each platform, and what happens when the
  platform's own backup or file-sync copies the store or puts an old copy back.
- **More platforms.** macOS, and phones. A phone's platform limits what runs in the background,
  whether a UDP datagram can be received there, and whether downloaded code may run at all.
- **Import and export** between NeuronOS and the platform.
- **Other programs under your account**, and whether anything can be done about them.
- **Keys and sockets in one process.** The identity broker holds the keys and also reads datagrams
  that strangers can send. Splitting the two, so that the process that parses what arrives holds
  no key and can only pass on what the broker has already sealed, is to be weighed with the IPC
  design.
