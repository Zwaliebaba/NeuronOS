# ADR-042 — The services and the libraries under them

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.
Later records added the program `Screen` and more edges, among them [ADR-066](ADR-066-the-fixture.md),
[ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md),
[ADR-087](ADR-087-the-workspace-as-merge-objects.md) and [ADR-106](ADR-106-the-screens-process.md). The graph as it
is now is in [AGENTS.md §2](../../AGENTS.md#2-repository-shape) and `Build/CheckProjectFiles.py`.

## Context

The services of [Platform.md](../Platform.md#what-neuroncore-is-on-a-machine) need four things that no project holds:
one canonical encoding per type (R21), the IPC their processes talk over, a way to test them against crashes, cut links
and skewed clocks, and the merge types of [Objects.md](../Objects.md#crdt-types). Several changes build these at the
same time, and each would otherwise edit the solution, the checker's registry, `.clang-tidy` and AGENTS.md §2.

## Decision

Each is a static library of its own with a suite in `Tests/`. They land empty, holding only the placeholders the
SuiteSmoke rule asks for. The shape is the one [BuildPlan.md](../BuildPlan.md) sets out.

| Project | References |
|---|---|
| `Encoding` | `PCode`, `Crypto`, `CoreLibrary` |
| `Ipc` | `Platform`, `PCode`, `CoreLibrary` ([ADR-044](ADR-044-the-ipc-between-the-processes.md)) |
| `Merge` | `Encoding`, `PCode`, `Crypto`, `CoreLibrary` |
| `Tools/SimulatedPlatform` | `Platform`, `CoreLibrary` |

| `Session`, `Sync` | `Encoding`, `PCode`, `Crypto`, `CoreLibrary` |
| `Tools/FixtureCore` | `Encoding`, `Platform`, `PCode`, `Crypto`, `CoreLibrary` |

A service is a static library, `<Program>Core`, with a suite, and a console application `<Program>` that links it,
because a unit-test DLL can't link a program. `Launcher`, `Gate`, `Placement`, `Broker`, `ObjectStore`,
`RuntimeService` and `Instance` are the programs. Each may use `Ipc`, `Encoding`, `Platform`, `PCode`, `Crypto` and
`CoreLibrary`; the broker also `Session`, the object store `Sync`, the runtime service `Runtime` and `Merge`, and the
instance's program `Runtime`. The broker, the object store and the runtime service also use `Rules`
([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md)). No service references another's library.

`Tools/Fixture` is a tool front (R13). The suites of `Ipc`, `Session`, `Sync` and the services may also use
`SimulatedPlatform`.

`SimulatedPlatform` implements the platform contract and is not a port: it has no platform directory, includes no
Windows SDK header, may not use the standard headers that reach the platform (R13), and never ships, which is why it is
in `Tools/`. It does not define `OpenPort`, which the real port does.

## What this forecloses

Encodings are not spread over the projects that own the types: a type that is hashed, signed or sent is encoded in
`Encoding`, unless a later ADR says otherwise. An edge not in the table needs a change to the checker and a reason.
