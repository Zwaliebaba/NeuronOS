# ADR-070 — The system tests: two whole installations

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

## Context

[ActiveObjects.md](../ActiveObjects.md#the-demonstrator) has a demonstrator of four steps between
two installations on one machine. AGENTS.md §6 asks for system tests with a hard timeout and leaves
open whether a script or a suite drives them. Each service has a suite of its own, in which
everything around the service is a stand-in. Nothing showed that the services fit each other.

## Decision

**One suite, `Tests/SystemTests`, runs both installations, in two ways.** Each says something the
other can't.

- **Simulated.** Every process of both installations runs the program its own `Main.cpp` runs, on
  the simulated platform ([ADR-045](ADR-045-a-simulated-platform.md)). A run depends on its seed
  alone, two minutes of it take a fraction of a second, and any process or a whole machine can be
  ended at any step. This is where races, losses and crashes are looked for.
- **Real.** `Launcher.exe` runs twice on the machine the suite is on, with the processes it starts,
  the port, the confinement and the files, over UDP on the loopback interface. It runs the four steps
  once. This is what shows that Windows lets the installations do what the simulation says they do.

**The link is cut by a relay in the suite.** Each installation is given a socket of the relay's as
its peer, and what arrives at one leaves from the other. A cut link drops what arrives. No firewall
rule is touched, and the relay counts what arrives while it is cut, so a gate that could not send at
all is not taken for a cut link.

**The loopback exemption covers the two gates and nothing else.** An AppContainer may not send to
its own machine until an administrator exempts it ([ADR-037](ADR-037-udp-on-windows.md)). The suite
adds the two gates' AppContainers to the machine's list, reads the list again, fails unless it holds
those two more and no other program of either installation, and puts the list back at the end. Run
without an administrator's rights, it fails with the two commands that exempt them for good: the
installations' folders are always the same, so the AppContainers are too. It does not skip.

**In `Asan` the real test is marked as ignored**, because no program or app is built there. vstest then
reports it as skipped. A test that returns early would be counted as passed. The tests of other suites that need a program
Asan does not build are marked the same way.

**A hang is a failure.** Everything the real test waits for counts against one limit of 240 seconds.
Whatever still runs when the test ends is ended with its launcher. A simulated run has limits in
simulated time.

**What is held to be right is what the stores hold.** Each merge write is there once, the same one at
both machines, and the central object has one write. The console is used where nothing ends before its
time. After a crash it can't be: a line may be lost with its process, and an activation that ended
before its commit says its line again when it is run again.

**The components** are compiled in the suite from `Apps/` for the simulated runs, because Asan
builds no app. The real run uses the files the solution built.

**The same four steps can be watched.** `Build/RunDemonstrator.py` does what the real test does with
somebody at the keyboard, who cuts and restores the link ([Demonstrator.md](../Demonstrator.md)). It is a
second writer of the same steps, so CI runs it without a keyboard, and it exempts the gates with
`CheckNetIsolation`, as a person would.

## What it does not show

- **Sync from the center to the edge between real installations.** In the demonstrator's steps only the
  edge writes to the merge object, so reconciling is shown from the edge to the center. The other
  direction, which partial hosting made possible ([ADR-118](ADR-118-what-a-node-is-sent-by-sync.md)),
  is tested on the simulated platform (`AWriteOfEachMachineReachesTheOther`).
- **The end of an instance's process.** The caller's own process is not among those that are ended.
- **Two launchers that start at one moment.** Each port writes entries for its AppContainers into
  the access list of the same executables: it reads the list, adds an entry and writes it back. Two
  at once could lose one of the entries. The real test starts the second installation when the first
  one runs. An installation for each user of one machine would need this solved.
- **Two machines.** That is the prototype's second stage.

## Alternatives

- **A script under `Build/`.** It would need its own way to compare lines, its own report and its own
  step in CI, and it could not run the simulation. A suite has all of that.
- **Only the real test.** A race that shows in one run of several is a test that fails now and then,
  with nothing to repeat.
- **Only the simulation.** It has no confinement, no loopback rule and no Windows.
- **Cutting the link with a firewall rule.** It needs an administrator, it changes the machine, and a
  test that is ended would leave the rule behind.

## What this forecloses

Nothing that lasts. The suite links every service into one binary, which no program of the product
may do ([ADR-042](ADR-042-the-libraries-under-the-services.md)).
