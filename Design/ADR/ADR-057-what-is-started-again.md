# ADR-057 — What is started again when a service ends

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22. That
the gate is replaced alone is the owner's decision, of the same day. [ADR-106](ADR-106-the-screens-process.md) added the
screen, which is replaced alone too, unless the person closed its window: that stops the installation.

## Context

A service that ends has to be replaced, and what others held of it has to become invalid
([BuildPlan.md](../BuildPlan.md), P12). A channel closes by itself when either end is gone. The question is how the
others get a channel to the new process.

[ADR-025](ADR-025-the-platform-contract.md) has the owner's rule of 2026-12-20: a process gets its channels when it
starts, and the runtime is the one process that receives any later.

## Decision

- **The placement scheduler is replaced alone.** Its one neighbor is the runtime, which may receive a channel. The
  runtime gets the new one labelled with 2^63 and the scheduler's number, and its old one closes.
- **The network gate is replaced alone** *(owner's decision, 2026-12-22)*, in the same way: its one neighbor is the
  broker, which from now on may receive a channel too.
- **When any other service ends, everything is ended and started again.** The broker and the object store each have a
  neighbor that can't be given a new channel, and a runtime that is gone has taken the table of every handle with it.
  All handles, sessions and instances go. What was durable is not affected.
- **Nothing is started before all that ran is gone.** Otherwise a new object store could open the stores while the old
  one still wrote, and the gate could find its port number taken.
- **The wait before a start is 0.1 s, and doubles to at most a minute** while a service keeps ending. A run of a minute
  resets it. Apart from a store that is refused, below, the launcher never gives up, because a node may have nobody
  there to start it again. A first start that fails also ends the launcher, with the reason: then somebody has just
  typed the command.
- **A store that is refused stops the installation.** The owner decided on 2026-12-22 that a damaged store does not open
  ([ADR-112](ADR-112-a-damaged-store-is-refused.md)). Every start would end the same way, so the object store ends with a
  status of its own for it, 100 for a damaged store and 101 for one that this version did not write. On these the
  launcher says what is wrong and that starting again won't help, stops the others in their order and ends with status 4.
  They count from the object store alone. From any other service they would only be a way to keep the installation down
  that is not needed. A store that failed in any other way may come back, and is started again.
- **A service whose neighbor's channel closes keeps running, and waits.** It can't tell a neighbor that crashed from an
  installation that is stopping, and the launcher can.

The plan says for each service whether it is replaced alone. `CanBeCarriedOut` holds at compile time that each neighbor
of one that is may receive a channel, so the plan can't promise what the port would refuse.

## The gate, and a second process that receives channels

**The gate is the most exposed process.** It reads what strangers send. If its crash restarted everything, whoever could
crash it with a datagram could also end every handle and running app on the machine, as often as the wait allows. Now
such a crash costs the datagrams under way, and a handshake that was under way is begun again. Sessions with other
machines go on, because they end in the broker, and the new gate passes on sealed datagrams of connections it does not
know (ADR-051). So does work on the machine itself.

It widens the owner's rule of 2026-12-20 by one process, and that process holds the keys. What keeps it small: the
channel comes only from the launcher, over the pipe the port keeps for it, and the launcher hands the broker one only
for a gate it has started itself. The broker takes a channel whose label is the gate's, and no other.

## Alternatives

- **Replace each service alone.** The broker, the object store and the runtime would each need a way to go on with a
  neighbor that has forgotten everything. That is a protocol for each pair, and a state for each that is reached only
  after a crash, which is where the defects would be. A start of the whole is the path that is taken every day.
- **Give up after some number of tries.** A desktop would be left with a message, and a node with nothing.
- **End the launcher, and let Windows start it again as a service.** The launcher runs under the person's account from a
  console today, and there is nothing above it.

## What this forecloses

Nothing in a service may count on outliving a neighbor, apart from the broker with the gate, and the runtime with the
placement scheduler. A service that has to keep something over a restart keeps it in the object store.
