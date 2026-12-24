# ADR-001 — The first projects

**Status:** accepted by the owner, 2026-12-19. Amended by the owner the same day: the library
project is `CoreLibrary`, not `Library`, and the test suites live in `Tests/`. Amended again by
[ADR-010](ADR-010-one-writer-of-a-component.md), which adds `ComponentWriter` and its suite, and
by [ADR-011](ADR-011-development-tools-live-in-tools.md), which puts `ComponentWriter`, `Assembler`
and `Pasm` in `Tools/`. These are the first projects: later records add many, and [AGENTS.md
§2](../../AGENTS.md#2-repository-shape) has them all.

## Context

AGENTS.md §2 leaves the project list open until the first project is created, and says it is
recorded there and in an ADR at that point. The first code is the P-code runtime's trusted core
and the assembler ([Components.md](../Components.md)), with the library and the hash they need.
None of it touches the platform, so there is no port yet and no service.

Three things share the list of instructions, the component file's layout and the numbers of the
outcomes: the verifier, the interpreter and the assembler. The design wants that list to have one
source ([Components.md](../Components.md#the-compiler)), and the assembler must not link the
runtime to get it.

## Decision

Sixteen projects, each a flat directory with one namespace inside `Neuron` (AGENTS.md R9): at the
top level, inside `Tools/` for a development tool
([ADR-011](ADR-011-development-tools-live-in-tools.md)), or inside `Tests/` for a test suite.

| Project | Kind | Namespace | Holds | May depend on |
|---|---|---|---|---|
| `CoreLibrary` | static library | `Neuron::CoreLibrary` | Routines that know no layer: byte readers and writers, checked arithmetic, little-endian encodings, and the one assertion about the machine | — |
| `Crypto` | static library | `Neuron::Crypto` | Cryptography (AGENTS.md R15). First: BLAKE2b | `CoreLibrary` |
| `PCode` | static library | `Neuron::PCode` | What P-code *is*, as data: the instructions and their numbers, the component file's layout, the interface encoding's constants and the one reader of an interface's description, the outcomes and NeuronCore's own details | `CoreLibrary` |
| `Runtime` | static library | `Neuron::Runtime` | The trusted core: the reader of a component file, the verifier, the interpreter, and calls across an interface within one instance | `PCode`, `Crypto`, `CoreLibrary` |
| `ComponentWriter` | static library | `Neuron::ComponentWriter` | The one writer of a component: parts in, bytes out ([ADR-010](ADR-010-one-writer-of-a-component.md)). In `Tools/` | `PCode`, `Crypto`, `CoreLibrary` |
| `Assembler` | static library | `Neuron::Assembler` | The assembler's core: `.pasm` text to a component's bytes, and back. In `Tools/` | `ComponentWriter`, `PCode`, `Crypto`, `CoreLibrary` |
| `Pasm` | executable | `Neuron::Pasm` | The assembler's front: reads and writes files, and nothing else. In `Tools/` | `Assembler`, `ComponentWriter`, `PCode`, `Crypto`, `CoreLibrary` |
| `NccCore` | static library | `Neuron::NccCore` | ncc's core: C sources in memory to a component's bytes ([ADR-012](ADR-012-ncc-stage-one.md)). In `Tools/` | `ComponentWriter`, `PCode`, `Crypto`, `CoreLibrary` |
| `Ncc` | executable | `Neuron::Ncc` | ncc's front, the `ncc` command: reads and writes files, and nothing else. In `Tools/` | `NccCore`, `ComponentWriter`, `PCode`, `Crypto`, `CoreLibrary` |
| `CoreLibraryTests`, `CryptoTests`, `PCodeTests`, `RuntimeTests`, `ComponentWriterTests`, `AssemblerTests`, `NccCoreTests` | unit-test DLL | `Neuron::<Project>Tests` | One suite per library, each in `Tests/` | The library it tests, and what that library may depend on; `NccCoreTests` also `Runtime` |

- **`PCode` is the one source of P-code's numbers for native code.** The interpreter, the verifier
  and the assembler include it. Because they share it, it proves nothing about the numbers
  themselves: `PCodeTests` holds every instruction's number, written out again from the design's
  tables, and `RuntimeTests` holds one small whole component written out as bytes
  ([Components.md](../Components.md#the-compiler)), because reading a whole component is the
  runtime's job.
- **The reader of an interface's description lives in `PCode`**, because the verifier and the
  assembler both need it and the encoding has to have one reader. `PCode` may not depend on
  `Crypto`, so what needs a hash — that the interfaces a component lists are all different, and
  that a named one is the one its hash says — is the verifier's to check, in `Runtime`.
- **`Assembler` does not depend on `Runtime`**, and `Runtime` does not depend on `Assembler`. A
  test that assembles a component and then verifies or runs it lives in `RuntimeTests`, which is
  therefore allowed `Assembler` as well, and `ComponentWriter` for the same reason
  ([ADR-010](ADR-010-one-writer-of-a-component.md)). These are test-project edges and not library
  ones.
- **`Pasm`, like every tool's front that came after it, may use the part of the standard library
  that reaches the platform** (AGENTS.md R13), as the test suites may, and nothing else here does.
  `Pasm` has no suite of its own: what it does beyond calling `Assembler` is reading and writing a
  file.
- **`Build/CheckProjectFiles.py` holds this table** as its project registry and its allowed
  dependencies, and fails the build when an include or a project reference steps outside it.

## What this forecloses

- **A header for apps can't include `PCode`.** That header is C, and `PCode` is C++. So the outcomes
  and details are written a second time, in `Apps/Nc/Nc.h`. `NccCoreTests` reads both headers
  and fails when a number is changed, added or left out on one side only.
- **The runtime as a service is a later project** ([ADR-058](ADR-058-the-instance-program.md),
  [ADR-060](ADR-060-the-runtime-service.md)), not this one. `Runtime` is the core that touches no
  platform; the process that hosts it, confined, comes with the port and gets its own name.
- **Adding a project is an edit in four places**: its directory, `NeuronCore.slnx`,
  `.clang-tidy`'s `HeaderFilterRegex`, and the checker's registry. The checker compares the last
  three.
