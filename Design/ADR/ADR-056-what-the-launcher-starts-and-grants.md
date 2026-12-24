# ADR-056 — What the launcher starts, grants and stops

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.
[ADR-106](ADR-106-the-screens-process.md) has since added a sixth service, the screen, which the launcher starts only
with `--screen on`. [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md) proposes two more processes for key
hardware, one of them not confined, and one call that the launcher takes from the broker.

## Context

[Platform.md](../Platform.md#what-neuroncore-is-on-a-machine) has one table of the processes an installation is made of,
and what each holds. [ADR-025](ADR-025-the-platform-contract.md) gave the launcher the means to carry it out: a process
is started with the grants and the channels the launcher names, and is confined to exactly those. Left open were which
processes share a channel, how a service learns which of its channels is whose, what the runtime says to have an
instance started, and how everything stops.

The launcher is the one process that is not confined. Whoever controls it controls the account. So the question behind
each choice here is what the launcher has to read, and from whom.

## Decision

### The plan

`LauncherCore/InstallationPlan.h` holds the table as data, and the launcher does nothing that is not in it.

| Service | Granted | Channels, beside the launcher's |
|---|---|---|
| Object store | storage | broker, runtime |
| Network gate | network | broker |
| Identity broker | later channels | gate, object store, runtime |
| Placement scheduler | nothing | runtime |
| Runtime | later channels | broker, object store, placement scheduler, each instance |
| Instance | nothing | runtime |

- **The launcher has a channel to each service and none to an instance.** An instance runs what an app gave it, and the
  launcher reads nothing from it.
- **The services are started in the order of the table.** Every channel is made before the first of them, because a
  process gets its channels when it starts. A service may therefore call one that has not started yet, and its call
  waits in the channel.

### What a service is started with

A service's start-up bytes are one record, `ServiceStart`, in the canonical encoding (ADR-043): which service it is, who
is at the other end of each of its channels in their order, the installation's own address for the gate, and the peer's
address for the broker. The launcher's channel is always the first. An instance gets no bytes: it has one channel, and
its runtime tells it the rest.

**This departs from ADR-025, which has the launcher pass configuration over its channels.** In the start-up bytes it is
there before the service's first turn, so no service has a state in which it runs and does not know who it is. The gate
gets no peer address and the broker does, because the gate sends where the broker says.

### What is said over the launcher's channels

`Encoding/LauncherRecords.h` has all of it. No record is longer than 64 bytes.

- **The runtime asks for `LaunchInstance`, `LaunchIntake` or `EndInstance`**, with a number the runtime chose. Each is
  always 11 bytes, and the answer 3. `LaunchIntake` starts the program that reads one app's package, with a door that a
  program outside can come through ([ADR-142](ADR-142-bringing-in-an-app.md)): only where a person sits, ten seconds
  after the one before at the earliest, and for six minutes at most. This is the only thing the launcher ever reads from another process that is not an empty answer. The
  other services have a window of zero calls (ADR-044), so a call from one of them breaks its channel's rules.
- **The instance's channel arrives in the runtime with that number as its label**, before the answer or after it. A
  number is from 1 to 2^63 - 1. The labels from 2^63 are for a service that was replaced (ADR-057), so that a runtime
  that has been told of one can't take it for an instance.
- **`InstanceProcessEnded` comes exactly once for each instance whose start was answered `Done`**, however it ended. Its
  number is free from then on and not before, so a report can never be taken for the end of a later instance.
- **At most 256 instances run at once**, those counted that have ended and are not yet reported.
- **A runtime that breaks these rules is ended**: one that sends a call the launcher can't read, or that leaves no room
  for an answer or a report. It is then replaced as ADR-057 says. The launcher doesn't try to work out what was meant.

### Stopping

Ctrl+C stops an installation, and so does closing the console's window, or the screen's
([ADR-106](ADR-106-the-screens-process.md)). The launcher asks the services one after another, `StopService`, in the
reverse of the order they were started, and asks the next when the last has ended. So a service can still use those
before it: the runtime can write to the object store until its own end, and the object store stops when nobody can ask
it anything.

A service answers with an empty record, does what must be done and ends with status 0. All together have 4 seconds,
because Windows ends a program 5 seconds after its console's window is closed. Whoever has not ended by then ends with
the launcher, because each process's job closes with it. That has to be safe anyway: a power cut gives no seconds at all.

The instances are not asked. They end with their runtime, which is the one to have told them.

The launcher's exit status says which it was: 0 stopped, 1 could not start the installation, 2 did not understand its
command line, 3 stopped, with a service that did not end in time or not with status 0, 4 stopped because the object store
can't use what is stored ([ADR-057](ADR-057-what-is-started-again.md)).

### The command line

`Launcher --installation "C:\NeuronCore\home" --address 192.0.2.1:4100 --peer [2001:db8::1]:4200`. The peer may be left
out, and so may `--screen on`. A value in double quotes runs to the next one, and nothing in it has another meaning.
Host names are refused: the launcher would have to ask a resolver, and it reads nothing from a network.

## How it is tested

`LauncherCoreTests` runs the launcher with stand-ins for the services, which say on the console what they were given and
what their attempts at a socket and a store came to. In the simulated platform (ADR-045) it does so under many orders,
with a crash at any point. `RealInstallationTests` starts the same stand-in, `Tests/LauncherProbe`, as real confined
processes, one copy of the program for each service because what a program may reach is tied to its name.

## What it does not do

- **A service that hangs is not noticed** until the installation is stopped. The launcher sees that a process ended, not
  that it stopped working. A regular call would show it, and also end a service whose machine was asleep or slow. It
  waits until there is a service that has hung.
- **It limits neither memory nor processor time**, which Platform.md defers.

## Alternatives

- **The runtime starts its instances.** ADR-025 has why not: they would share its confinement.
- **The services tell the launcher which channels they want.** The launcher would then decide at run time, on a request
  from a process that may have been taken over, and the table could not be read off the code.
- **One stop call to all at once.** Faster, and the runtime would find its object store gone halfway through its last
  write.
- **A configuration file.** The launcher would read and parse it unconfined, for two addresses.

## What this forecloses

A service can't ask for a channel to another while it runs. A new pair is a new row in the plan, which is where it
belongs: who can reach whom is a security decision, and it is now one that shows in a diff.
