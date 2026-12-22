# ADR-058 — The instance's program

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

## Context

[Platform.md](../Platform.md#what-neuroncore-is-on-a-machine) says an instance's process holds one
memory and one channel, and interprets P-code. ADR-111 fixed the calls on that channel,
[ADR-046](ADR-046-splittable-links-in-the-runtime.md) what `Runtime::Instance` leaves to the program
around it, and ADR-045 that a program is handed one event at a time and never waits. They leave open
how a long call and the channel share the one thread, what the process does with an answer the
contract does not allow, and what it can't say in the runtime's records.

## Decision

- **The process takes what the launcher gives an instance and nothing else:** exactly one channel,
  no start-up bytes and no grants. It runs until that channel closes, and then ends with status 0.
- **A call is run a slice at a time**, of 2²⁰ steps. Between two slices the channel is read, so an
  instance that loops still turns a second call away as *busy* and still ends when the channel
  closes. Stopping a call that runs on is the runtime's to do, by ending the process: the instance
  acts on no cancel.
- **A call that is already past its deadline is not started** (AGENTS.md R22).
- **A call across a fused link to the runtime has no deadline.** It waits on nothing outside the
  machine. One across a splittable link takes `PendingDeadline`.
- **A retry that the runtime did not start is *timed out***, not *busy*: an attempt that did nothing
  says nothing of the write (ADR-046).
- **Components are verified in the instance again** (AGENTS.md R27), and each one's memory is a
  region of the process's own port, within the ceiling the runtime states for all of them.
- **A runtime that breaks the contract ends the process**, with a status of its own: bytes that are
  no record, results that are not the call's, or an answer `Runtime::Instance` refuses. An instance
  can do nothing about a broken runtime, and what it might go on to send would rest on it.
- **The runtime must take answers of 16 MiB to a call out.** An instance does not know how large an
  answer an interface can give, so it leaves room for any record.
- **A handle that leads to a member of the same instance can't leave it.** The runtime has no number
  for one. A call to the runtime that passes one is *rejected* as *wrong interface* and nothing is
  sent. An operation that returns one to the runtime is reported as a fault of kind *bad answer*.
  Nothing the runtime provides today takes a handle of a fused interface.
- **A call to an instance that has ended or faulted is *rejected*.** So is an entry before the start,
  a second start, and a start that fails for any reason: a component that does not verify or bind, a
  memory over the ceiling, or a region the platform will not give.

## How it was tested

`InstanceCoreTests` drives the program on the simulated port against a stand-in for the runtime:
printing through a console, a fault and its place, `end`, a long call in slices, an endless one, a
second call meanwhile, a splittable call nobody answers, a lent handle, and each refusal. One test
starts the built `Instance` confined through the Windows port and has it print.

## Open

- **Why a start failed is not said.** The answer is *rejected* with no detail, so a test or a
  console can't tell a bad signature of interfaces from a memory over the ceiling.
- **The step budget is not a ceiling.** What an instance may spend in all is still deferred
  ([Execution.md](../Execution.md#instances)).
- **Two paths have no test:** a handle of a member on its way out, and an answer too large for the
  room the runtime left.

## What this forecloses

- **A second channel, or a thread of its own, in an instance.**
- **An instance that goes on after its runtime broke the contract.**
