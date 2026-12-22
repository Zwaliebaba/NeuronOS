# ADR-057 — What is started again when a service ends

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22. One
question is with the owner, below.

## Context

A service that ends has to be replaced, and what others held of it has to become invalid
([BuildPlan.md](../BuildPlan.md), P12). A channel closes by itself when either end is gone. The question is how the
others get a channel to the new process.

[ADR-025](ADR-025-the-platform-contract.md) has the owner's rule of 2026-12-20: a process gets its channels when it
starts, and the runtime is the one process that receives any later.

## Decision

- **The placement scheduler is replaced alone.** Its one neighbor is the runtime, which may receive a channel. The
  runtime gets the new one labelled with 2^63 and the scheduler's number, and its old one closes.
- **When any other service ends, everything is ended and started again.** The broker, the gate and the object store each
  have a neighbor that can't be given a new channel, and a runtime that is gone has taken the table of every handle with
  it. All handles, sessions and instances go. What was durable is not affected.
- **Nothing is started before all that ran is gone.** Otherwise a new object store could open the stores while the old
  one still wrote, and the gate could find its port number taken.
- **The wait before a start is 0.1 s, and doubles to at most a minute** while a service keeps ending. A run of a minute
  resets it. The launcher never gives up, because a node may have nobody there to start it again. Only a first start
  that fails ends the launcher, with the reason: then somebody has just typed the command.
- **A service whose neighbor's channel closes keeps running, and waits.** It can't tell a neighbor that crashed from an
  installation that is stopping, and the launcher can.

The plan says for each service whether it is replaced alone. `CanBeCarriedOut` holds at compile time that each neighbor
of one that is may receive a channel, so the plan can't promise what the port would refuse.

## The question with the owner

**The gate is the most exposed process, and today its crash costs everything.** It reads what strangers send. If a
datagram can crash it, whoever sends that datagram ends every session, handle and running app on the machine, as often
as the wait allows. If the broker, too, might receive a new channel after its start, the gate would be replaced alone,
and only the datagrams under way would be lost.

It costs a widening of the owner's rule: `receivesChannels` for the process that holds the keys. The channel would still
come only from the launcher, and only for the gate. I recommend it. Until the owner decides, the rule stands and the
gate's end restarts everything. The code and its tests cover both, and the change is two values in the plan.

## Alternatives

- **Replace each service alone.** The broker, the object store and the runtime would each need a way to go on with a
  neighbor that has forgotten everything. That is a protocol for each pair, and a state for each that is reached only
  after a crash, which is where the defects would be. A start of the whole is the path that is taken every day.
- **Give up after some number of tries.** A desktop would be left with a message, and a node with nothing.
- **End the launcher, and let Windows start it again as a service.** The launcher runs under the person's account from a
  console today, and there is nothing above it.

## What this forecloses

Nothing in a service may count on outliving a neighbor, apart from the runtime and the placement scheduler. A service
that has to keep something over a restart keeps it in the object store.
