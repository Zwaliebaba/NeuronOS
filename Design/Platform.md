# The platform

**Status:** first design, agreed with the owner; last changed 2026-12-20. It covers the scope set
in [Vision.md](Vision.md#scope-of-the-first-design), and the other design documents build on it.
The contract for the first stage, and how Windows provides it, is ADR-025 (2026-12-20). How much of
it is built is in [Status.md](Status.md).

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## Why

NeuronCore is a layer on the operating system a machine already has, not an operating system of its
own. Nothing in its five characteristics needs a kernel. A kernel would need a boot loader, drivers,
a network stack and a storage layout before any of the ideas could be shown, and it would run only
on machines set aside for it. What running on someone else's operating system costs is written
under [What is trusted](#what-is-trusted).

## Words

- **The platform** is the operating system NeuronCore runs on. For now that is Windows, and only
  Windows; Linux is the next.
- **A port** is the code that implements the [platform contract](#the-platform-contract) for one
  platform.

*Host* is not used for either. A host is already a machine that an active object runs on
([ActiveObjects.md](ActiveObjects.md#hosting)), and a host call is a component calling the runtime
([Execution.md](Execution.md#checking-results-by-re-running)). A third meaning would make the other
two unreadable.

## Three contracts

NeuronCore is the same on every platform because three things are fixed, each on its own.

| Contract | Between | What fixes it |
|---|---|---|
| **The app contract** | an app and NeuronCore | P-code, and the interfaces NeuronCore offers, written as C headers ([Components.md](Components.md)) |
| **The machine contract** | two machines | The NeuronCore protocol over UDP and the canonical encodings (AGENTS.md R21, R24) |
| **The platform contract** | NeuronCore and the platform | One narrow interface, implemented once per platform ([below](#the-platform-contract)) |

- **An app, a signed change and a datagram are the same bytes on every platform.** A component built
  once runs on every platform that has a port, and two machines on different platforms are peers
  like any two others. With one port this is a property of the design that nothing yet shows.
- **Nothing in the first two contracts shows which platform is underneath** *(follows)*. No path
  separator, line ending, platform error number, word size or byte order other than the stated ones
  appears in an interface offered to an app, in an encoding, or on the wire.
- **Each contract has its own version** *(follows)*. A new port changes none of them, and a change
  to the platform contract changes nothing an app or another machine can see.

## What NeuronCore is on a machine

**A set of ordinary processes**, run under one account of the platform. This table is the one list
of them, and the other documents point here.

| Process | One per | Holds | Checks and decides |
|---|---|---|---|
| **Launcher** | installation | The right to start a process, and the jobs that hold them. No key, no socket and no content | Starts the services, each confined to its row, and hands each its channels to the others. Starts each instance when the runtime asks, and hands the runtime that instance's channel. It is not confined, and it runs as long as the installation does. |
| **Identity broker** | installation | The device's signing key and working key, the key that unwraps object keys, the session and its keys. No socket. | Whether a signer was a member at the log position it cites, and where its cut is. A token's chain, holder and expiry. Freshness. The egress check. It signs and seals what this device sends. |
| **Network gate** | installation | Every socket, and one channel, to the identity broker. No key of yours and no key of a session. | Whether a datagram is well-formed as far as that can be told without a key. Whether its sender can be reached at the address it claims. How much it holds for one sender. Nothing about authority. |
| **Object store** | installation | The byte stores. Ciphertext only, as a storage node holds. | The durability order. That a chunk matches its name and a version its manifest. The order of writes to an object this device decides. |
| **Runtime** | installation | For each instance: its table of handles, each handle's protocol state, its sensitivity label and its queue of calls. The content key of each object an instance has open, unwrapped for it by the broker. | Holds a component against its hash, and the parts of an app against each other. Starts and stops instances. Refuses a call the handle does not allow. Works out the intent a call belongs to. Computes a merge object's value from the changes the broker admits. |
| **Placement scheduler** | installation | The description of your machines, as this device holds it | Ranks the machines that may run a piece of work ([Execution.md](Execution.md#placement)). It decides nothing about what may leave. |
| **Screen** | installation that a person sits at | The window, and one channel, to the runtime. No key of yours, no content key, no socket. | Nothing. It turns what is to be shown into pixels, and passes on what you type and click ([ADR-123](ADR/ADR-123-who-holds-the-window.md), [ADR-106](ADR/ADR-106-the-screens-process.md)). |
| **Chip** *(proposed, not built)* | installation on a machine with a TPM | Two capabilities and a folder that Windows's key store asks for, and one channel, to the broker. It keeps no authorization and no secret between two asks. | That a key is in the chip and can't be copied out ([ADR-146](ADR/ADR-146-who-reaches-the-chip-and-the-security-keys.md)). |
| **Security key** *(built, and nothing asks for it yet)* | one question to a security key, where a person sits | One channel, to the broker, and nothing kept. **It is not confined**, because Windows lets no confined process ask. | That the answer came by USB or NFC. It reads one record of one size, and passes on unread what the key said ([ADR-146](ADR/ADR-146-who-reaches-the-chip-and-the-security-keys.md)). |
| **Instance** | started app or activation | One flat memory, and one channel, to the runtime | Verifies the component it is given and holds it against the app's manifest. It interprets P-code. |
| **Intake** | app package that you let in | The door that one program outside came through, and one channel, to the runtime. No key, no socket, no store | Reads a stranger's package and says whether it is whole ([ADR-142](ADR/ADR-142-bringing-in-an-app.md)). The runtime believes it in nothing. |

The identity broker, the object store, the runtime and the placement scheduler are the
**services**. Which of them share a channel, what each is started with and how an installation stops are in
[ADR-056](ADR/ADR-056-what-the-launcher-starts-and-grants.md), and what is started again when one ends in
[ADR-057](ADR/ADR-057-what-is-started-again.md).

- **The identity broker is two programs** *(owner's decision, 2026-12-19)*: the service in the
  table, which holds the keys, and the **network gate**, which holds the sockets
  ([The network gate](#the-network-gate)). The session with other machines is the broker's: it
  agrees the session's keys and seals what is sent. The gate carries datagrams and can read none.
- **Each app instance is a process of its own** ([Execution.md](Execution.md#instances)), and it is
  [confined](#confinement).
- **The runtime is two programs** *(follows)*: the service in the table, and the interpreter that
  runs in each instance's process. The handle table, the protocol states and the label are kept by
  the service, because a fault in the interpreter must not reach them.
- **A channel is handed to a process when it starts, except in three cases** *(owner's decisions,
  2026-12-20 and 2026-12-22; ADR-025, ADR-057)*. The broker receives a new channel to the gate when
  the gate was replaced, and the runtime one to the placement scheduler when that was. And the
  runtime receives each instance's channel from the launcher, after it has started. On Windows, a
  process that a confined process starts shares its confinement, so the
  runtime can't start an instance itself without the instance sharing the runtime's. An instance
  gets its one channel when it starts, and never another. A handle is a number in the runtime's
  table for one instance, and the instance's one channel is how it names it. No channel crosses a
  channel that an app can reach, and every call an app makes passes through the runtime, which is
  where it can be refused.
- **Content is read and written in the runtime and in the instance, and nowhere else.** The object
  store holds ciphertext only, which makes it the same thing on a home device, a node and a storage
  node. The broker unwraps an object's key for the runtime, and handles content only where it sends
  some to another machine. This lets the fewest processes see what your objects say.
- **The workspace is an object, not a service** ([Workspace.md](Workspace.md#the-workspace)). The
  screen's process draws it.
- **The processes talk over an IPC of NeuronCore's own**, carried on a channel the port provides.
  Its messages are the same on every platform, and what a call carries is the same on a channel as
  in a datagram ([Components.md](Components.md#what-a-call-carries)). Everything on it is a call
  that is answered, each end states how much it takes on at once, and a cancel is a request that
  the answer still follows ([ADR-044](ADR/ADR-044-the-ipc-between-the-processes.md)). Which process
  asks which, and for what, is one list
  ([ADR-111](ADR/ADR-111-the-calls-between-the-services.md)).
- **A device is one installation** *(follows)*: NeuronCore installed under one account on one
  machine, with its own device key ([Identity.md](Identity.md#principals)). Two accounts on one
  machine are two devices. Copying an installation's files to another machine does not copy the
  device, because the device key stays in the hardware it was made in.
- **A node is the same thing without anyone sitting at it** *(follows)*: a Linux server in a
  datacenter, or a small machine at a site ([ActiveObjects.md](ActiveObjects.md#nodes)).

## The platform contract

What a port provides. The interface is `Platform/Port.h`, for the first stage's rows, and
ADR-025 says how the Windows port provides each one, with ADR-035, ADR-112 and ADR-113 for storage, and ADR-122 and ADR-123 for display and input.

| Need | What the port provides |
|---|---|
| **Memory** | Regions of a stated size, so that every allocation above it has an owner and a bound (AGENTS.md R16) |
| **Processes** | Starting a process confined, stopping it, and learning that it ended |
| **Time** | A clock that only moves forward, for deadlines, and the wall clock, which enters replicated logic only as data (AGENTS.md R21) |
| **Randomness** | Bytes from the platform's own generator (AGENTS.md R15) |
| **Network** | UDP datagrams over IPv4 and IPv6, and nothing else (AGENTS.md R24) |
| **Storage** | Byte stores private to the installation, which only grow: a record is appended and flushed, and is durable when the port says it is — whole, or absent after a crash ([Objects.md](Objects.md#durability)) |
| **Hardware keys** | Making keys that can't be exported, for the device: one to sign with and one to unwrap with. And reaching a security key, for the root keys ([Identity.md](Identity.md#principals)). Not in the first stage, which uses software keys |
| **IPC** | A channel between two NeuronCore processes on one machine, carrying whole messages. A sender that has too much in flight is told so at once (*full*), and is told again when there is room |
| **Start-up** | The bytes and the channels a process was started with. The launcher's bytes are its command line |
| **Display and input** | A window that takes pixels, and the keys, text and pointer there ([ADR-122](ADR/ADR-122-a-window-keys-and-the-pointer.md)). Not in the first stage |
| **A console** | Lines of text out, for a machine with no display: a pairing code, a log |

- **The contract is narrow, and the same on every platform** *(follows)*. Something one platform
  can't do is not papered over in its port: either every port provides it, or it is not in the
  contract.
- **Only the port touches the platform** (AGENTS.md R12). Everything above it is C++ that is the
  same on every platform, and uses none of the standard library that reaches one (AGENTS.md R13).
- **Nothing of the platform passes upward** *(follows)*. No path, account name, platform handle or
  platform error number crosses the contract. A failure is reported as one of a small fixed set the
  contract defines.
- **A port is mechanism, not policy.** It decides nothing about authority, sensitivity or
  placement.
- **Appending and flushing is the one durability primitive**, because it is the one both platforms
  give alike; replacing a file in one step is not. It makes a crash one number for each store: how
  far it got. A durable call that fails is treated as a crash of that store, which is closed and
  opened again. What this gives up is a store that is rewritten in place: a cache device makes
  room by copying what it keeps into a new store.
- **A service never waits inside the port, and keeps no state in static storage.** A port call
  that can't finish at once returns, and its completion arrives later as an event. A process is one
  thread, which takes the events one at a time from one call that waits up to a deadline, and it is
  handed its port as an object rather than finding it in a global (ADR-025). Its code is a program
  that is handed each event and says when it next wants to be woken (ADR-045). Both are decided
  now because they are costly to change later, and they are what a simulated platform needs.
- **Whole installations also run in one process, from one seed**, on a simulated platform that cuts
  links, stops processes, skews clocks and fails writes (ADR-045). It is for tests, and it is not a
  port, because it confines nothing. The rules for authority and commitment do not need it: they
  keep no state, and a harness runs them with no port at all
  ([Identity.md](Identity.md#concurrent-identity-events)).

## Confinement

NeuronCore has no kernel of its own to enforce capabilities and the egress check. They are enforced
by keeping each process to what it was handed.

- **An app instance's process holds no socket, can open no file and holds no key.** It reaches
  everything through the one IPC channel it was handed when it started, and names each capability
  it was handed by a number (AGENTS.md R19, R26).
- **Only the network gate's process holds sockets, and only the identity broker's holds the keys
  that sign and unwrap.** The gate is handed nothing to send except by the broker, so everything
  that leaves the machine still passes the broker, which is where the egress check is made
  ([Execution.md](Execution.md#egress)). The object store's process holds the storage, as
  ciphertext, and the runtime's process holds the content key of each object an instance has open
  ([What NeuronCore is on a machine](#what-neuroncore-is-on-a-machine)). **On Windows an AppContainer
  alone leaves a way around this for a process that was broken into**: registry keys that Windows leaves open to every
  confined process, where another program on that PC could find something and send it on. A second fence closes those that
  were found in the registry. A key or a folder that a PC's own programs opened to *Everyone* and every AppContainer stays open
  ([ADR-147](ADR/ADR-147-a-second-fence-around-a-confined-process.md)).
- **Only the screen's process has a window, and so sees what you type.** Every other is kept from windows and
  keys altogether ([ADR-123](ADR/ADR-123-who-holds-the-window.md)).
- **The port does the confining**, with what its platform offers: on Windows a less privileged
  AppContainer with a token that may write to less (ADR-147), in a job of its own, for every process but the launcher
  (ADR-025); on Linux seccomp
  and Landlock, when that port is written. Each port's ADR says what its mechanism stops and what
  it does not.
- **The launcher is not confined** *(follows)*. It starts every other process, the instances
  included, holds nothing else, and reads only fixed-shape requests, from the runtime and the broker. A
  second one is there while a person is asked for a security key
  ([ADR-146](ADR/ADR-146-who-reaches-the-chip-and-the-security-keys.md)). The broker doesn't ask for
  it yet, so today the launcher is the only one.
- **A port that can't confine a process is not a port** *(follows)*. Confinement is part of the
  contract, not a hardening step for later. With it, a fault in the interpreter gives an attacker a
  process that can compute and can use the one channel it already held, and nothing more.
- **It is not a limit on resources.** Ceilings on CPU and memory are still deferred
  ([Execution.md](Execution.md#instances)). When they come, CPU is counted in P-code's steps
  ([Components.md](Components.md#the-p-code-machine)) and the port's process limits enforce the
  rest.

Apps and agents are still trusted for now ([Identity.md](Identity.md#trust-and-threats)).
Confinement puts the structure in place; it is not a claim that a hostile app is contained.

### The network gate

**The process that reads what strangers send holds no key** *(owner's decision, 2026-12-19)*.
Anyone who can reach a machine can send it a datagram, so the code that first reads one is the most
exposed code in NeuronCore, and it is written here (AGENTS.md R14). In one process with the
device's keys, a single fault in it would hand over the working key, the use of both hardware keys
and every socket at once. So the sockets and the keys are in two processes, and this is decided
before the IPC and the first port are written, because it changes what the launcher hands to whom.

- **The gate holds every socket and no key** *(follows)*: not the device's signing key, not the
  working key, not the unwrapping key, and not a session's key. It is confined like every other
  process, and it is handed one channel, to the broker.
- **Coming in, the gate checks what can be checked without a key** *(follows)*: that a datagram is
  well-formed as far as its header, that its sender has answered from the address it claims
  ([Vision.md](Vision.md#open-topics)), and that the pieces of a split message stay inside a stated
  bound (AGENTS.md R16). It passes on whole messages and nothing else. A sealed datagram is a whole
  message to the gate: what it is a piece of shows only after the broker has opened it
  ([ADR-052](ADR/ADR-052-datagrams-and-the-session.md)). How much is held, for one sender and for all, is
  [ADR-051](ADR/ADR-051-the-network-gate.md).
- **The broker authenticates before it parses** *(follows)*. Of what the gate passes on, the broker
  reads the fixed-size fields a handshake needs, and beyond those only what it has first checked
  under a session's key. Nothing of varying shape that a stranger wrote is parsed in the process
  that holds the keys.
- **Going out, the broker seals and the gate sends** *(follows)*. The gate adds nothing and changes
  nothing. It has nothing to send that the broker did not give it, which is what keeps the egress
  check whole.
- **A gate that has been taken over is a relay, and no more** *(follows)*. It sees which machines
  talk, when and how much ([Objects.md](Objects.md#what-encryption-doesnt-hide)), and it can drop,
  delay and repeat what passes through it. It can't read it, forge it or sign anything.
- **The gate keeps one secret of its own**, for the answers by which a sender shows it is at its
  address. It is made from the port's randomness when the gate starts and is never stored. It is
  not a key of yours and proves nothing about you.
- **The first stage has the gate as a process from the start** *(follows)*. That stage's session
  was to have no encryption ([ActiveObjects.md](ActiveObjects.md#what-the-first-stage-is-made-of)).
  It has had it since [ADR-074](ADR/ADR-074-who-is-at-each-end-of-a-session.md), so the gate can't
  read what it carries there either.

## Sealed from the platform

- **An app sees only NeuronCore objects and interfaces.** No interface offered to an app names a
  file, a folder, the clipboard, a printer, a camera or another program of the platform (AGENTS.md
  R26).
- **So the first design can't open a file from the platform's folders, and can't save one there**
  *(follows)*. Getting data in and out is a later design.
- **An app's package has one way in** *(built, but for its question on the screen)*: a door that you open for one package,
  each time by pressing a button, which a confined process with nothing else to its name reads
  ([ADR-142](ADR/ADR-142-bringing-in-an-app.md)). NeuronCore sends nothing of yours out by it.
- **The display, the keyboard and the pointer are the exception** *(follows)*. A view is drawn and
  takes input, or nothing could be used. What is on the screen can be captured by other programs of
  the platform, which is not defended against.

The reason is the egress rule. A bridge to the platform is a way for data to leave NeuronCore's
control without leaving the machine: once it is in an ordinary folder, any program can send it
anywhere.

## What is trusted

Running on a platform means trusting it. The first design does **not** defend against:

- **The platform itself**: its kernel, drivers, system libraries and firmware.
- **Whoever administers the machine.** An administrator can read the memory of any process.
- **Other programs running under your account** *(follows)*. They can read what NeuronCore stores
  and can interfere with its processes. What NeuronCore stores is encrypted, and the device key
  can't be copied out of its hardware, but a program that controls a NeuronCore process can use
  both.

What still holds is everything that rests on cryptography and not on the machine underneath: a lost
or stolen device, losing every device, a stolen node, untrusted storage for the backup, and
untrusted compute ([Identity.md](Identity.md#trust-and-threats)).

**No ambient authority is true inside NeuronCore, and stops at its edge.** The platform has
accounts, paths and an administrator. None of them is visible from inside, and none of them is
defended against from outside.

## Building for a platform

- **Everything outside the port is C++23 that names no platform** (AGENTS.md R13). It uses the
  standard library, except the parts that are the platform under another name: files, threads,
  clocks, the console.
- **Windows is the only platform it is built for, for now** *(owner's decision)*, with MSVC, through
  MSBuild, from a Visual Studio solution (AGENTS.md §3). The contract and the rule above are what
  keep a second platform a port and not a rewrite. Nothing checks that until a second compiler
  reads the code, so what MSVC alone accepts is a cost that port will pay.
- **A port calls only what the platform itself documents and ships** (AGENTS.md R14): its system
  calls or its system libraries, its sockets, and its key store for keys inside the TPM alone
  ([ADR-105](ADR/ADR-105-reaching-the-tpm-through-windows.md)), and its WebAuthn for security keys
  alone ([ADR-145](ADR/ADR-145-reaching-a-security-key-through-windows.md)). A port is the one place
  a platform's own headers are included.
- **On Windows, the oldest it supports is Windows 11 and Windows Server 2022** *(owner's
  decision; ADR-025)*. A security key can't be used at a machine with Windows Server 2022,
  because its WebAuthn is too old
  ([ADR-145](ADR/ADR-145-reaching-a-security-key-through-windows.md#which-windows-can)). A node
  needs none. A person who sits at such a machine does what takes a security key at another one.
- **It is built and run on x86_64 and arm64** *(owner's decision; ADR-016,
  [ADR-139](ADR/ADR-139-arm64-is-built-and-run.md))*. No code is expected to depend on the processor;
  if some must, that is an ADR. ADR-139 says what is not shown on arm64.

## The prototype

The first prototype comes in two stages ([Vision.md](Vision.md#scope-of-the-first-design)).

1. **On one machine.** Two installations, as two sets of processes, talking over UDP on a link that
   can be cut. A confined process can't reach the loopback interface on Windows, so the machine
   needs a one-time setup by an administrator that exempts each installation's network gate, and
   nothing else (ADR-025).
2. **On two machines.** One stands in as the center and one as the edge, and the same signed
   component runs on both. For now both run Windows, which shows the machine contract between two
   real machines. Showing that nothing in the app or on the wire knows which platform is underneath
   waits for a second port, and is this same stage with the center on that platform.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **The platform contract beyond the first stage**: hardware keys. The first stage's rows are
  settled (ADR-025), and so are display and input (ADR-122).
- **The Linux port**, and with it the toolchain that builds NeuronCore there. The code outside the
  port is meant to compile unchanged; which compiler, which standard library and which build are
  decided then.
- **Confinement on Linux**: the exact mechanism, the oldest version that has it, and what it does
  not stop. Windows's is settled (ADR-025).
- **Hardware keys on each platform**: how the device key is made and used, how a security key is
  reached, and what a machine without key hardware does — a container, and many rented machines.
  The algorithms both platforms' key hardware can sign with constrain the choice in
  [Identity.md](Identity.md#deferred). To be shown on real hardware before the defences against
  theft are relied on: that a device key "can only be used while the device is unlocked"
  ([Identity.md](Identity.md#principals)). A phone's key hardware gives that. A TPM under Windows
  does not by itself: a key with no secret of its own can be used by whoever starts the machine,
  from any system they start it with, unless the disk is encrypted by the platform or the key is
  tied to a secret from sign-in that the TPM itself guards against guessing. The design for that is
  [ADR-144](ADR/ADR-144-unlocking-a-device.md): a PIN of NeuronCore's own, which the TPM guards.
- **Installing and updating**: how NeuronCore gets onto a machine, how a release is signed and
  checked, a floor below which nothing rolls back, and what the platform's own signing rules demand.
- **Accessibility, and text that is composed**, as Japanese and Chinese are written. NeuronCore
  draws everything itself on that surface, and uses no controls of the platform *(owner's decision,
  2026-12-22)*. That is one code base for every platform, and is weak on both of these at
  first ([ADR-122](ADR/ADR-122-a-window-keys-and-the-pointer.md)). What is drawn there is settled
  ([ADR-120](ADR/ADR-120-what-a-view-hands-over-to-be-drawn.md),
  [ADR-121](ADR/ADR-121-from-a-list-to-pixels.md)).
- **Storage in detail**: what happens when the platform's own backup or file-sync copies the store
  or puts an old copy back. How a record is framed and made durable on Windows is settled
  (ADR-025, ADR-035), and so are damage in a store, which stops it from being opened
  ([ADR-112](ADR/ADR-112-a-damaged-store-is-refused.md)), and removing one
  ([ADR-113](ADR/ADR-113-reading-back-and-removing.md)). Repairing a damaged store is open.
- **More platforms** after Linux. macOS, and phones. A phone's platform limits what runs in the
  background, whether a UDP datagram can be received there, and whether downloaded code may run at
  all. The owner decided on 2026-12-29 that a phone gets a full port, after milestone 2 (D25), and
  what its store rules allow is among the [open topics](Vision.md#open-topics).
- **Import and export** between NeuronCore and the platform.
- **Other programs under your account**, and whether anything can be done about them. This is the
  commonest attack on a desktop, far commoner than a stolen bag: a program that runs as you can read
  the working key out of the broker's memory and the content keys out of the runtime's, and can ask
  the hardware keys to sign and unwrap. [Vision.md](Vision.md#scope-of-the-first-design) lists it
  as never in scope and this document lists it as deferred, and the two are made to agree when it
  is taken up. What a platform offers is part of the question: on Windows, running the services
  under an account of their own, and the platform's own ways of closing a process's memory to
  others.
- **The keys of a session**: whether they should sit in a third process, so that the process holding
  the device's keys opens no datagram at all.
