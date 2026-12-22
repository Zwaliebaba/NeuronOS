# ADR-042 — The libraries under the services

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.

## Context

The services of [Platform.md](../Platform.md#what-neuroncore-is-on-a-machine) need four things that no project holds:
one canonical encoding per type (R21), the IPC their processes talk over, a way to test them against crashes, cut links
and skewed clocks, and the merge types of [Objects.md](../Objects.md#crdt-types). Several changes build these at the
same time, and each would otherwise edit the solution, the checker's registry, `.clang-tidy` and AGENTS.md §2.

## Decision

Each is a static library of its own, at the top level, with a suite in `Tests/`. They land empty, holding only the
placeholders the SuiteSmoke rule asks for.

| Project | References |
|---|---|
| `Encoding` | `Crypto`, `CoreLibrary` |
| `Ipc` | `Encoding`, `Platform`, `Crypto`, `CoreLibrary` |
| `SimulatedPlatform` | `Platform`, `CoreLibrary` |
| `Merge` | `Encoding`, `Crypto`, `CoreLibrary` |

`IpcTests` may also use `SimulatedPlatform`, to test channels in one process.

`SimulatedPlatform` implements the platform contract and is not a port: it has no platform directory, includes no
Windows SDK header, may not use the standard headers that reach the platform (R13), and never ships. It is at the top
level, not in `Platform/`, so that what an installation is made of never has to reference it.

## What this forecloses

Encodings are not spread over the projects that own the types: a type that is hashed, signed or sent is encoded in
`Encoding`, unless a later ADR says otherwise. An edge not in the table needs a change to the checker and a reason.
`Encoding` may not depend on `PCode`, so a description's bytes stay where they are.
