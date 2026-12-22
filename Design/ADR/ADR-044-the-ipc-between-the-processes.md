# ADR-044 — The IPC between the processes

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked
for, 2026-12-22.

## Context

A port gives two processes a channel that carries whole messages of at most 1 MiB and tells a
sender that is too far ahead *full* ([ADR-025](ADR-025-the-platform-contract.md)).
[Components.md](../Components.md#what-a-call-carries) says what a call and its answer carry. What
lies between was open ([Platform.md](../Platform.md#deferred)): what a message holds, which call an
answer belongs to, how a call is canceled, and what keeps one process from burying another.

Two facts shape the answer. A process is one thread that reads every channel it holds each time it
waits, so it can't stop reading one of them: *full* on the channel shows that a process is slow, and
never that it has enough. And one of the two ends may have been taken over. An instance interprets
an app's code, and the process that reads what it sends is the runtime, which holds content keys.

## Decision

### Calls, and nothing else

- **`Ipc` is a library both ends link**, and the two ends are alike: either may call the other at
  any time.
- **Everything between two processes is a call that is answered.** There is no one-way message. What
  the network gate hands the identity broker is a call too, with an answer that may be empty. The
  answer is what makes room for the next one, so nothing can be sent that nothing holds back.
- **A record is opaque here.** The bytes of a call and of an answer are defined in `Encoding`
  (ADR-043), and `Ipc` reads none of them. Two numbers travel beside a call's record, because `Ipc`
  acts on them: the time left, and the room for the answer. **On a channel that time left is the
  one that counts**, whatever a record says, because it is filled in as the call is sent and not
  while it waits to be.
- **The authority a call exercises is in its record**, as a handle's number (AGENTS.md R19). A
  handle means something on the channel it was given on and nowhere else, and ends with it. So a
  service that restarts has new channels, and every handle it gave is gone.

### Frames

One message of a channel is one frame, of at most 64 KiB. That is what a port moves without growing
a buffer. All numbers are little-endian and nothing is padded.

| Kind | Frame | After the kind (`u32`) |
|---|---|---|
| 1 | Open | version `u32` (1), calls `u32`, bytes of calls `u64`, bytes of answers `u64` |
| 2 | Call, first | call `u64`, time left in nanoseconds `u64`, record size `u32`, room for the answer `u32`, piece |
| 3 | Call, more | call `u64`, piece |
| 4 | Answer, first | call `u64`, record size `u32`, piece |
| 5 | Answer, more | call `u64`, piece |
| 6 | Not started | call `u64` |
| 7 | Cancel | call `u64` |

- **A record is cut one way only**: every frame of it but the last is full. The records on their
  way take turns, a frame each, so a large one holds up none of the others. Open, not started and
  cancel go before any piece.
- **A record is at most 16 MiB.** A store's largest record, 4 MiB, fits with room for what goes
  round it.
- **A call's number is its caller's**, counts from 1 and only rises. It is 64 bits, so it is never
  used twice.
- **The time left is counted from when the first frame is sent**, and the receiver adds it to its own
  clock, because a port's clock means nothing in another process. All bits set means no deadline,
  for a call that waits on nothing outside the machine.
- **Open is the first frame from each end, once.** Both ends are of one installation, so there is no
  negotiation: another version is a broken connection.

### Backpressure

- **Each end states a window when it opens**: how many calls it takes on at once, how many bytes
  their records may have together, and how many bytes their answers may have together. The
  ceilings are 1,024 calls and 64 MiB each way. An end that serves nobody states zeros.
- **A call holds its place from its first frame until its answer has gone.** No credit is ever sent
  back by itself: the answer is the credit.
- **A caller with no room is told *full* at once, and told again when there is some.** `Ipc` keeps no
  queue of calls it could not send. The caller has the deadline and knows what to do about it, and
  nothing waits where nobody can see it ([Failure.md](../Failure.md#showing-it-to-you)). A call
  that is larger than the window is told so, and not to wait.
- **A process always reads.** The windows are what bounds memory, and not the channel, so two
  processes that both have more to send than their channel takes can't stop each other.

### Canceling

- **A cancel is a request and changes no promise.** A call that was begun is still answered once,
  and the answer says what is true: *not started*, or what became of the work. A process
  that is asked may stop, or finish. This is how a process that must itself answer someone learns
  whether an effect happened.
- **A call not yet sent whole ends at once**, as not started. The receiver never had all of it.
- **At its deadline a call ends for its caller, and a cancel is sent.** The answer still comes, is
  dropped, and only then gives the place back: the other end may still be at work, and a caller that
  counted the place as free would send more to a process that is behind.
- **A call that arrives whole after its deadline is not started**, and `Ipc` answers so by itself.
- **Work done for a canceled call cancels the calls it made**, which is the service's to do, as is
  passing on the deadline (AGENTS.md R22).

### How a call ends

Every call ends in exactly one event for its caller: an answer, or one of these.

| End | When | Outcome |
|---|---|---|
| Not started | The other end refused it, or it was canceled or ran out of time first | *busy* |
| Not sent | The connection closed before it had been sent whole | *unreachable* |
| Timed out | The deadline passed after it had been sent | *timed out* |
| Lost | The connection closed after it had been sent | *timed out* |

- **A lost call is *timed out*, early.** No answer will come before the deadline, the effect is
  unknown, and whether a retry is safe depends on the receiver. That is what the outcome says. The
  set of outcomes is fixed (AGENTS.md R22), so none is added for it.
- **The runtime does better for an instance that ended**, since it saw every write the instance
  sent: *not committed* or *needs checking*
  ([Components.md](../Components.md#components-and-links)).
- **When the caller is gone, a call that was handed over is the service's to finish or drop**, and
  one that was not handed over yet is never started.

### An end that breaks the contract

Anything the above does not allow closes the connection: a frame that does not read, a call outside
the window, a number that does not rise, an answer to a call that was not sent, a second cancel.
There is no error message, since nothing sensible reads one. The process is told that the other end
broke it, and decides: the runtime stops such an instance.

### In the code

- **`Connection` is all of the above, with no port and no clock.** Frames go in and out as bytes and
  the time is an argument, so every ordering can be tried in a unit test.
- **`ChannelLink` joins one to a port's channel.** When sending finds the other end gone, it goes on
  reading until the port says *closed*, because answers sent before that are still coming.
- **`Ipc` references `Platform`, `PCode` and `CoreLibrary`.** That changes the row in
  [ADR-042](ADR-042-the-libraries-under-the-services.md): it reads no record, so it needs neither
  `Encoding` nor `Crypto`. `PCode` is there for the outcomes in the table above.

## How it was tested

- `Tests/IpcTests`: each frame against bytes written by hand and each refusal; each way a call can end;
  the window at its last byte and one past it; and 200 seeded runs in which two ends do everything
  they may in a random order, after which every call has ended once and every place has come back.
  Two links run over a channel of the real port, with a record four times what the channel holds.
- `Fuzz/IpcFuzz` drives one end with scripts of what the other sends and what the process asks. An
  instance's channel is not storage or the network, which is where AGENTS.md §3 asks for a target,
  but it is where confinement says an attacker would be.
- In the container the suite ran under g++'s AddressSanitizer and UndefinedBehaviorSanitizer, with a
  stand-in for the port, and the fuzz target ran 200,000 scripts mutated at random from its seeds,
  without coverage to guide it. MSVC, the real port and libFuzzer run in CI only.
- 23 single changes to `Connection.cpp`, chosen by hand, were each run against the suite. Two were
  not noticed, and each has a test now.

## What this forecloses

- **One-way messages, and an answer in parts that a caller reads as they come.** A long result is
  several calls, or an object.
- **An app that cancels.** No interface offers it. The runtime cancels on an app's behalf, at a
  deadline or when it stops an instance.
- **Priority between calls.** Records take turns. If one kind of call must never wait for another,
  it gets a channel of its own, which the launcher hands out at start.
- **Two versions of NeuronCore's processes running as one installation.** An update restarts them all.
- **Windows that grow and shrink.** The sizes are guesses, and stated by each process, so changing
  one is not a change of the format. Nothing here was measured.
