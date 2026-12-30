# AGENTS.md — Engineering Rules

Operating instructions for every agent (and human) writing code in this repository. **Read this before generating a single line.**

This repository is **NeuronCore**, a greenfield computing layer written in C++23, and a hobby project with one developer. It is internet-native, and it is not an operating system: a runtime, an object store and an identity broker run as ordinary, confined processes on the operating system a machine already has — the **platform** — above one narrow interface that is implemented once per platform. **For now it runs on Windows only**, and it is built with MSVC through MSBuild, from a Visual Studio solution. Apps are P-code: C compiled by a compiler that is written here. This file is about **how code is written here** — naming, layout, build settings and the standing rules of the codebase. What the system *is* belongs in [`Design/Vision.md`](Design/Vision.md) and the design documents that follow it.

**The tree is young.** It holds the tools, the services and their tests ([§2](#2-repository-shape)); how much of the design they carry out is in [`Design/Status.md`](Design/Status.md). Nothing below is a target to migrate towards; it describes the code as it must be written from the first line. There is no legacy here and nothing is grandfathered, so a whole-tree run of any checker comes back clean, by conformance.

**Where these rules come from.** The naming, formatting and build rules are those of two sibling C++ repositories: `Nomad-Commander`, which is greenfield like this one and is the closer model, and `Outpost.Warzone`, where the formatter and linter settings were measured against roughly 223,000 lines. Engine code is meant to read the same in all three. Those trees are Windows games. **None of their design, decisions or plan came across.** A decision taken there binds nothing here.

**What is authoritative, in order:**

1. **This file** — conformance: naming, style, build settings, and how to work here.
2. **`Design/ADR/`** — engineering decisions taken while building, one file per decision (§6). Numbering starts at `ADR-001` in this repository and does not continue another's.
3. **The surrounding code** — for anything neither of the above covers, match the file you are editing.

**`Design/` sits alongside rather than above.** It says what is built, and this file says how. `Design/Vision.md` is the owner's statement of the target. Design documents for each topic follow it, and its list of open topics is not a list of decisions. A task that needs a design answer the vision does not give asks the owner, and gets the answer written down before the code is.

If a rule here conflicts with a habit from another codebase, this file wins. If you think a rule is wrong or your task cannot be done without deviating, **say so in your report — never deviate silently.**

**Two languages are written here, and this file says which rule is for which.** NeuronCore itself — the port, the services, the runtime, the compiler, the assembler and their tests — is **C++23**. That is what "native code" means below, and §1 to §5 are about it unless they say otherwise. An **app** is **C**, compiled to P-code by the compiler in this tree, and what NeuronCore offers an app is a set of C headers. The rules for that C are in [§1](#c-for-apps).

---

## 1. Naming convention (normative — no exceptions)

| Kind | Convention | Example |
|---|---|---|
| Type (class, struct, enum, concept, alias) | `PascalCase` | `CapTable`, `ChannelEndpoint` |
| Function, method | `PascalCase` | `Derive()`, `VerifyComponent()` |
| Member variable | `m_camelCase` | `m_slotCount` |
| Static member (mutable) | `sm_camelCase` | `sm_openCount` |
| Global | `g_camelCase` | `g_tickCount` |
| Parameter | `_camelCase` | `_sourceSlot`, `_outSlot` |
| Local | `camelCase` | `slotIndex` |
| Compile-time constant | `UPPER_CASE` | `CAP_TABLE_SLOT_COUNT` |
| Enumerator | `PascalCase` | `Revoked`, `RightsExceeded` |
| Macro | `UPPER_CASE` | `NEURON_ASSERT` |
| Namespace | `PascalCase` | `Neuron`, `Neuron::Broker` |
| Template parameter | `PascalCase` | `T`, `Fn`, `BlockBytes` |
| Directory | `PascalCase` | `Broker`, `Platform/Windows` |
| File | `PascalCase.cpp` / `.h`, named for its primary type | `CapTable.cpp` |

**Note the split that catches people out: a `constexpr` is `UPPER_CASE`, an enumerator is `PascalCase`.** They are both compile-time and they are spelled differently on purpose. An enumerator is a *value of a type* and reads as one at the use site (`CapFault::Revoked`). A constant is a number with a name and is meant to look like one. [`.clang-tidy`](.clang-tidy) enforces the casing and is the single source of truth for the option values. This document states the rules in prose and does not repeat the settings, so there is nothing to drift.

### The rules behind the table

**R1 — The leading underscore on parameters is deliberate.** It is legal C++: the reserved forms are `_Uppercase`, anything containing `__`, and `_lowercase` **at global scope**. A parameter is never at global scope, so `_table` is safe. Never introduce a reserved form: no `_Impl`, no `__helper`, and no file-scope `_cache` (use `g_cache` in an anonymous namespace).

**R2 — A type name carries no prefix or affix, and that includes abstract ones.** An interface is `Transport`, not `ITransport`. A base class is not `BaseTransport` or `AbstractTransport`. This bans `CFoo`, `SFoo`, `EFoo`, `IFoo`, `TFoo`, `FooBase`, `FooAbstract`, `FooImpl` and the `_t` suffix. Name the concept and let the concrete types say what they are:

```
Transport             ← the concept
├── UdpTransport      ← a socket-backed one
└── LoopbackTransport ← in-process, for tests
```

That tree is an illustration of the rule, not a description of anything. A base class for one derived class is ceremony: name the concept, and add the layer when a second thing needs it. The platform contract is the one interface that exists before its second implementation does, because the design says a second port is coming ([`Design/Platform.md`](Design/Platform.md#the-platform-contract)).

clang-tidy can require an *absent* prefix but cannot see a *present* suffix, so the repository checker carries that half (§6).

**R3 — Compile-time constants are `UPPER_CASE`.** `constexpr`, `inline constexpr` and `static constexpr` members: `CAP_TABLE_SLOT_COUNT`, `NET_MTU_BYTES`. A constant is never a macro (R10). `sm_` is for *mutable* statics, which are rare and document which threads may touch them and under what lock.

**R4 — Acronyms are capitalized as words**: `IpcEndpoint`, `UdpSocket`, `CrdtCounter`, `Udp`. Never `IPCEndpoint`. Identifiers defined by something outside keep its spelling and are never renamed to fit: the Windows SDK (`CreateFileW`, `HANDLE`, `SOCK_DGRAM`, `HRESULT`), MSBuild (`x64`, `pch.h`), and the names the C standard gives the routines an app's library provides. Keeping a specification's spelling is what lets a definition be checked against the document line by line. The platform's names stay inside its port (R12).

**R5 — An enumeration is an `enum class`, and one that crosses a boundary states its type.** Any enum that crosses a boundary — the platform contract, IPC, the wire, the disk, a P-code encoding — states its underlying type (`enum class CapFault : std::uint32_t`), so its size does not depend on what its enumerators happen to fit in. Template parameters are PascalCase: `T`, `Fn`, `Ts...`.

**R6 — Units belong in names; types do not.** `sizeBytes`, `pageCount`, `deadlineNanoseconds`, `latencyMicroseconds`, `costMicrocents` and `energyMicrojoules` are encouraged. Bytes against pages, and nanoseconds against ticks, are the oldest bug classes in systems code. The placement scheduler adds latency, cost and energy to that list, and the compiler catches none of them for you. Where a mix-up is a security defect rather than an arithmetic one — an offset into an instance's memory against a pointer of our own, a value that was verified against one that was not — prefer a distinct type over a naming convention, and let the name still say which it is. Never encode the type itself: no `iCount`, `pSlot` or `szName`.

**R7 — A file is named for its primary type**, in PascalCase. The extensions are:

- `.cpp` and `.h` for C++. Template implementations live in the header.
- `.c` and `.h` for an app's C ([C for apps](#c-for-apps)).
- `.pasm` for P-code in its text form ([`Design/Components.md`](Design/Components.md#the-text-form)).
- `.py` for scripts under `Build/`.
- `.slnx`, `.vcxproj`, `.vcxproj.filters` and `.props` for the build.

`.hpp`, `.cc`, `.cxx`, `.inl`, `.asm` and `.S` are not used. The exceptions are the names MSBuild and the Visual Studio wizards expect: `pch.h` and `pch.cpp`.

Adding, removing or moving a file means editing the owning `.vcxproj` **and** its `.filters` (§6).

**R8 — `m_` marks encapsulated state, not every field.** A `class` with invariants prefixes its private members `m_`. A public aggregate — a config struct, a wire record, a record on disk — uses plain `camelCase` fields so that brace initialization reads naturally. Mutable state with static storage is spelled `g_` at namespace scope and `sm_` in a class, is rare, and documents which threads may touch it and under what lock. A service keeps none at all ([`Design/Platform.md`](Design/Platform.md#the-platform-contract)).

**R9 — One namespace per project, and a port does not know the services.** Everything native is in `namespace Neuron`, and each project has one namespace of its own inside it, named for the project: `Neuron::Broker`, `Neuron::Runtime`. A test suite uses `Neuron::<Project>Tests`. A port knows memory, processes, clocks, randomness, sockets, storage, keys, channels, a display surface and a console, and nothing above them. If a type in a port has to know "object", "identity", "component", "agent" or "workspace" by name to do its job, it is in the wrong layer. Services do not name each other's internals either: they talk over IPC through published interfaces (§2).

**No `using namespace` at file scope in a header.** It leaks into every translation unit that includes it. In a `.cpp` it is allowed for the unit-test framework and nothing else; otherwise qualify the name or write a local alias.

**R10 — Macros are a last resort.** A function-like macro where an `inline` function or a template would do is a defect, and so is a constant macro where `constexpr` would do. The legitimate uses are:

- preprocessor conditionals;
- capturing the file and line for assertions, where `std::source_location` does not serve;
- the markers in the headers offered to an app, which is C ([C for apps](#c-for-apps)).

A macro that evaluates an argument more than once says so in its name, or does not exist. A header defines no object with external linkage that is not `inline`, so that no header creates storage twice.

**R11 — One spelling per family, and it is the SDK's.** `color`, `initialize`, `serialize`, `normalize`, `synchronize`, `behavior`, `neighbor`, `center`, `gray`, `canceled`, `license`. Neither spelling is wrong English. The defect is a tree where readers have to know which half they are in and a grep for one spelling finds half the uses. The C++ standard's *undefined behavior* and the Windows SDK's `Initialize` settle which half wins. Prose is not checked: a design document may spell `flavour` and `harbour`, but an identifier spells `flavor` and `harbor`.

### Worked example — this is the target style

This example illustrates the naming rules. It is not a design: how a capability is held and checked is in [`Design/Identity.md`](Design/Identity.md#capabilities).

```cpp
// Broker/CapTable.h
#pragma once

#include <array>
#include <cstdint>

namespace Neuron::Broker
{

// R3: constant → UPPER_CASE. R6: the unit is in the name.
inline constexpr std::uint32_t CAP_TABLE_SLOT_COUNT = 4096;

// R5: an enum class that crosses a boundary states its type.
// Enumerators are PascalCase, unlike the constant above.
enum class CapFault : std::uint32_t
{
  None,
  NoSuchSlot,
  RightsExceeded,
  Revoked
};

/// One entry in a capability table: which object, and what the holder may do to it.
/// R8: a public aggregate, so plain fields.
struct CapSlot
{
  std::uint64_t objectId;
  std::uint32_t rightsMask;
  std::uint32_t badge;
};

/// R2: no prefix on the type. R8: a class with invariants, so private state carries m_.
class CapTable
{
public:
  // R1: _ on parameters. R19: the authority being exercised arrives as an argument.
  [[nodiscard]] CapFault Derive(std::uint32_t _sourceSlot, std::uint32_t _rightsMask, std::uint32_t& _outSlot) noexcept;

  [[nodiscard]] CapFault Revoke(std::uint32_t _slot) noexcept;

  [[nodiscard]] std::uint32_t UsedSlotCount() const noexcept;

private:
  std::array<CapSlot, CAP_TABLE_SLOT_COUNT> m_slots{};
  std::uint32_t m_usedSlotCount = 0;
};

} // namespace Neuron::Broker
```

### C for apps

An app is C, and so is every header NeuronCore offers one ([`Design/Components.md`](Design/Components.md#writing-an-interface)). It is C23 as the compiler in this tree accepts it. C has no namespaces, no classes and no scoped enumerations, so four rows of the table read differently there, and everything else in §1 holds as written.

| Where C++ has | C has | Example |
|---|---|---|
| A namespace | A **module word**: a short PascalCase word that begins every external name a module declares. What NeuronCore offers apps has the module word `Nc` | `NcResult`, `NcConsoleWrite()` |
| A constant or macro in a namespace | `UPPER_CASE`, module word first | `NC_DETAIL_FIRST` |
| `enum class` | An `enum` with its type stated where it crosses an interface, whose enumerators begin with the type's name | `NcOutcomeTimedOut` |
| A class with private members | An opaque type: declared in the header, defined in the `.c` file, reached only through functions. Fields carry no prefix | `typedef struct NcJournal NcJournal;` |

A tag and its typedef are one name (`typedef struct NcResult NcResult;`), every struct, union and enum is used through its typedef, and a variable with static storage is `g_camelCase`.

### Enforcement

| Rule | Enforced by |
|---|---|
| The naming table's casing and prefixes, R1, R3, R5's template parameters, R8 | [`.clang-tidy`](.clang-tidy), gated in CI over the whole tree |
| R2 affixes and `_t`, R7 file names and project registration, R11 spellings, §2 directory shape and include spelling, §3 the settings every project must carry, R28's one way to a hash, the shape of `Apps/` and `Fuzz/` | `Build/CheckProjectFiles.py`, gated in CI |
| R4, R5's `enum class`, R6, R9, R10, and all of [C for apps](#c-for-apps) | Review. Check your own diff against the table before handing it back. |

**Both checkers gate in CI** (§6). A rule nobody can run is a rule that rots, so a rule that moves into either checker's row gets its check in the same change, and `python Build\CheckProjectFiles.py --list-rules` says what the second one covers.

---

## 2. Repository shape

These are the standing constraints any layout has to satisfy. They follow from the architecture in `Design/Vision.md`. The projects that exist so far are the P-code runtime's core, the writer of a component, the assembler and the compiler, ncc, with what they need, and the fuzz targets ([ADR-001](Design/ADR/ADR-001-the-first-projects.md), [ADR-010](Design/ADR/ADR-010-one-writer-of-a-component.md), [ADR-012](Design/ADR/ADR-012-ncc-stage-one.md), [ADR-022](Design/ADR/ADR-022-fuzzing-the-component-reader.md)), the platform contract with the first rows of its Windows port ([ADR-025](Design/ADR/ADR-025-the-platform-contract.md)), and the first app, which ncc builds ([ADR-027](Design/ADR/ADR-027-building-an-app.md)), and the services with the libraries under them ([ADR-042](Design/ADR/ADR-042-the-libraries-under-the-services.md), [ADR-064](Design/ADR/ADR-064-the-placement-stub.md)), and the rules for authority and commitment with their harness ([ADR-032](Design/ADR/ADR-032-the-rules-for-authority-and-commitment.md)), and a simulated platform to test services on ([ADR-045](Design/ADR/ADR-045-a-simulated-platform.md)), and the library that draws what a view hands over ([ADR-120](Design/ADR/ADR-120-what-a-view-hands-over-to-be-drawn.md)).

```
CoreLibrary             ← routines that know no layer
├── Crypto              ← references CoreLibrary
│   └── Rules           ← references Crypto, CoreLibrary: the rules for authority and commitment (ADR-032)
├── Drawing             ← references CoreLibrary: a view's list of what to draw, as pixels and in words (ADR-120, ADR-121)
├── PCode               ← references CoreLibrary: what P-code is, as data
│   └── Runtime         ← references PCode, Crypto, CoreLibrary: verifier, interpreter

Platform                ← the platform contract: headers that name no platform (ADR-025), and what a process runs (ADR-045)
└── Windows/            ← the port for Windows: the one place a Windows SDK header is included

Encoding                ← references PCode, Crypto, CoreLibrary: the canonical encodings (ADR-042, ADR-043), and the calls
│                         between the services (ADR-111)
├── Merge               ← references Encoding, PCode, Crypto, CoreLibrary: the merge types
│   └── WorkspaceCore   ← and Merge: the workspace, tasks and names as merge objects (ADR-087)
│       └── Views       ← and Drawing, Platform's headers: what NeuronCore itself shows and asks, as lists to draw (ADR-107)
├── Session             ← references Encoding, PCode, Crypto, CoreLibrary: the session's state machine, the broker's
└── Sync                ← references Encoding, PCode, Crypto, CoreLibrary: what each side lacks, the object store's
AppPackage              ← references Encoding, Platform, PCode, Crypto, CoreLibrary: an app as one file and as the chunks of a
                          version, and how it comes through the door (ADR-142)
Ipc                     ← references Platform, PCode, CoreLibrary: the IPC between the processes (ADR-044)

<Program>Core           ← a service's library, with a thin executable <Program> beside it. Each may use Ipc, Encoding,
│                         Platform, PCode, Crypto, CoreLibrary, and the executable also its own library
├── LauncherCore, GateCore, PlacementCore
├── ScreenCore          ← and Drawing: the window, and all that is drawn in it (ADR-106)
├── SecurityKeyCore     ← nothing more: the one process that asks a security key, which no AppContainer holds (ADR-146)
├── BrokerCore          ← and Session, Rules, Sync
├── ObjectStoreCore     ← and Sync, Rules
├── RuntimeServiceCore  ← and AppPackage, Merge, Rules, Views, WorkspaceCore, Drawing. Never Runtime: it takes no component
│                         apart (ADR-142)
├── IntakeCore          ← and AppPackage, Runtime: the program that reads one stranger's package (ADR-142)
└── InstanceCore        ← and Runtime: the program each instance runs in

HandIn                  ← references AppPackage and what it needs: a program outside every installation, which hands one
                          package in through the door that a person opened (ADR-142)

Tools/                  ← development tools and what only they and the tests use, which never ship
├── SimulatedPlatform   ← references Platform, CoreLibrary: the platform contract simulated in one process (ADR-045)
├── FixtureCore         ← references RuntimeServiceCore and what it needs: test fixtures' core, which publishes an app
│   ├── Fixture         ← its front, an executable
│   └── StandIn         ← a test program that takes the runtime's place in the two-machine test (Design/Demonstrator.md)
├── PackCore            ← references RuntimeServiceCore, Runtime and what they need: components in, an app's package out
│   └── Pack            ← its front, an executable (ADR-142)
├── ComponentWriter     ← references PCode, Crypto, CoreLibrary: parts in, a component's bytes out
│   ├── Assembler       ← references ComponentWriter, PCode, Crypto, CoreLibrary: the assembler's core
│   │   └── Pasm        ← the assembler's front, an executable
│   └── NccCore         ← references ComponentWriter, PCode, Crypto, CoreLibrary: ncc's core, C to a component
│       └── Ncc         ← ncc's front, an executable: the ncc command

Tests/
├── CoreLibraryTests, CryptoTests, PCodeTests, RuntimeTests, PlatformTests, ComponentWriterTests, AssemblerTests,
│   NccCoreTests and one <Library>Tests for every library above
│                       ← one suite per library; RuntimeTests and InstanceCoreTests may also use Assembler and ComponentWriter,
│                         NccCoreTests Runtime, which runs what it compiles, PlatformTests the real port, the suites of
│                         Ipc, Session, Sync and the services SimulatedPlatform, and IpcTests and
│                         LauncherCoreTests the real port too; SimulatedPlatformTests includes the headers of
│                         PlatformTests that both ports are held to; FixtureCoreTests what reads a fixture, which is Rules,
│                         ObjectStoreCore, SimulatedPlatform and Assembler (ADR-066);
│                         WorkspaceCoreTests ObjectStoreCore, SimulatedPlatform and the header of
│                         ObjectStoreCoreTests with stores that sync (ADR-087); PlacementCoreTests WorkspaceCore
│                         and Merge (ADR-095); ViewsTests ScreenCore, which has the letters the views guess the
│                         width of (ADR-107)
├── SystemTests         ← references every service's library, the tools' FixtureCore, PackCore, SimulatedPlatform and NccCore, and
│                         what they need: two whole installations, simulated and real (ADR-070)
├── PortProbe           ← references Platform: a program PlatformTests starts confined, to prove confinement (ADR-025)
└── LauncherProbe       ← references Ipc and what it needs: a stand-in for every service, which LauncherCoreTests runs in
                          a simulation and starts as an installation of real processes (ADR-056)

Fuzz/
├── CallValuesFuzz      ← references Runtime, PCode, Crypto, CoreLibrary: on a call's values, both ways (ADR-022)
├── ComponentFuzz       ← references Runtime, PCode, Crypto, CoreLibrary: libFuzzer on the component reader (ADR-022)
├── DescriptionFuzz     ← references ComponentWriter, PCode, Crypto, CoreLibrary: on the description reader, and back
├── InstanceFuzz        ← references Runtime, PCode, Crypto, CoreLibrary: on a running instance, run in two ways (ADR-022)
├── StoreFuzz           ← references Platform: on the reader of a byte store's file (ADR-035)
├── GateFuzz            ← references GateCore and what it references: on what the network gate does with a datagram (ADR-051)
├── IpcFuzz             ← references Ipc, Platform, PCode, CoreLibrary: on one end of the IPC (ADR-044)
├── NamesFuzz           ← references ComponentWriter, PCode, Crypto, CoreLibrary: on the reader of names and source
│                         lines, and back (ADR-098)
├── PrinterFuzz         ← references Assembler, Runtime and what they need: on the printer of P-code, and back (ADR-005)
├── EncodingFuzz        ← references Encoding, PCode, Crypto, CoreLibrary: on every reader of a canonical encoding (ADR-043)
├── RuntimeRecordsFuzz  ← references RuntimeServiceCore, Encoding, PCode, Crypto, CoreLibrary: on the readers of what the
│                         runtime's service has the store keep (ADR-060)
├── ServiceCallsFuzz    ← references Encoding, PCode, Crypto, CoreLibrary: on every reader of a call between the services
│                         (ADR-111)
├── MergeFuzz           ← references Merge, Encoding, PCode, Crypto, CoreLibrary: on the reader of a change's content (ADR-053)
├── SyncFuzz            ← references Sync, Encoding, PCode, Crypto, CoreLibrary: on the readers of what object stores say
│                         to each other (ADR-062)
├── PackageFuzz         ← references IntakeCore, RuntimeServiceCore and what they need: on a stranger's package (ADR-142)
├── DrawingFuzz         ← references Drawing, CoreLibrary: on a list of what to draw, read, drawn and traced (ADR-120)
└── FontFuzz            ← references Drawing, CoreLibrary: on the reader of a font's file (ADR-132)

Fonts/                  ← the fonts NeuronCore ships, as their makers made them, with the license; no project (ADR-132)
Apps/                   ← an app's C, compiled by ncc and never by MSVC
├── Nc                  ← the C headers NeuronCore offers an app; no project
├── Libc                ← the C library an app links, as C; no project
├── CompilerTests       ← the compiler tests' programs, built by ncc and by the reference compiler (ADR-015); no project
├── Hello               ← the first app: references Ncc, which the solution runs on it, x64 only (ADR-027)
├── Tally               ← the demonstrator's merge object (ADR-069); references Ncc, as every app does
├── Ledger              ← the demonstrator's central object
├── Caller              ← the demonstrator's caller
└── Board               ← the tally's view, which a person opens (ADR-107)
```

`Runtime` never meets `Assembler`, `ComponentWriter` or `NccCore`: what writes a component and what judges one share `PCode` and nothing else ([ADR-010](Design/ADR/ADR-010-one-writer-of-a-component.md)). `Pasm`, `Ncc`, `Fixture`, `Pack` and `HandIn` are the only projects here that may read or write a file. `Build/CheckProjectFiles.py` holds this graph and fails the build on an edge outside it.

**There are three layers, and a library below them all.**

- **The port** is the only code that touches the platform. It implements the platform contract ([`Design/Platform.md`](Design/Platform.md#the-platform-contract)): memory, processes, clocks, randomness, UDP, storage, hardware keys, IPC channels, a display surface and a console (R12). There is one port today, for Windows.
- **Services** are NeuronCore's own processes: the runtime, the object store, the identity broker — which also carries the session with other machines, through a **network gate** that holds the sockets in a process of its own and no key — and the **placement scheduler**, which decides whether work runs on the device, at the edge or in the cloud. The platform's scheduler of threads is a different thing. Neither is ever just "the scheduler", in a name or in prose. What each process holds and checks is one table in [`Design/Platform.md`](Design/Platform.md#what-neuroncore-is-on-a-machine).
- **Apps** are signed components of P-code and nothing else ([`Design/Components.md`](Design/Components.md)). No app is native code.
- **The library** below them holds routines that know no layer: encodings, hashing, cryptography. It is linked into a port and into services alike.
- **The compiler** turns an app's C into P-code, and **the assembler** turns P-code's text form into a component. Each is a program in this tree like any other, written in C++ and built with MSVC, and neither ships.

**The edges run one way, and a layer never reaches sideways.** Apps reach services through interfaces, which are C headers ([`Design/Components.md`](Design/Components.md#interfaces)), and services reach the platform through the platform contract. A service never links another service's code: services talk over IPC. Nothing outside a port includes a platform's header or calls a platform's function. The platform contract is a set of headers of its own with no platform type in them, and it is the one thing both sides include. An edge that only exists "for now" is still an edge, and it is the one that will be impossible to remove later.

**One solution, one project per component.** `NeuronCore.slnx` at the repository root is the solution, and its platforms are `x64` and `ARM64` ([ADR-016](Design/ADR/ADR-016-arm64-is-built-not-run.md), [ADR-139](Design/ADR/ADR-139-arm64-is-built-and-run.md)). A library is a static-library project, a service, a tool or a fuzz target is an executable project, a test suite is a native unit-test project, and an app is a Utility project in which MSVC compiles nothing. Each project is a directory that holds its own `.vcxproj` and `.vcxproj.filters`: at the top level, inside `Tools/` if it is a development tool, inside `Tests/` if it is a test suite, inside `Fuzz/` if it is a fuzz target, or inside `Apps/` if it is an app.

**Project directories are flat, with one sanctioned subdirectory.** C++ source — headers and `.cpp` files alike — lives directly in its project's folder. **There is no `src/`, no `include/`**, and no other split of a project by file kind. This is not taste: `.clang-tidy`'s `HeaderFilterRegex` matches headers at exactly the depths described here, so **a header anywhere else is silently unchecked**, with no findings, no warning, and nobody noticing for months. The exception is platform-specific code:

- **`<Project>/<Platform>/`** holds the code for one platform: `Windows/` today. Only the project that implements the platform contract has such a directory, and only the files in it include the platform's headers. Platform-neutral code never includes a header from inside one. It calls the port through the platform contract's headers. That is what keeps the next platform a port rather than a rewrite.
- **`Tools/<Project>/`** is the directory of a development tool's project, flat like the rest: the writer of a component, the assembler with its front, and the compiler, ncc, with its front. `Tools/` is a grouping and not a project: it holds one directory per project and nothing else, and no such project sits at the top level. What a NeuronCore installation is made of — the library, a port, a service — stays at the top level, so the two are told apart by where they are ([ADR-011](Design/ADR/ADR-011-development-tools-live-in-tools.md)). A tool's test suite is in `Tests/` like any other.
- **`Tests/<Project>Tests/`** is the directory of a test suite, flat like the rest. `Tests/` is a grouping and not a project: it holds one directory per suite and nothing else, so no file sits directly in it, and no suite sits at the top level (owner decision, 2026-12-19). The one other kind of directory there is a **test program**, an executable a suite starts as a process of its own: `Tests/PortProbe`, which `PlatformTests` starts confined and which reports what it could reach ([ADR-025](Design/ADR/ADR-025-the-platform-contract.md)), and `Tests/LauncherProbe`, of which `LauncherCoreTests` starts a whole installation ([ADR-056](Design/ADR/ADR-056-what-the-launcher-starts-and-grants.md)). A test program is listed in `Build/CheckProjectFiles.py`, is never shipped, and has no `Asan` or `Fuzz` build.
- **`Fuzz/<Name>Fuzz/`** is the directory of a fuzz target, flat like the rest: a console application whose one source file is libFuzzer's entry, and which references the libraries it exercises. `Fuzz/` is a grouping like `Tests/`, holding one directory per target and nothing else ([ADR-022](Design/ADR/ADR-022-fuzzing-the-component-reader.md)).
- **`Apps/<Name>/`** is a directory of an app's C, flat like the rest: `.c` and `.h` files, PascalCase, with the C standard's own header names kept in `Apps/Libc`. ncc compiles it and MSVC never does. `Nc`, `Libc` and `CompilerTests` belong to no project. Every other directory is an app, which also holds its own `.vcxproj` and `.filters`: a Utility project that references Ncc and runs it ([ADR-027](Design/ADR/ADR-027-building-an-app.md)). `Apps/` is a grouping like `Tests/`, holding directories and nothing else, and `Build/CheckProjectFiles.py` holds its shape ([ADR-012](Design/ADR/ADR-012-ncc-stage-one.md)).

**Includes are spelled from the repository root.** Write `#include "Broker/CapTable.h"`, even from inside `Broker/`. The repository root, as `$(SolutionDir)`, is the only include directory a project adds for project headers. That makes every edge in the tree greppable: a `#include` of a platform's header outside a port, or of one service's header in another, is a layering violation you can see in the diff. A test suite's own header is spelled from the root like any other, `#include "Tests/PCodeTests/DescriptionBytes.h"`, and so is a development tool's: `#include "Tools/Assembler/Assembler.h"`. The one exception is `#include "pch.h"`, which is each project's own and comes first in every `.cpp`, as MSVC requires.

**Keep the project files honest.** A file that compiles locally but is missing from its project fails only in CI — or worse, links a stale object nobody notices. What links into what is the project references in the `.vcxproj` files and nowhere else. A project that is missing from `.clang-tidy`'s `HeaderFilterRegex` is a project whose headers are unchecked, and `Build/CheckProjectFiles.py` compares the two.

**There is no vendored code, no package manager and no submodule.** No NuGet, no vcpkg, no `packages.config`. See R14.

**Build output is never committed.** Everything a build writes lands in `<Platform>\<Configuration>\` at the repository root — `x64\Debug\`, `ARM64\Release\` — with intermediates in each project's own `<Platform>\` folder. `.vs/`, `*.user`, editor state and run logs are not committed either.

**`Design/`** holds `Vision.md`, the design documents that follow it, `Status.md`, which says how much of them is built, `Manual.md`, for whoever runs NeuronCore, with its steps in `Demonstrator.md`, and `ADR/`. A change that lets a person do something new, or changes how, updates the manual. `README.md` at the root only leads to these.

---

## 3. Build and verify

**Windows is the only platform for now, and x64 and ARM64 are its processors** ([ADR-016](Design/ADR/ADR-016-arm64-is-built-not-run.md), [ADR-139](Design/ADR/ADR-139-arm64-is-built-and-run.md)). Every project builds for both, and CI runs both. CI runs fewer suites on ARM64, no `Asan` or `Fuzz`, and not the step tests behind the constant-time results, so claim for ARM64 only what ran there. There are no Win32, x86, ARM or ARM64EC configurations in any `.vcxproj` or in the `.slnx`; do not add them. Code outside a port still does not know which platform it is on, because the design expects a second port ([`Design/Platform.md`](Design/Platform.md#deferred)): it assumes a 64-bit, little-endian machine and asserts that with `static_assert` in exactly one place, and it does not assume a 4 KiB page or that `long` is 32 bits. Use the fixed-width types.

**NeuronCore is built with MSVC, through MSBuild, and opens in Visual Studio.** Visual Studio 2026, toolset `v145`, MSVC Build Tools 14.52 or later, and the Windows SDK. There is no CMake, no second compiler and no build script: the solution is the build. A developer opens `NeuronCore.slnx`, builds, debugs and runs the tests from the IDE, and CI runs the same solution through `msbuild`. clang-format and clang-tidy are checkers and build nothing (§6).

**Apps are built with the compiler in this tree.** The solution builds the compiler first, and then builds every app with it. MSVC never produces what an app ships as. Each app is a Utility project of its own that runs the `Ncc.exe` the build made and writes `<Platform>\<Configuration>\<Name>.component`, in Debug and Release on x64 alone, because the ARM64 ncc can't run where the solution is built ([ADR-027](Design/ADR/ADR-027-building-an-app.md)).

**The compiler settings are the settings.** Every project carries these, identically in both configurations, stated in the `.vcxproj` rather than inherited from an MSBuild default:

- `/std:c++23` (`LanguageStandard` is `stdcpp23`), not `/std:c++latest`
- `/permissive-` (`ConformanceMode`)
- `/W4` with `/WX` (`WarningLevel` is `Level4`, `TreatWarningAsError`)
- `/sdl` (`SDLCheck`)
- `/fp:precise`, and no `/arch` switch (R17)
- `CharacterSet` is `Unicode`
- a precompiled header, `pch.h`

If a build error tempts you to change the toolset, lower the language standard, turn off `/permissive-` or silence a warning, **stop and report instead.**

**Debug and Release are aligned by rule, not by luck.** Every setting that is not *about* optimization reads identically in both. The two differ in exactly four things: `Optimization`, `_DEBUG` against `NDEBUG`, `FunctionLevelLinking` with `IntrinsicFunctions`, and the linker's folding and LTCG switches. The `.vcxproj` text spells those four through a few more MSBuild properties — `UseDebugLibraries`, `RuntimeLibrary` as the debug or release CRT, `LinkIncremental`, `WholeProgramOptimization`, `EnableCOMDATFolding`, `OptimizeReferences` — and that list, as a named constant in the checker, is the whole of what may differ. Both have debug information. `Build/CheckProjectFiles.py` fails the build when anything else drifts apart, and adding a configuration is a decision (an ADR). **One library is the exception: `Crypto` is built optimized in Debug as well** ([ADR-141](Design/ADR/ADR-141-crypto-is-optimized-in-debug-and-asan.md), not yet reviewed by the owner), because the suites spend most of their time in its arithmetic. Its Debug sets `Optimization` to `MaxSpeed` and, as MSVC asks beside that, has no `/RTC` and no Edit and Continue; it keeps `_DEBUG` and the debug runtime. No other project may do the same without an ADR, and the checker names the one that does. **A configuration on ARM64 is the same configuration on x64**, setting for setting, and the checker compares the two as well.

That check matters more than it looks, because **CI builds Release for `Crypto` and `CryptoTests` alone** (§6). For everything else, Release is compiled by whoever needs it, and a Release that quietly lost an include directory or sat on an older language standard would not be discovered until then. The static check stands in for that. It does not stand in for *running* Release: undefined behavior that only the optimizer exposes is the commonest Release-only bug there is, and MSVC has no sanitizer that finds it. If you change something that could plausibly break only under optimization — the interpreter, an encoding, arithmetic at the edges — build and test Release yourself and say so. For cryptography CI does.

**There is a third configuration, `Asan`, and it is Debug under AddressSanitizer** ([ADR-013](Design/ADR/ADR-013-the-suites-under-addresssanitizer.md)). Each library and each test suite has it on x64, and an application does not; there is none on ARM64. It differs from Debug in exactly what the sanitizer needs — `EnableASAN`, no incremental linking, no `/RTC`, and debug information without Edit and Continue — and that list is a named constant in the checker too. Debug and Release never turn the sanitizer on. `Crypto` is optimized in `Asan` as in Debug (ADR-141), and an optimizer can take away an access the sanitizer would have reported, so CI also builds it unoptimized once, through `Build/UnoptimizedCrypto.props`, and runs `CryptoTests` on that.

**A fourth, `Fuzz`, is `Asan` with libFuzzer** ([ADR-022](Design/ADR/ADR-022-fuzzing-the-component-reader.md)). It differs from `Asan` in `EnableFuzzer` alone — and for `Crypto` in staying unoptimized (ADR-141) — and it is x64 only. Each library has it, so that a fuzz target sees coverage in the code it exercises, and a fuzz target has it and nothing else; the suites and the applications are not built in it.

**Build through the solution, never a `.vcxproj` directly.** Output paths and the include directory are anchored on `$(SolutionDir)`, and MSBuild defines `SolutionDir` only for a solution build. `msbuild Broker\Broker.vcxproj` resolves every one of those paths against the *project* folder instead. **It does not fail — that is the problem.** Output lands in the wrong place, and the next solution build links against whichever copy is staler. To build one project, use `/t:<Project>` on the solution.

```powershell
# Everything: the libraries, the services, the tools, the test suites.
msbuild NeuronCore.slnx /p:Configuration=Debug /p:Platform=x64 /m /v:minimal /nologo

# One project, still through the solution.
msbuild NeuronCore.slnx /t:Runtime /p:Configuration=Debug /p:Platform=x64 /m /nologo

# Release, before you claim anything about it.
msbuild NeuronCore.slnx /p:Configuration=Release /p:Platform=x64 /m /v:minimal /nologo

# ARM64. On an x64 machine this cross-compiles with MSVC's ARM64 tools, and what it makes runs on an ARM64 one (ADR-139).
msbuild NeuronCore.slnx /p:Configuration=Debug /p:Platform=ARM64 /m /v:minimal /nologo

# The libraries and the suites under AddressSanitizer, one project at a time (ADR-013).
msbuild NeuronCore.slnx /p:Configuration=Asan /p:Platform=x64 /m:1 /v:minimal /nologo

# The libraries and the fuzz targets, then each target for an hour, from seeds that the Debug ncc and Pasm make (ADR-022).
msbuild NeuronCore.slnx /p:Configuration=Fuzz /p:Platform=x64 /m /v:minimal /nologo
python Build\RunFuzz.py --ncc x64\Debug\Ncc.exe --pasm x64\Debug\Pasm.exe --seconds 3600
```

**Run the tests.** There are four kinds:

- **Unit tests.** Everything outside a port touches no platform — the library, crypto, encodings, CRDT merges, the verifier and the interpreter, the rules that judge the key-event log — and a `<Project>Tests` suite exercises it. A suite is an MSVC CppUnitTest DLL, shown in Visual Studio's Test Explorer and run in CI through `vstest.console.exe`. This is why a port is kept narrow: whatever is in it can't be tested this way. Two kinds of unit test carry more than the rest. The rules that decide authority and commitment keep no state, and a harness runs them against every ordering up to a stated bound ([`Design/Identity.md`](Design/Identity.md#concurrent-identity-events)). And every P-code instruction has known-answer tests for each case in which it stops the instance, and every verifier rule a component it refuses, written out as encoded instructions: no program that stays inside what C defines reaches those cases, so the compiler tests below never do.
- **System tests.** Real installations are started on this machine — NeuronCore's own processes, talking over UDP on the loopback interface — and they are stopped, all under a hard timeout. A hang is a failure, not a slow pass. This is where a port, confinement, IPC and the session are tested together, because nothing else exercises them. The suite `Tests/SystemTests` drives them ([ADR-070](Design/ADR/ADR-070-the-system-tests.md)). It also runs both installations on the simulated platform, over many seeds and with a process ended at many points, which is where a race is looked for. Its real installations need the two gates exempted from Windows' loopback isolation: run it elevated, or run once the two commands it prints. To watch the same steps yourself, see [`Design/Demonstrator.md`](Design/Demonstrator.md).
- **Compiler tests.** Each test program is built twice: by the compiler into P-code and run on the interpreter, and by a reference compiler for the machine itself. The two must print the same. This is the only outside reference P-code has, so a compiler feature without such a test is unverified. The programs stay inside what C defines. **The reference compiler is clang on Linux**, where C's types have the sizes P-code gives them, pinned to `LLVM_VERSION` ([ADR-015](Design/ADR/ADR-015-the-reference-compiler.md)). Each program is a file in `Apps/CompilerTests/` whose leading comment states what it prints and the status it ends with: `NccCoreTests` holds ncc to those lines, and `Build/RunReferenceTests.py` holds clang to them, at `-O0` and `-O2` under AddressSanitizer and UndefinedBehaviorSanitizer, which is also where a test program that leaves what C defines is caught. A program only ncc can answer for — a fault, a refusal, an interface NeuronCore offers — stays in the suite with a written expectation, the weaker kind of test.
- **Fuzz targets.** Every parser of bytes that arrive from another machine or from storage — key events, capability tokens, manifests, changes, components, network packets — has a libFuzzer target, a project in `Fuzz/` built in the `Fuzz` configuration, and CI runs each one for a minute from seeds made fresh from the tree: every compiler test compiled by ncc, the samples of `Build/EncodingSamples.py`, and a text in `Build/RunFuzz.py` for what ncc does not write yet, assembled by Pasm. A parser is where untrusted input meets C++, and a known-answer test only checks the inputs someone thought of. A target checks what the parser promises about what it accepts, not only that it did not crash. MSVC calls its libFuzzer support experimental, and runs it at a tenth of clang's speed: the minute in CI is a smoke test, and a search for deep defects is a longer run by hand, whose findings become known-answer tests ([ADR-022](Design/ADR/ADR-022-fuzzing-the-component-reader.md)).

**What MSVC cannot check, and what stands in for it.** MSVC has AddressSanitizer and no other sanitizer: nothing reports signed overflow, an out-of-range shift or a misaligned access at run time. So the code that must have no undefined behavior (R21, R27) gets it from how it is written — unsigned arithmetic, explicit range checks before a shift or a division — and from tests of exactly those edges, not from a tool. What MSVC does have, AddressSanitizer, runs every unit suite in CI as the `Asan` configuration ([ADR-013](Design/ADR/ADR-013-the-suites-under-addresssanitizer.md)). A report ends the suite's process at the first bad access, so the rest of that suite does not run: fix the access, then run again.

**`vstest.console.exe` reports "no tests found" as a pass.** An empty suite is therefore worse than no suite: it is a green check mark over code nobody exercised. Every test suite ships a placeholder `SuiteSmoke` for exactly this reason; delete it when the first real test lands, and never before. CI fails when the build produced no suite at all, and a system test that cannot run fails rather than being skipped.

**Run the checkers before you push.** They are seconds of Python, and they are what CI runs:

```powershell
python Build\CheckFormat.py           # clang-format, whole tree. --fix rewrites the offenders
python Build\CheckProjectFiles.py     # build shape, project registration, includes, R2/R7/R11
python Build\RunClangTidy.py          # needs a Developer PowerShell (INCLUDE must be set)
```

**A green build says nothing about whether it runs.** For anything that touches a port, confinement, IPC or the session, run it and read its console. Say which version of Windows you ran it on.

**A Linux container cannot build this tree.** An agent working in one can edit, format and run `Build/CheckFormat.py`, `Build/CheckProjectFiles.py` and, with the pinned clang, `Build/RunReferenceTests.py`, and nothing else: it has no MSVC and no Windows SDK. Its report says so, and the Windows CI job is the first build its change has had.

**Report what you actually did.** "Builds clean, not run", "built by CI only" and "builds and runs on Windows 11" are different claims. Never imply a stronger one than you earned, and say which configurations you built.

---

## 4. Layout and formatting

[`.clang-format`](.clang-format) is the authority for C++ layout: 2-space indent, 140 columns, Allman braces, pointer and reference bound left, includes never reordered. It formats an app's C with the same settings. [`.editorconfig`](.editorconfig) covers everything clang-format does not — line endings, UTF-8, final newline, trailing whitespace, and the non-C++ formats — and repeats the two numbers an editor needs before the first save.

**Line endings are LF, everywhere, on every machine.** [`.gitattributes`](.gitattributes) enforces it, and Visual Studio keeps the line endings a file has. The sibling trees check out CRLF; this one differs on purpose, because the format check runs on Linux and one answer per file is what keeps a whole-file diff from turning up inside a one-line change.

**This tree is formatted, and CI keeps it that way.** A whole-tree format check here is a no-op. Format what you write, and if the check fires, run `--fix` and commit the result rather than arguing with it.

- **Do not reformat what your task did not touch.** Because the check is green tree-wide, a drive-by reformat is pure churn that buries your actual change.
- **Include order is load-bearing and grouped by hand**, which is why `SortIncludes` is `Never`. A `.cpp` file includes `pch.h` first, then its own header, which proves that the header stands alone apart from the precompiled one. Then come other project headers, then — in a port only — `<windows.h>` before any other SDK header, then the standard library. A header includes what it uses and nothing more. A formatter reordering these behind a change's back is a correctness risk, not a style preference.
- **A macro has one owner.** It is either set by a `.vcxproj` or `#define`d in exactly one header, and never both: two owners of one macro is C4005, and `/WX` makes that fatal. Configuration macros — `_DEBUG`, `NDEBUG`, `UNICODE` — belong to the project files. **The port's own header owns the Windows macro family** — `NOMINMAX`, `WIN32_LEAN_AND_MEAN` and their kin — and defines it before `<windows.h>`; no `.vcxproj` defines any of it.
- **There is no assembly.** MSVC has no inline assembly for x64 or ARM64, and nothing here has needed a `.asm` file. Needing one is an ADR.
- Do not silence a diagnostic with `#pragma warning(disable: ...)` or a `/wd` switch to make a build pass. Fix the cause, or report it.

---

## 5. Rules for this codebase

**R12 — Only a port touches the platform, and a port is mechanism, not policy.** A port implements the platform contract ([`Design/Platform.md`](Design/Platform.md#the-platform-contract)) and nothing else: memory, processes, clocks, randomness, UDP, storage, hardware keys, IPC channels, a display surface and a console. No other code includes `<windows.h>` or any other header of the Windows SDK, calls a platform's function or links a platform's library. The exceptions are a test suite and a test program (§2), which call the platform only to check what a port did: a test program's job is to try the platform from inside a confined process and report what it was refused. A port decides nothing about authority, sensitivity or placement, and it passes nothing of the platform upward: no path, account name, `HANDLE`, `HRESULT` or Win32 error number crosses the contract. **One platform today is not a reason to let it through.** Something only Windows can do is not added to the port; it goes into the contract for every port that will exist, or it stays out. A feature that "would be simpler in the port" is a feature every platform then has to grow. The answer is no by default, and widening the contract is an ADR.

**R13 — The standard library is used; the parts of it that reach the platform stay in a port.** Native code is hosted C++23 with the MSVC standard library and the C runtime, and uses them: containers, algorithms, `<span>`, `<array>`, `<string>`, `<optional>`, `<variant>`, `<expected>`, `<bit>`, `<format>` into a buffer, smart pointers. What it does not use outside a port is the part of the library that is the platform under another name, because R12, R19 and R26 would be empty if any service could open a file by calling `std::ofstream`: no `<filesystem>`, `<fstream>` or `<cstdio>` files; no `<iostream>`; no `<thread>`, `<mutex>` or the other threading headers; no clock from `<chrono>`; no `std::random_device`; no locale; no `std::getenv`. Each of those is something the platform contract provides. Three places may use all of it: a port, a test suite, and the front of a development tool — the compiler, the assembler and the fixture tool — which reads and writes files and hands buffers to a core that touches no platform, so that the core is unit-tested and fuzzed like everything else.

**R14 — No third-party code.** The C++ language, the MSVC toolset with its standard library and C runtime, and the Windows SDK, and nothing else: no NuGet package, no vcpkg port, no header-only library, no code copied in. Everything else that ends up in a NeuronCore executable or an app is written here: the compiler, the runtime, the cryptography, the NeuronCore protocol, the storage engine, and the routines a C library would provide to an app, which cannot link the platform's. This is the owner's decision, and it is deliberately strict. If you believe something is unavoidable, propose it in your report with what it buys and what it costs — do not add it. This is a closed list, not a high bar.

**The platform is the floor.** A port may call what Windows itself documents and ships — its system libraries, its sockets, its key store and its WebAuthn as far as R15 allows — and nothing that has to be installed beside it. What the platform does underneath, in its kernel, its drivers and its IP stack, is trusted and is not ours ([`Design/Platform.md`](Design/Platform.md#what-is-trusted)). `RuntimeLibrary` is left at MSBuild's default, the C runtime as a DLL, until installing is designed ([`Design/Platform.md`](Design/Platform.md#deferred)); that default needs the Visual C++ redistributable on a machine, which is a thing installed beside, so it is a known open point and not a decision.

**It binds what we ship, not what a development tool needs.** Python, clang-format and clang-tidy never ship, so a script under `Build/` that needs a Python package does not reopen this rule. Third-party *content* — fonts, icons, sounds — is a different question, and it is the owner's: anything under a licence needs the owner's approval before it lands, with the licence text travelling with the bytes.

**Write from the specification, not from someone else's implementation.** Reading other implementations to understand a specification is how anyone learns one. Code transcribed from another implementation is still that implementation's code, under its licence, whatever its variables are called now.

**R15 — Cryptography is written here, and held to a higher bar than the rest.** R14 includes cryptography, by the owner's choice: the platform's own cryptographic library is not used for it. **There are two narrow exceptions, both the port's.** For the TPM *(owner, 2026-12-23)*: it may use Windows's key store for a key made inside the TPM that never leaves it, and never for a key that Windows holds in software ([ADR-105](Design/ADR/ADR-105-reaching-the-tpm-through-windows.md)). For security keys *(owner, 2026-12-24)*: it may reach one through Windows's WebAuthn, whose own cryptography then carries the recovery secret from the key to the PC, and never Windows Hello or a passkey kept in software ([ADR-145](Design/ADR/ADR-145-reaching-a-security-key-through-windows.md)). Nothing here makes hand-written cryptography safe, but these rules make it checkable:

- **Algorithms are chosen by ADR**, from published and analyzed ones. There are no home-made constructions, and no home-made protocol where a published, analyzed one does the job.
- **Constant time.** No branch, loop bound or memory index depends on a secret. MACs, hashes and tags are compared with a constant-time comparison and never with `memcmp`, `std::equal` or `==` on a container. Review checks for this specifically, and `CryptoTests` checks it of the optimized machine code: a primitive that handles a secret is added to `Tests/CryptoTests/SecretOperations.cpp` ([ADR-101](Design/ADR/ADR-101-secrets-and-the-optimized-build.md)).
- **Known answers first.** Before anything calls new cryptographic code, the unit suite runs it against the specification's own published test vectors. It also runs negative tests: a tampered ciphertext, a wrong key and a truncated tag must all be rejected. Where Windows has the primitive too, the suite compares the two on random inputs ([ADR-100](Design/ADR/ADR-100-comparing-with-the-platforms-cryptography.md)). Nothing that ships calls Windows's, apart from the two exceptions above.
- **Secrets are wiped** with a wipe the optimizer cannot remove, written here and tested, as soon as they are no longer needed. A secret is never held in a `std::string` or a `std::vector`, whose storage is freed unwiped.
- **Randomness comes from the platform's generator**, through the port, and never from a timestamp, a counter, an address or `<random>`.
- **Cryptography is its own project**, small and depending on nothing but the library, so that it can be audited as one unit.

Code that only its author has reviewed is not yet trusted with a real secret.

**R16 — Memory is plain C++, and every allocation has a bound.** `new` and `delete` where it must be, RAII everywhere, standard containers by default. No pool, slab or free-list allocator without an ADR. In every process, every allocation has an owner and a bound: unaccounted memory is a denial of service waiting for an agent with a budget. **A size that came from another machine, from storage or from a component is checked against a stated ceiling before anything is allocated for it** — `vector::resize` with a number an attacker chose is the bug this rule exists for. An instance's memory reaches its process from the port, as one region of the size its component declared, and is not a container. There is no VLA and no `alloca`.

**R17 — The floating-point model and instruction set are stated, not inherited.** Every project compiles `/fp:precise`, stated in the `.vcxproj`, and sets no `/arch` switch, so it targets each processor's baseline: SSE2 on x64 and Armv8.0-A on ARM64. Do not use `/fp:fast` or `/fp:contract`: contracting `a*b+c` into an FMA changes float results, and ARM64 always has FMA where baseline x64 does not, so the same code would give two answers on the two. `/fp:precise` contracts nothing on either ([ADR-016](Design/ADR/ADR-016-arm64-is-built-not-run.md)). Raising the floor is an ADR. CI runs on whatever processor its runner has, which is newer than the baseline, so nothing in CI would notice a raised floor: the setting is the only guard, and `Build/CheckProjectFiles.py` checks it.

**R18 — A string you do not write is `const`.** `/permissive-` turns on `/Zc:strictStrings`: a literal is `const char[N]` and will not bind to `char*`. The fix is `const` on the signature, never a cast at the call site — a `const_cast` here is a lie about a literal that lives in a read-only section, and writing through it is a real crash rather than a theoretical one.

### Rules with a design source

`Design/Vision.md` constrains how the code is *shaped*, not only what it does. The rules below each cite the characteristic they come from. When a design document settles more, its rules are written here as the next free number, without renumbering anything above. Do not invent a rule, and do not import one from another tree: a rule with no source behind it is a rule nobody can settle an argument with.

**R19 — No ambient authority.** *(Vision: Identity.)* There is no UID, no "current user", no root, and no global name space that grants access by name. A function that acts on something takes the capability for it as a parameter. It never finds its authority in a global, in thread-local state, or in a lookup by path or name. This applies to IPC requests (which carry the capability they exercise), to the channels a process is handed when it starts, and to every interface offered to apps. The platform underneath has accounts, paths and an administrator; none of them is passed upward or used to decide anything (R12). Checking a principal against a list is an ACL, which is the design this system replaces. Anything that can be delegated must be revocable: a capability with no revocation path is a defect.

**R20 — The network is in the signature.** *(Vision: Failure.)* An operation that may leave the machine, or that waits on something that may, never looks like a local call. It takes a deadline, with the unit in its name (R6), and returns a status that tells the caller which *kind* of failure happened. A timeout, an unreachable peer, an answer from a principal not trusted for this question and a conflicting write are different events, and a caller handles them differently. No call that crosses a machine boundary blocks without a deadline. A value that came from another principal says so — in its type, or in a status beside it — until it has been verified. An API never launders a peer's answer into a local fact.

**R21 — Replicated logic is deterministic, and its consistency is declared.** *(Vision: State. Design: [Objects.md](Design/Objects.md#consistency).)* Every replicated object declares, when it is created, how it reconciles: merge (a CRDT), decided by one device, or single writer. The key-event log has rules of its own. Nothing ever gets last-writer-wins by accident. Code that must give the same answer on every replica — merge functions, the rules that judge the key-event log, canonical encodings, content hashing and anything that is signed — follows these rules:

- No `float` where an integer will do. Hold a fraction as an integer count of a stated unit, and say so in the name (R6).
- No iteration whose order depends on addresses, hashes or allocation: no unordered container whose order reaches a result, and no ordering by pointer.
- Nothing from the standard library whose result the standard leaves to the implementation: `std::hash`, the order `std::sort` gives equal elements, anything that reads a locale, the distributions in `<random>`, and the text a floating-point number formats to. The answer has to be the same from another compiler on another platform.
- No wall-clock time. Use logical clocks; wall time enters at one seam, as data.
- No randomness except from the inputs.
- Fixed-width integers and explicitly little-endian encoding.
- Exactly one canonical encoding per type, so that the same object hashes the same everywhere. Never hash or sign a struct's memory: its padding bytes are not part of the value.
- No undefined or implementation-defined behavior: no signed overflow, no out-of-range shifts, no uninitialized bytes, and no type whose size the platform chooses — `long`, `wchar_t`, `size_t` in an encoding.

**R22 — A remote write is safe to retry, and a caller names the evidence it needs.** *(Design: [Failure.md](Design/Failure.md).)* The outcomes an operation can return are the fixed set in Failure.md, and each states whether its effect is none, done or unknown: an interface may attach its own typed detail to one, and never adds a kind of its own.

- **One intent per logical action.** Every write that may leave the machine belongs to an intent ID, created for the action — not the attempt — and stored durably before anything is sent. The intent records the caller, the operation and a fingerprint of the request; the same ID with different contents is rejected.
- **The receiver commits the effect and the intent record in one durable step**, recognizes the intent after a restart, and re-checks the caller's authority before returning a stored result.
- **Every intent states when it ends, and a receiver forgets none before that**, judged on the receiver's clock. Before the end, *timed out* means "outcome unknown, retry is safe"; never "it failed". Past it, the outcome is *needs checking*.
- **A retry goes to the receiver the intent is bound to, and says that it is a retry.** Where several machines could answer, another one is tried only if every attempt so far ended *unreachable*, which promises that nothing was sent. A receiver the intent was not first sent to — an heir, another host — never runs a marked retry it has no record of; it answers *needs checking*.
- **An intent made while serving another is derived from it** — from the parent intent and the position of the call — and never made up fresh, so work that runs twice asks for the same things under the same IDs. A change to a merge object needs no intent: it is named by its hash.
- **An outside system keeps that promise only as far as it says it does.** An interface to one declares whether it honors an idempotency key, with its scope and retention, and how to look an outcome up. When it can't guarantee a retry, a timed-out call is looked up or put to the owner — never resubmitted automatically.
- **Only operations an interface declares free of side effects are reads.** Everything else is a write.
- **A call made on behalf of another passes on what is left of the caller's deadline**, not a fresh one. The one exception is an intent an active object has kept as pending: its caller has been answered, and each later attempt takes a deadline of its own.
- **A call that may run on untrusted compute states the evidence it requires**, a result whose evidence falls short is never returned, and a result that qualifies is still only committed by a device of the owner's.

**R23 — Data leaves only through the egress check.** *(Design: [Execution.md](Design/Execution.md#egress).)* No code path sends bytes derived from the owner's objects off the owner's devices — to untrusted compute, a cloud model, an outside system or a log shipped elsewhere — except through the identity broker's egress check, made at the moment of sending. Derived data carries the strictest sensitivity of what it was derived from, including summaries, prompts, logs and diagnostics. The check goes by the instance: an instance is handed objects of one task only, it is as sensitive as the most sensitive thing it was handed when it started, the runtime sets that label, and no interface lets an app lower it. Placement is a plan, not the protection: a component that decides where to run never thereby decides what may leave. The off-site backup is not an exception: it passes the same check under a rule of its own — only to the storage nodes the owner named, and only as ciphertext, signed metadata and the locked recovery key.

**R24 — Machines talk in the NeuronCore protocol over UDP, and in nothing else.** *(Vision: [scope of the first design](Design/Vision.md#scope-of-the-first-design).)* NeuronCore uses no TCP, no TLS and no HTTP: a port opens UDP sockets and no other kind, and no code calls a platform's TLS or HTTP library. No code path sends to, or accepts from, anything that does not speak the NeuronCore protocol. What IP itself needs in order to work on a link — ARP, neighbor discovery and ICMP — is the platform's business. An outside system, a cloud model and cloud storage are out of the first design: where a test or a scenario needs one, it is a mock that speaks the NeuronCore protocol. Reaching anything else is a design decision, not an implementation detail — it is never added as a convenience.

**R25 — Authority is judged from the log, not from the clock or the order of arrival.** *(Design: [Identity.md](Design/Identity.md#held-for-review).)* Whether a change or an event is admitted is a function of the key-event log and of the change itself: its signer, its place on its signer's chain, and the log position it cites. It never depends on when the change arrived, on which device saw it first, or on a wall clock, so two devices holding the same log and the same changes always admit the same ones. A device's own authority is its membership in the log and does not expire; only delegated authority — to an agent, to an active object, a hosting or an export decision — carries an expiry, and expiry is checked where a call is received, never inside replicated logic (R21).

**R26 — An app reaches nothing on the platform.** *(Design: [Platform.md](Design/Platform.md#confinement).)* Every app instance runs in a process of its own that the port has confined: it holds no socket, can open no file and holds no key, and it reaches everything through the one IPC channel it was handed when it started. Only the network gate's process holds sockets, and it holds no key; only the identity broker's process holds the keys that sign and unwrap, and it reads nothing of varying shape that a stranger sent before it has authenticated it; the runtime's process holds the content key of an object an instance has open, and the object store holds ciphertext only. No interface offered to an app names a file, a folder, the clipboard, a device or another program of the platform. A port that cannot confine a process is not a port. Running several instances in one process is a design decision, not an optimization, because R19 and R23 stand on this rule.

**R27 — The runtime trusts no compiler.** *(Design: [Components.md](Design/Components.md#p-code).)* A component is bytes from somewhere else. The verifier and the interpreter enforce everything on those bytes, whoever produced them: that the component is well-formed, that every memory access is inside the instance's memory, that a handle names only what the instance was handed, and that a call is one the handle's protocol state allows. Nothing is safe because the compiler would not emit it, and a check the compiler makes is a help to whoever writes the app, never the enforcement. Every P-code instruction has one defined result or stops the instance; none is undefined or left to the machine. Only a value, which is copied, or a handle crosses an interface, and an operation across a splittable link takes a deadline and returns one of the fixed outcomes wherever the two components are running (R20).

**R28 — A hash says its kind, and a key says its algorithm.** *(Design: [Objects.md](Design/Objects.md#what-an-object-is), [Identity.md](Design/Identity.md#keys-signatures-and-algorithms).)* Nothing is hashed as bare bytes: a hash is taken over the kind of the thing, from the one list of kinds, followed by its bytes, and a signature is made over such a hash and over nothing else. The primitive in `Crypto` hashes the bytes it is given, and its known-answer tests call it so; everything that names or signs a thing reaches it through one function that takes the kind and has no default. Every key and every signature in a format carries its algorithm and its length; no format, type or buffer fixes the size of either, and the ceiling a length is checked against (R16) is one named constant sized for the largest algorithm the design allows for, not for today's. An algorithm this build does not know is *unsupported version*, never a guess, and which algorithms count comes from the key-event log, never from what two machines agree between themselves (R25).

**R29 and up are reserved** for rules from design documents still to come.

---

## 6. Working rules

**Stay in scope.** Do what the task asks. Adjacent code that offends you is not part of the task — note it in your report and move on. Unrequested "while I was in there" changes are the main way a young tree acquires regressions it cannot bisect.

**Record decisions as ADRs.** An engineering decision goes in `Design/ADR/` as one file per decision, numbered in order from `ADR-001-<slug>.md`. That covers a change to the platform contract, an on-disk or on-wire format, an IPC message, a subsystem's shape, the choice of a cryptographic algorithm, or an exception to a rule here. Each ADR states the context, the decision and what it forecloses, and lands in the same commit as the change that implements it. Figures in an ADR are measured, not estimated — if you quote one, say how you measured it. A decision nobody wrote down gets re-litigated every few months by whoever forgot it.

**Keep the project files honest.** Adding, removing or moving a source file means editing the owning `.vcxproj` **and** its `.filters`, and a new project means the `.slnx` and `.clang-tidy`'s `HeaderFilterRegex` as well. `python Build\CheckProjectFiles.py` is the cheapest way to catch a half-done move.

**The tooling is part of the tree.** `NeuronCore.slnx`, `Build/CheckFormat.py`, `Build/CheckProjectFiles.py` and `Build/RunClangTidy.py` are what §1, §2 and §3 lean on. The three scripts were ported from the sibling repository `Nomad-Commander`, which has the same toolchain, and adapted to the rules here (owner decision, 2026-12-19). A rule added to this file that a script could check is added to the script in the same change; until then it is review's job.

**What CI runs.** [`.github/workflows/build.yml`](.github/workflows/build.yml) runs on every pull request and on `main`, and is what a merge waits for:

| Job | Steps |
|---|---|
| **Linux**, Tested before | `FindTestedTree.py`: when a run has passed on exactly these files, Markdown aside, every other job is skipped ([ADR-150](Design/ADR/ADR-150-ci-tests-side-by-side.md)) |
| **Windows**, **Tests**, run as two jobs | `CheckProjectFiles.py` → build the part of the solution that the job's suites need, in `Debug\|x64` with every project optimized (`Build/Optimized.props`) → each app's component is there (ADR-027) → `RunTests.py`: every test suite, several `vstest.console.exe` processes at a time: those named in `SERVICE_SUITES` in one job, every other in the second, which goes on with the demonstrator and the rehearsal of the two-machine test. A notice on the job says how many minutes of tests each suite holds |
| **Windows**, Crypto in Release | build `CryptoTests` in `Release` and run it ([ADR-101](Design/ADR/ADR-101-secrets-and-the-optimized-build.md)) |
| **Windows**, Fuzz and Asan build, and Debug\|ARM64 builds | build the solution in those configurations, and run none of it |
| **Windows**, **clang-tidy**, run as two jobs | `RunClangTidy.py` over the whole tree, half in each; it builds nothing |
| **Linux**, clang-format | `CheckFormat.py`, on the pinned clang-format |
| **Linux**, Reference | `RunReferenceTests.py`, on the pinned clang: the compiler tests on the reference compiler (ADR-015) |
| **Linux**, Passed | runs only when every other job passed, and leaves the word that `FindTestedTree.py` looks for |

[`.github/workflows/nightly.yml`](.github/workflows/nightly.yml) runs every night on `main` (owner decision, 2026-12-26; ADR-150), and has the first and the last of those jobs as well:

| Job | Steps |
|---|---|
| **Windows**, **Debug\|x64**, run as two jobs | `CheckProjectFiles.py` → build the solution as the projects say → `RunTests.py`, in the same two parts → the demonstrator → the two-machine package for ARM64, and the rehearsal of the two-machine test; the first part goes on with the rehearsal of the run with short days |
| **Windows**, **Debug\|ARM64** | build the solution on an ARM64 runner → the ARM64 ncc makes each app's component byte for byte as the x64 ncc does → the suites whose result can differ by processor → the demonstrator → the two-machine rehearsal → build `CryptoTests` in `Release` and run it (ADR-139) |
| **Windows**, **Asan\|x64**, run as three jobs | build the solution in `Asan`, one project at a time → `RunTests.py`, in the same two parts, with `LONG_SUITES` taken out of the second into a job of their own; the second then builds `Crypto` unoptimized and runs `CryptoTests` once more (ADR-141) |
| **Windows**, **Fuzz\|x64** | build ncc and Pasm → build the solution in `Fuzz` → `RunFuzz.py`: each fuzz target for 60 s from seeds ncc and Pasm make (ADR-022) |

**A red night is repaired before anything else is merged.** What only the nightly jobs find can be on `main` for up to a day. A change that touches memory by hand, a parser, a port, an atomic or what is specific to ARM64 can be tried before it is merged: start `nightly.yml` by hand on its branch.

**A change that touches only Markdown runs no job** ([`build.yml`](.github/workflows/build.yml)'s `paths-ignore`): no check reads a document. A check that comes to read one removes that line in the same change.

**CI does not build Release** (owner decision, 2026-12-19) **but for `Crypto` and `CryptoTests`** (owner decision, 2026-12-22). **It builds and runs ARM64** (owner decision, 2026-12-23; [ADR-139](Design/ADR/ADR-139-arm64-is-built-and-run.md)), in Debug, and Release for `CryptoTests`. The Windows build is the slow half of the pipeline, and a second configuration roughly doubles it for a tree where the two differ only in optimization. What stands in for Release is the static alignment check in `CheckProjectFiles.py` (§3) and a build by whoever makes a claim about it.

The Windows job runs on the Visual Studio 2026 image, named outright as `windows-2025-vs2026` and not as `windows-latest`, which moves. That fixes the Visual Studio release and not the update: MSVC still moves with the weekly image, and the job prints what it got. The two checkers are pinned, because each changes its answers between releases: `CLANG_TIDY_VERSION` and `LLVM_VERSION` in the workflow are the numbers, and a developer installs the same ones.

**Every step that has something to run blocks, and a step whose input does not exist yet is skipped, not faked.** None of today's steps is guarded. A step added before its input exists is guarded on the file it needs and starts gating the moment that file lands. Such a guard is the only concession: nothing is `continue-on-error`, and a script that exists and fails still fails the build. Remove a guard once its input is permanently there, not before, and never add one to get past a red build.

**CI is the only build an agent in a Linux container gets** (§3). Push, and read the Windows job before you claim anything about the code.

**Commits and PRs.** Branch off `main`, and make small, focused commits whose imperative subject describes the change, not the process. One change per PR. CI must be green. Never commit build output, `x64/`, `.vs/`, `*.user` or editor state.

---

## 7. Before you hand work back

- [ ] Naming conforms to §1: `_` on parameters, `m_` on class state, `g_` and `sm_` on statics, plain fields on aggregates, `UPPER_CASE` constants, `PascalCase` enumerators in an `enum class`, one namespace per project inside `Neuron`, and no `I`/`C`/`Base`/`_t` affixes. An app's C follows [C for apps](#c-for-apps).
- [ ] Only the lines the task required were changed: no reformatting, no drive-by fixes.
- [ ] Includes are spelled from the root, nothing reaches across a layer (§2), and nothing outside a port includes a platform's header or uses the part of the standard library that reaches the platform (R12, R13).
- [ ] New, removed or moved files are in the `.vcxproj` **and** the `.filters` of every project involved. A new project is in the `.slnx` **and** `.clang-tidy`'s `HeaderFilterRegex`, or the change adds none.
- [ ] No project's `LanguageStandard`, `ConformanceMode`, `WarningLevel`, `TreatWarningAsError` or floating-point setting was changed, and no warning was silenced.
- [ ] Debug and Release still differ in exactly four things, each configuration on ARM64 matches it on x64, `Asan` differs from Debug only in what the sanitizer needs, and `Fuzz` from `Asan` only in `EnableFuzzer`. Nothing but `Crypto` is optimized outside Release (ADR-141).
- [ ] No third-party code and no package (R14). Cryptography meets R15, including the known-answer tests.
- [ ] A size that came from outside is checked against a ceiling before anything is allocated for it (R16).
- [ ] Anything that may cross the network travels in the NeuronCore protocol over UDP (R24), takes a deadline and reports the kind of failure (R20); a remote write belongs to a durable intent, and an untrusted-compute call names the evidence it requires (R22); nothing leaves the owner's devices except through the egress check (R23), and no interface offered to an app names anything on the platform (R26). Nothing in the runtime relies on what the compiler would or would not emit (R27). Replicated logic is deterministic (R21), and what it admits is judged from the log alone (R25). Every hash is taken with its kind, and no format fixes the size or the algorithm of a key or a signature (R28).
- [ ] Every new parser of bytes from another machine or from storage has a fuzz target (§3).
- [ ] The checkers pass — or the report says which you could not run and why.
- [ ] It builds Debug|x64 and every test suite runs and passes — or the report says that only CI built it. Release was built and tested if the change could break only under optimization (§3), and the report says which you built.
- [ ] If it touches a port, confinement, IPC or the session, it was **run**, not just built, and the report says on which version of Windows.
- [ ] `Design/ADR/` has a new file if the change *was* a decision.
- [ ] Your report states plainly what you verified, what you assumed, and any rule here you had to bend.
