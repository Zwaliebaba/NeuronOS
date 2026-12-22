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

- **The runtime stands behind five interfaces**, and knows them by hash
  (`RuntimeServiceCore::StandardInterfaces`):

  | Interface | Operations | Hash |
  |---|---|---|
  | `NcConsole` | `Write(stream, bytes)` | `16bf47db…6857` |
  | `NcCounter` | `Add(int64)` write, `Read(out int64)` read | `ca69f6d4…fa2a` |
  | `NcValue` | `Read(out bytes)` read, `Write(bytes)` write | `5a284d47…4456` |
  | `NcKeeper` | `Keep(waitNanoseconds, token)` write | `3e94e570…3bf5` |
  | `NcKept` | `Resolved(token, outcome, detail)` write, exported by the component | `e95cbfb3…18b6` |

- **An import is bound by what it is.** One of the four the runtime provides leads to the runtime.
  Any other import across a splittable link leads to an active object: the first takes the first
  capability the object was delegated that it may invoke, the second the next, in the order the
  broker holds them, and the object's own capability is passed over. This stands in for the app's
  manifest and goes when P32 arrives. An import that fits neither, or one more than there are
  capabilities, and the call is *rejected* as *wrong interface* before anything runs.
- **`NcCounter` is for an object that merges, `NcValue` for one that a single device decides.** The
  other one is not bound for that object.
- **The call is entered at the component's export of the interface the object is bound to**, and a
  delivery (ADR-060) at its export of `NcKept`.
- **`NcCounter`.** `Add` is staged and saturates. `Read` is the sum over every admitted version plus
  what is staged. A version's content is one 64-bit sum, little-endian, and the content version is 1.
  `Merge::Counter` is not used: it has no byte encoding for an operation, and a counter that only
  ever adds needs none.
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
- **Content is sealed by a stand-in**: two bytes that say "no cipher", then the content
  (`RuntimeServiceCore/ContentSeal.h`). P20 replaces it with the cipher of ADR-049 and refuses this
  one. The epoch and the writer named beside a chunk are the broker's (`FindEpoch`).
- **A call out that passes a handle is *rejected*.** Nothing the runtime provides takes one yet.
- **A message of an instance is at most 1 MiB**, which is what a kept intent can hold.

## How it was tested

The tests of ADR-060 run components of two shapes through a stand-in for the component reader: one
that imports an active object, `NcCounter`, `NcKeeper` and `NcConsole` and exports its own interface
and `NcKept`, and one that imports `NcValue`. They cover a read that sums three versions, a value
read back after two writes, a write tried in a read, a kept intent from keeping to `Resolved`, and
an object whose own capability comes first among those it holds.

## Open

- **`NcWatch` is not provided** (`Next(afterVersion)` giving the version, *not yet synced* and the
  count of pending intents). `ReadSyncState` and `SyncStateChanged` are there for it (ADR-111).
- **Nothing is cached.** A counter is summed from every version on each first read of an
  activation.
- **The real component reader is not run by these tests**, only by its own (`Runtime::Component`).
  The hashes above are checked against ncc's output by the apps' thread, not here.
- **Creating an object, minting a token and passing a handle have no interface.**

## What this forecloses

- A counter that takes away or resets needs a new content version.
- An app can't choose which capability an import gets until it has a manifest.
