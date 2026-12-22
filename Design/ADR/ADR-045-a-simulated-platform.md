# ADR-045 — A simulated platform, and programs that are handed their events

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.

## Context

[Platform.md](../Platform.md) left open whether a simulated platform is built: something that stands in for a
port in tests, cuts links, stops processes, skews clocks and fails writes, and runs whole installations in one
process. [ADR-025](ADR-025-the-platform-contract.md) shaped the contract so that it stayed possible.
[ADR-042](ADR-042-the-libraries-under-the-services.md) gave it a project, `Tools/SimulatedPlatform`.

The services above the contract are where it is needed. A journal that is wrong only when power fails between two
flushes, or a protocol that is wrong only when a message overtakes a crash, passes every test on a real machine, and
fails once, somewhere, where nobody can repeat it.

One thing stood in the way. ADR-025 has a process take its events from `Wait`, in a loop of its own. Two such loops
can't share a thread, and on threads of their own they no longer run in an order that a test decides.

## Decision

### A process's code is a `Program`

`Platform/Program.h` adds an abstract class to the contract. A `Program` is given its port when it is made. It is
handed one `Event` at a time, and returns a `NextTurn`: the deadline at which it wants to be woken if nothing comes
first, or the status to end with. `RunProgram(Port&, Program&)` is the loop, and calls `Wait` for it. So a service's
`main` opens the port, makes its program and runs it, and a simulation makes the same program and hands it its events.

A program never calls `Wait`. In the simulation doing so ends the test's process at once, because it would be a
service that waits inside the port.

### One thread, one seed

- **A run is a function of the choices and of the test**, and of nothing else. No clock, thread or random source of
  the machine is used. Time is a number that moves from one thing that happens to the next.
- **Every matter of chance is one question to `Choices`**: how long a message takes, which of two things at the same
  time comes first, whether a datagram is lost, how much of an unflushed store survives. `SeededChoices` answers from
  a seed. `ExploredChoices` tries every answer, one run after another, up to a bound on the decisions in a run, and
  says when the bound was reached.
- **`Simulation::Fingerprint` is one number for a run**: every turn, when it was and what it was handed. A test that
  compares two runs finds a program that depends on something outside its port.
- **What is explored is orders and outcomes, not every timing.** A duration is tried at both ends of its range. A
  defect that needs a duration between them is for seeds to find.

### What can go wrong

A test can crash a process, cut a machine's power, ask a process to stop, cut or slow a link, lose and repeat
datagrams, inject one from anywhere, set a machine's wall clock, make its clocks run fast or slow, fail a store's
next write, and stall or remove its console.

- **A turn is not divided, and a crash comes between turns.** What a program did in a turn reaches nobody before the
  turn is over, except through its port, and what the port was given and had not carried out is lost in part or whole
  at a crash. So a crash in the middle of a turn looks from outside like one after it, with the end of what it did
  lost. The exception is work across two rows: a real crash can lose an append and keep a message sent before it in
  the same turn, and also the other way round, and the simulation chooses for each row by itself, so it has both.
- **Each process's monotonic clock starts at a number of its own**, so one that is sent to another process and
  compared there is wrong in the first test rather than on the second machine.
- **What a process sent before it ended may not arrive**, from some message on, also when it ended by itself. The
  contract promises no more, and a service that needs an answer has to wait for it.
- **A crash keeps exactly what `StoreDurable` counted, and perhaps more**: the durable records, and any number of
  those that follow, in order.

### Where it stops

- **It confines nothing, so it is not a port**, and does not define
  `OpenPort`. A process started without a grant is refused with `Denied`, as on Windows, so a service that uses what
  it was not granted is found. Whether a process could reach something around its port is for `PlatformTests` to prove.
- **A store is a list of records, not bytes.** `Platform/StoreLog` turns a torn file into a whole number of records
  (ADR-035), and its own suite tests that at every byte. Doing it again here would multiply the orders to explore and
  show nothing new. A defect in `StoreLog` can't be found through the simulation.
- **The network is addresses and links.** It has no address translation and changes no bytes. A changed datagram is
  sent with `InjectDatagram`.
- **It is not the platform.** Where the contract leaves a choice open, the simulation may answer unlike Windows. A
  test that passes here shows that a service is right for the contract, not that the Windows port keeps it. The
  suites are held together by hand: a promise of the contract that is tested in `PlatformTests` and is not about
  confinement is tested in `SimulatedPlatformTests` too. Reading a record back and removing a store have one text for
  both (ADR-113).

### By hand

A process may also have no program, and be driven by the test through its port, with `Wait`. That is what tests of
the simulation itself use, and it suits a test of one end of a protocol. A wait that nothing will ever end returns
`TimedOut` rather than hang the test.

## Alternatives

- **Each simulated process on a thread of its own, with one running at a time.** Services could then keep a loop
  around `Wait`. A crash would have to end a thread that is waiting, which without exceptions (ADR-002) can't be done
  without leaking what it holds, and thousands of runs a second would be spent switching threads.
- **Coroutines for services.** They read like a loop and need no thread. Their frames are allocated by the compiler
  where nothing checks for failure, and a state that must survive a crash is better written down than kept in a frame.
- **Only the pieces, each with a fake port of its own.** Cheaper to begin with, and no test would then show two
  services and a crash together, which is where the defects are.

## What this forecloses

A service can't block, anywhere, for anything: its state between two events is in its members. A service that needs a
long computation has to divide it over turns or give it to another process. A service whose code can't be run twice in
one process, through a global or a static, can't be tested here, which is already the rule (AGENTS.md R8).

The simulation has to be kept in step with the contract. A row added to `Port` is added here in the same change,
because the class is abstract and this library would not compile without it.
