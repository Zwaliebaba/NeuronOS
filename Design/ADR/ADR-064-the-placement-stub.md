# ADR-064 — The placement scheduler of the first stage

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked
for, 2026-12-22. The ranking is replaced by [ADR-094](ADR-094-how-placement-chooses-and-says-why.md). What is said of
the process still holds.

## Context

[ActiveObjects.md](../ActiveObjects.md#what-the-first-stage-is-made-of) asks the first stage for this much:
*this machine if it is a host, otherwise the first reachable host in the hosting set's order*.
[Execution.md](../Execution.md#placement) describes what placement is to become: constraints that
filter, then a ranking by latency, cost and energy over a description of your machines. The first
stage has no such description. The process gets the hosts with each call and is started as
ADR-056, the launcher's decision, says.

## Decision

- **The answer is an order, not one machine.** Every machine the call gave is named once, so that a
  caller that fails to reach the first has the next without asking again. This device comes first,
  whether or not anyone has heard that it is reachable. Then the others that were reachable, in the
  hosting set's order. Then those that were not, in that order too: what the broker last heard may be
  old, so a machine is tried late rather than left out.
- **Each machine carries why it stands there**: this device, reachable, or not reachable.
- **A device given twice is named once**, at the better of its two standings.
- **No constraint is applied.** Nothing in the call says how sensitive the object is, what region it
  may be in or what hardware it needs, so the stub could check none of it. It ranks inside a hosting
  set, where a sensitive task's objects were never put on a rented node
  ([ActiveObjects.md](../ActiveObjects.md#hosting)), and it adds no machine. Placement protects
  nothing in any stage (Execution.md): what stops data leaving is the egress check.
- **The process keeps nothing between calls and asks nothing of anybody.** It answers each call in
  the turn the call arrives in.
- **A record that does not read ends the process**, with the status for a broken contract, and so
  does anything on the launcher's channel but *stop*. A caller that leaves too little room for the
  answer is told the call was not started.
- **The runtime's channel closing does not end it** (ADR-056). The launcher's closing does.

## How it was tested

`Tests/PlacementCoreTests`: the ranking by itself, and the service in a simulated installation
([ADR-045](ADR-045-a-simulated-platform.md)) with the test as launcher and runtime, under one seed
in the suite and under twelve in the container, with g++'s AddressSanitizer and
UndefinedBehaviorSanitizer. MSVC and the real port run in CI only, and no test starts
`Placement.exe` by itself: the launcher's and the system tests do.

## What this forecloses

- **Placement of anything but an active object's hosts.** An app's instances start on the device in
  this stage, and no call asks where else.
- **Telling the user why in words.** The reason is a number, and whoever shows it writes the words.
- **The full ranking**, the constraints and your overrides, which are P31's.
