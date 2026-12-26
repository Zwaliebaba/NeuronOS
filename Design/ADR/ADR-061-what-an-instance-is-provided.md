# ADR-061 — What an instance is provided

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

## Context

A component reaches the world only through the interfaces it imports
([Components.md](../Components.md)). The design says which things exist (an object's content, other
active objects, kept intents, the console) and not which interfaces carry them, in what layout, or
how an import finds what it leads to before an app has a manifest (P32). The demonstrator apps
(ADR-068) need all of it now. The interfaces were agreed with that thread and are `Apps/Nc`'s headers
as ncc reads them. The runtime knows each by the hash of its description.

## Decision

- **The runtime stands behind nine interfaces**, and knows them by hash
  (`RuntimeServiceCore::StandardInterfaces`):

  | Interface | Operations | Hash |
  |---|---|---|
  | `NcConsole` | `Write(stream, bytes)` | `16bf47db…6857` |
  | `NcCounter` | `Add(int64)` write, `Read(out int64)` read | `ca69f6d4…fa2a` |
  | `NcValue` | `Read(out bytes)` read, `Write(bytes)` write | `5a284d47…4456` |
  | `NcContent` | `Size(out count)` read, `Read(offset, out bytes)` read, `Replace(offset, removed, bytes)` write ([ADR-126](ADR-126-large-content-from-an-app.md)) | `a259d8a1…08e8` |
  | `NcKeeper` | `Keep(waitNanoseconds, token)` write | `3e94e570…3bf5` |
  | `NcKept` | `Resolved(token, outcome, detail)` write, exported by the component | `e95cbfb3…18b6` |
  | `NcWatch` | `Next(waitNanoseconds, afterVersion, out state)` read, for a started program | `e0af5de0…cd12` |
  | `NcView` | `Show(waitNanoseconds, list)` read, `Next(waitNanoseconds, out event, out text)` read, for a program that is a view ([ADR-107](ADR-107-how-neuroncore-asks-you.md)) | `e002f408…4adb` |
  | `NcProgram` | `Run(arguments, out status)` write, exported by a started program | `1af73968…ccea` |

- **An import is bound by what it is.** One of the five the runtime provides leads to the runtime.
  Any other import goes by the app's links ([ADR-097](ADR-097-starting-an-app.md)), which replaced
  the rule that stood here: an import took the next capability the object held. An import that fits
  neither, and the call is *rejected* before anything runs.
- **`NcCounter` is for an object that merges, `NcValue` and `NcContent` for one that a single device decides.** The
  others are not bound for that object.
- **The call is entered at the component's export of the interface the object is bound to**, and a
  delivery (ADR-060) at its export of `NcKept`.
- **`NcCounter`.** `Add` is staged and saturates. `Read` is the sum over every admitted version plus
  what is staged. A version's content is one 64-bit sum, little-endian, and the content version is 1.
  `Merge::Counter` is not used: it had no byte encoding for an operation when this was decided
  ([ADR-053](ADR-053-the-content-of-a-change.md) has one), and a counter that only ever adds needs
  none.
- **`NcValue`.** `Write` stages at most 512 KiB, `Read` gives what is staged or else the content of
  the last admitted version. A value that does not fit the room the caller gave is *rejected* as
  *result too large*.
- **Which versions count is the broker's word** (`JudgeChanges`), asked for every read.
- **`NcKeeper.Keep`** keeps the last write the activation sent across a splittable link, if that
  ended *unreachable*, *timed out*, *busy* or *not committed*, and at most once. Anything else is
  *rejected* as *nothing to retry*. An activation keeps at most 8. The `wait` is the deadline of each
  later attempt and the token is the object's own name for the intent, which `Resolved` hands back.
- **`NcConsole.Write`** is cut into lines of at most 4000 bytes, control characters become `?`, and
  both streams go to the installation's one console. A console that takes nothing loses the line.
- **Content is sealed under its epoch's key** (`RuntimeServiceCore/ContentSeal.h`,
  [ADR-073](ADR-073-what-the-runtime-service-seals.md)). The form that said "no cipher" is gone.
  The epoch, its key and the writer named beside a chunk are the broker's (`FindEpoch`).
- **A call out that passes a handle is *rejected*.** Nothing the runtime provides takes one yet.
- **A message of an instance is at most 1 MiB**, which is what a kept intent can hold.
- **A program the installation starts is bound by its record, and not by what it holds**
  (`Encoding/StartedPrograms.h`, ADR-060). The record names one thing for each import, in the
  component's order: the console, an active object with the capability to call it by, or an object
  to watch. What a view is handed is worked out in the same form
  ([ADR-128](ADR-128-the-view-of-an-app-you-publish.md)). The runtime
  checks each against the component: the hash for the console and the watch, the interface the record
  names for an object, and a splittable link for the last two. One that does not fit, or a count that
  differs, and the program is not run.
- **`NcWatch.Next`** answers with the object's state on this machine once its version is above the
  one given, and at once if it already is. Otherwise it waits, and is answered *timed out* at its
  deadline: nothing changed, and nothing is left to resolve. A wait without a deadline is
  *rejected*.
- **The state is read from three places**: the count of the object's changes from the store, *not
  yet synced* from `ReadSyncState` over the hosts the broker names, which is true while any of them
  lacks a change, and the count of intents the object kept here and has not been told of.
- **The version counts what this program could be told**, from 1, and rises whenever one of the
  three differs from what it was last read as. It means nothing to another program or after a
  restart.
- **The state is read again** when the store says that the object or its sync state changed, when a
  call to the object here has ended, and when the count of kept intents moved.

## How it was tested

The tests of ADR-060 run components of two shapes through a stand-in for the component reader: one
that imports an active object, `NcCounter`, `NcKeeper` and `NcConsole` and exports its own interface
and `NcKept`, and one that imports `NcValue`. They cover a read that sums three versions, a value
read back after two writes, a write tried in a read, a kept intent from keeping to `Resolved`, and
an object whose own capability comes first among those it holds.

A third shape is the caller's: it imports `NcWatch`, the merge object and `NcConsole`, in the order
`Apps/Caller` does, and exports `NcProgram`. Its tests cover a watch that answers at once, one that
is told of each change while a write is owed and the other machine is away, one that times out 24
times, and a record whose imports do not fit. The two new hashes are what ncc gives for
`Apps/Caller` on this branch.

## Open

- **`NcWatch` is only for a started program.** An active object's component that imports it is
  *rejected* as *wrong interface*.
- **A watch learns of a write made here only through the runtime**, since the store tells of other
  devices' changes alone. A write that reaches the store some other way is seen at the next call.
- **Nothing is cached.** A counter is summed from every version on each first read of an
  activation.
- **The real component reader is not run by these tests**, only by its own (`Runtime::Component`).
  The hashes above are checked against ncc's output by the apps' thread, not here.
- **Creating an object, minting a token and passing a handle have no interface.**

## What this forecloses

- A counter that takes away or resets needs a new content version.
