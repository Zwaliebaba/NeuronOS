# AGENTS.md — Engineering Rules

Operating instructions for every agent (and human) writing code in this repository. **Read this before generating a single line.**

This repository is **NeuronOS**, a greenfield operating system written in C23, and a hobby project with one developer. It is an internet-native OS: a small capability microkernel in C, with a Wasm runtime, an object store and an identity broker running above it in user space. It is built with LLVM, cross-compiling from Windows or Linux, and it runs under QEMU. This file is about **how code is written here** — naming, layout, build settings and the standing rules of the codebase. What the system *is* belongs in [`Design/Vision.md`](Design/Vision.md) and the design documents that follow it.

**The tree is empty.** This repository holds this file, the design documents in `Design/`, the root configuration files, `.gitignore` and `.github/` — no build driver, no components, no source. Nothing below is a target to migrate towards; it describes the code as it must be written from the first line. There is no legacy here and nothing is grandfathered, so a whole-tree run of any checker comes back clean — trivially today, and by conformance from then on.

**Where these rules come from.** The naming and formatting rules are carried over from two sibling C++ repositories: `Outpost.Warzone`, where the formatter and linter settings were measured against roughly 223,000 lines, and `Nomad-Commander`. They have been adapted to C. Where C cannot express what the C++ rule relied on — namespaces, access control, templates — the rule was replaced by the nearest one that does the same job, and this file says so where it happens. Those trees were Windows games built with MSVC. **None of their platform, design, decisions or plan came across.** A decision taken there binds nothing here.

**What is authoritative, in order:**

1. **This file** — conformance: naming, style, build settings, and how to work here.
2. **`Design/ADR/`** — engineering decisions taken while building, one file per decision (§6). **There are none yet**; numbering starts at `ADR-001` in this repository and does not continue another's.
3. **The surrounding code** — for anything neither of the above covers, match the file you are editing.

**`Design/` sits alongside rather than above.** It says what is built, and this file says how. `Design/Vision.md` is the owner's statement of the target. Design documents for each topic follow it, and its list of open topics is not a list of decisions. A task that needs a design answer the vision does not give asks the owner, and gets the answer written down before the code is.

If a rule here conflicts with a habit from another codebase, this file wins. If you think a rule is wrong or your task cannot be done without deviating, **say so in your report — never deviate silently.**

---

## 1. Naming convention (normative — no exceptions)

C has one namespace for every external name in an image, so the C++ `namespace` becomes a **module word**. A module word is a short PascalCase word that begins every external name a module declares: `Cap` for capabilities, `Ipc`, `Obj` for the object store. It is part of the name and reads as part of it — `CapDerive`, `ObjPut`, `IpcEndpoint` — and it is the only part of a name that does that job.

| Kind | Convention | Example |
|---|---|---|
| Type (struct, union, enum, typedef) | `PascalCase`, module word first | `CapSlot`, `IpcEndpoint` |
| Function | `PascalCase`, module word first | `CapDerive()`, `ObjPut()` |
| Struct and union field | `camelCase` | `rightsMask`, `sizeBytes` |
| Variable with static storage (global, file-scope or function-local `static`) | `g_camelCase` | `g_bootInfo`, `g_tickCount` |
| Parameter | `_camelCase` | `_table`, `_outSlot` |
| Local | `camelCase` | `slotIndex` |
| Compile-time constant | `UPPER_CASE`, module word first | `CAP_TABLE_SLOT_COUNT` |
| Enumerator | `PascalCase`, beginning with its type's name | `CapFaultRevoked`, `IpcStateBlocked` |
| Macro | `UPPER_CASE`, module word first | `KERNEL_ASSERT` |
| Module word | `PascalCase`, short, one per module | `Cap`, `Ipc`, `Obj`, `Wasm` |
| Directory | `PascalCase` | `Kernel`, `Kernel/Arch/X64` |
| File | `PascalCase.c` / `.h`, named for its module or primary type | `CapTable.c` |

**Note the split that catches people out: a constant is `UPPER_CASE`, an enumerator is `PascalCase`.** Both are compile-time, and they are spelled differently on purpose. An enumerator is a *value of a type* and reads as one at the use site (`CapFaultRevoked`). A constant is a number with a name and is meant to look like one. In C, enumerators share the file's ordinary namespace with every other name, so an enumerator carries its type's name in front: never a bare `Revoked`. [`.clang-tidy`](.clang-tidy) enforces the casing and is the single source of truth for the option values. This document states the rules in prose and does not repeat the settings, so there is nothing to drift.

### The rules behind the table

**R1 — The leading underscore on parameters is deliberate.** It is legal C. The standard reserves identifiers that begin with `_` and an uppercase letter or a second `_` everywhere, and identifiers that begin with `_` at all **at file scope**. A parameter has block or prototype scope and never file scope, so `_table` is safe. Never introduce a reserved form: no `_Impl`, no `__helper`, and no file-scope `_cache` (use `static … g_cache` instead).

**R2 — A type name carries no affix.** The module word is not an affix. It is a word of the name, like the namespace it replaces, and it says *where* a type belongs, not *what kind* of thing it is. This bans `CFoo`, `SFoo`, `EFoo`, `IFoo`, `TFoo`, `FooBase`, `FooImpl`, `FooStruct` and `FooEnum`. It also bans the `_t` suffix, which POSIX reserves anyway. In C, an interface is a struct of function pointers. Name it for the concept and let the concrete implementations say what they are:

```
NetTransport             ← the concept: a struct of function pointers
├── NetUdpTransport      ← a socket-backed one
└── NetLoopbackTransport ← in-process, for tests
```

That tree is an illustration of the rule, not a description of anything. An interface with one implementation is ceremony: call the function directly, and add the indirection when a second implementation needs it.

clang-tidy can check the case of a name but cannot see an affix, so the repository checker carries that half (§6).

**R3 — Compile-time constants are `UPPER_CASE`.** That means C23 `constexpr` objects and file-scope `static const` objects: `CAP_TABLE_SLOT_COUNT`, `NET_MTU_BYTES`. Prefer `constexpr` to `#define`, because a constant with a type is checked and a macro is not (R10). Use a macro only when something that cannot see `constexpr` needs the value: the preprocessor's `#if`, or an assembly file. Constants that a `.S` file shares live in a header that both sides include, with the C-only parts behind `#ifndef __ASSEMBLER__`.

**R4 — Acronyms are capitalized as words**: `IpcEndpoint`, `WasmModule`, `CrdtCounter`, `X64`, `Uefi`. Never `IPCEndpoint`. Identifiers defined by a specification keep that specification's spelling and are never renamed to fit: UEFI (`EFI_SYSTEM_TABLE`, `EFI_STATUS`), Intel and Arm register and MSR names (`IA32_EFER`, `CR3`, `TTBR0_EL1`), Wasm opcode names, and WIT identifiers, which are kebab-case by the component model's grammar. Under R14 every one of those definitions is written here, from the specification, and keeping the specification's spelling is what lets it be checked against the document line by line.

**R5 — A tag and its typedef are one name, and enumerators begin with their type's name.** Write `typedef struct CapSlot CapSlot;`, and use every struct, union and enum through its typedef. Any enum that crosses a boundary — the syscall ABI, the wire, the disk, a header shared with assembly — states its underlying type with C23's `enum CapRight : uint32_t`, so its size does not depend on what its enumerators happen to fit in.

**R6 — Units belong in names; types do not.** `sizeBytes`, `pageCount`, `deadlineNanoseconds`, `latencyMicroseconds`, `costMicrocents` and `energyMicrojoules` are encouraged. Bytes against pages, and nanoseconds against ticks, are the oldest kernel bug classes. The placement scheduler adds latency, cost and energy to that list, and the compiler catches none of them for you. Where a mix-up is a security defect rather than an arithmetic one — physical against virtual addresses, user pointers against kernel pointers — prefer a distinct type over a naming convention, and let the name still say which it is. Never encode the type itself: no `iCount`, `pSlot` or `szName`.

**R7 — A file is named for its module or its primary type**, in PascalCase. The extensions are:

- `.c` and `.h` for C.
- `.S` for assembly. Capital S, because it goes through the C preprocessor and so can share constants (R3).
- `.ld` for linker scripts.
- `.wit` for Wasm component interfaces. The file name is PascalCase even though the identifiers inside it are kebab-case (R4).
- `.py` for scripts under `Build/` and `Tools/`.

`.s`, `.asm`, `.inc`, `.cpp` and `.hpp` are not used, and there are no exceptions.

**R8 — Fields carry no prefix; encapsulation is an opaque type.** `m_` is gone. C has no access control, so a prefix on a field would mark nothing. Encapsulated state in C is an **opaque type**: it is declared in the header (`typedef struct CapTable CapTable;`), defined in the `.c` file, and reached only through functions. A struct defined in a header is a public aggregate with plain `camelCase` fields, and anyone may write to them. If that is wrong for a type, the struct definition is in the wrong file. `sm_` is gone as well, because there are no static members. Mutable static state is spelled `g_`, is rare, and documents which CPUs and threads may touch it and under what lock.

**R9 — One module word per module, and the kernel does not know the services.** The kernel knows address spaces, threads, endpoints, capabilities, interrupts and memory, and nothing above them. If a kernel type has to know "object", "identity", "Wasm", "agent" or "workspace" by name to do its job, it is in the wrong layer. Services do not name each other's internals either: they talk over IPC through published interfaces (§2). A test suite uses the module word of the code it tests.

**R10 — Macros are a last resort.** A function-like macro where a `static inline` function would do is a defect, and so is a constant macro where `constexpr` would do. The legitimate uses are:

- preprocessor conditionals;
- values shared with assembly;
- capturing `__FILE__` and `__LINE__` for assertions.

A macro that evaluates an argument more than once says so in its name, or does not exist. A header defines no object with external linkage, so that no header creates storage. `static inline` functions and `constexpr` objects in a header are fine.

**R11 — One spelling per family, and it is the C standard's.** `color`, `initialize`, `serialize`, `normalize`, `synchronize`, `behavior`, `neighbor`, `center`, `gray`, `canceled`, `license`. Neither spelling is wrong English. The defect is a tree where readers have to know which half they are in and a grep for one spelling finds half the uses. The C standard's *undefined behavior* settles which half wins. Prose is not checked: a design document may spell `flavour` and `harbour`, but an identifier spells `flavor` and `harbor`.

### Worked example — this is the target style

The capability model itself is undesigned (`Design/Vision.md`, open topics), so this example illustrates the naming rules. It is not a design.

```c
// Kernel/CapTable.h
#pragma once

#include <stdint.h>

// R3: constant → UPPER_CASE, module word first. R6: the unit is in the name.
constexpr uint32_t CAP_TABLE_SLOT_COUNT = 4096;

// R5: tag and typedef are one name; a boundary-crossing enum states its type.
// Enumerators are PascalCase and begin with the type's name, unlike the constant above.
typedef enum CapFault : uint32_t
{
  CapFaultNone,
  CapFaultNoSuchSlot,
  CapFaultRightsExceeded,
  CapFaultRevoked
} CapFault;

/// One entry in a capability table: which kernel object, and what the holder may do to it.
/// R8: defined in the header, so it is a public aggregate with plain fields.
typedef struct CapSlot
{
  uint64_t objectId;
  uint32_t rightsMask;
  uint32_t badge;
} CapSlot;

/// R8: opaque. The definition lives in CapTable.c, and this header is the only way in.
typedef struct CapTable CapTable;

// R1: _ on parameters. R19: the authority being exercised arrives as an argument.
[[nodiscard]] CapFault CapDerive(CapTable* _table, uint32_t _sourceSlot, uint32_t _rightsMask, uint32_t* _outSlot);

[[nodiscard]] CapFault CapRevoke(CapTable* _table, uint32_t _slot);
```

### Enforcement

| Rule | Enforced by |
|---|---|
| The naming table's casing and prefixes, R1, R3, R8 | [`.clang-tidy`](.clang-tidy), gated in CI over the whole tree |
| R2 affixes and `_t`, R7 file names and extensions, R11 spellings, §2 directory shape and include spelling | `Build/CheckTree.py`, gated in CI |
| Module words, R4, R5, R6, R9, R10 | Review. Check your own diff against the table before handing it back. |

**Neither checker exists yet** (§6). `.clang-tidy` is configured, and it gates the moment there is a compilation database to run it over. `Build/CheckTree.py` still has to be written, and until it is, the rules in its row are review's job and nobody else's. A rule nobody can run is a rule that rots, so writing that checker is early work rather than housekeeping.

---

## 2. Repository shape

The concrete component list is settled when the first component is created, and recorded here and in an ADR at that point. Until then, these are the standing constraints any layout has to satisfy. They follow from the architecture in `Design/Vision.md`.

**There are three layers, and a freestanding library below them all.**

- **The kernel** is the only privileged code. It provides capabilities, address spaces, threads, IPC, interrupt delivery and the mechanism for scheduling threads on CPUs (R12).
- **Services** are user-space processes: the Wasm runtime, the object store and the identity broker, and also the drivers, the network stack and the **placement scheduler**, which decides whether work runs on the device, at the edge or in the cloud. The kernel's thread scheduler and the placement scheduler are different things. Neither is ever just "the scheduler", in a name or in prose.
- **Apps** are signed Wasm components and nothing else. No app is native code.
- **The library** below them holds freestanding routines that know no layer. It is linked into the kernel and into services alike.

**The edges run one way, and a layer never reaches sideways.** Apps reach services through WIT interfaces, and services reach the kernel through system calls on capabilities. A service never links another service's code: services talk over IPC. User space never includes a kernel header. The system-call ABI is a separate, header-only component, and it is the one thing both sides include. An edge that only exists "for now" is still an edge, and it is the one that will be impossible to remove later.

**Components are top-level directories, flat, with one sanctioned subdirectory.** C source — headers and `.c` files alike — lives directly in its component's folder. **There is no `src/`, no `include/`**, and no other split of a component by file kind. This is not taste: `.clang-tidy`'s `HeaderFilterRegex` matches headers at exactly the depths described here, so **a header anywhere else is silently unchecked**, with no findings, no warning, and nobody noticing for months. The exception is architecture-specific code:

- **`<Component>/Arch/<Arch>/`** holds the C, assembly and linker scripts for one architecture: `Arch/X64/` today, and `Arch/Arm64/` when that port starts. Arch-neutral code never includes a header from inside an `Arch/` directory. It calls arch code through an arch-neutral header in the component folder, which every port implements. That is what keeps the arm64 port a port rather than a rewrite.
- **`<Component>Tests/`** is a top-level directory per test suite, flat like the rest.

**Includes are spelled from the repository root.** Write `#include "Kernel/CapTable.h"`, even from inside `Kernel/`. The root is the only include directory a build passes for project headers. That makes every edge in the tree greppable: a `#include "Kernel/…"` in a service is a layering violation you can see in the diff.

**The driver finds the sources; there is no file list to keep in step.** `Build/Build.py` compiles every `.c` and `.S` file in a component and in that component's `Arch/` directory for the target architecture. A file that should not be built does not belong in the tree. What links into what — the kernel image, each service, each test suite — is one table in the driver. A component that is missing from `.clang-tidy`'s `HeaderFilterRegex` is a component whose headers are unchecked, and `Build/CheckTree.py` compares the two.

**There is no vendored code, no package manager and no submodule.** See R14.

**Build output is never committed.** Everything a build writes goes under `Out/`, including generated source such as bindings written from a `.wit` file, which lives in `Out/` and never beside the source it came from. `.vs/`, editor state and QEMU logs are not committed either.

**`Design/`** holds `Vision.md`, the design documents that follow it, and `ADR/`.

---

## 3. Build and verify

**x86_64 is the first target, and aarch64 is planned.** The tree spells them `X64` and `Arm64` (R4). Only `X64` is built today. Code outside `Arch/X64/` does not assume x86. Everything assumes a 64-bit, little-endian machine — both targets are one — and asserts that with `static_assert` in exactly one place. Code outside `Arch/` does not assume a 4 KiB page, because arm64 can use 16 KiB or 64 KiB pages.

**The toolchain is LLVM 23.1.7, and only LLVM.** clang, ld.lld, llvm-objcopy, clang-format and clang-tidy all come from one release: the number in `LLVM_VERSION` in [`.github/workflows/build.yml`](.github/workflows/build.yml). On Windows, install `LLVM-23.1.7-win64.msi` from the LLVM GitHub release. On Linux, use `LLVM-23.1.7-Linux-X64.tar.xz` from the same release, which is what CI unpacks. There is no GCC, no MSVC, no Visual Studio project file, and no host C library in anything that boots. clang cross-compiles with `--target`, so one installation builds the kernel, the Wasm apps (`wasm32`) and the host tests. A newer LLVM on your machine is a different compiler: when it disagrees with CI, compare the version line first.

**The compiler settings are the settings.** Every unit compiles with these, in every configuration:

- `-std=c23`
- `-Wall -Wextra -Wpedantic -Wvla -Wwrite-strings -Werror`
- `-ffp-contract=off` (R17)

Everything that boots also compiles `-ffreestanding -nostdlib` (R13). If a build error tempts you to lower the language standard, drop `-Werror` or silence a warning, **stop and report instead.**

**Debug and Release differ in exactly two things:** `-O0` against `-O2`, and whether `NDEBUG` is defined. Both have debug information. The driver holds one flag list and a two-row table of what differs, and adding a third row is a decision (an ADR). **CI builds and tests both.** C compiles in seconds, and undefined behavior that only the optimizer exposes is the commonest Release-only kernel bug, so a Release nobody builds is not acceptable here.

**Build through the driver, never by hand.** `Build/Build.py` uses only the Python 3 standard library and behaves identically on Windows and Linux. It writes everything to `Out/<Arch>/<Config>/`, and it writes `Out/compile_commands.json`, which clangd and clang-tidy read. A clang command typed by hand produces an object built with flags nobody reviewed, and the next link picks it up as readily as a real one.

```powershell
python Build/Build.py                        # everything: X64, Debug
python Build/Build.py --config Release
python Build/Build.py test                   # host tests, then boot tests in QEMU
python Build/Build.py run                    # boot the image in QEMU, serial console on stdout
```

**The driver does not exist yet.** The commands above are the interface it must have when it is written, because CI calls it by those names.

**Run the tests.** There are two kinds:

- **Host tests.** Code that touches no hardware — the library, crypto, encodings, CRDT merges, capability derivation — is written so that it also compiles for the host. `<Component>Tests/` runs it there under `-fsanitize=address,undefined`. This is why architecture code is isolated: everything outside `Arch/` should be testable on the host. Windows supports AddressSanitizer but only part of UBSan, and CI, which runs on Linux, gets both.
- **Boot tests.** The driver boots a test image in QEMU, collects results over the serial port and exits through QEMU's `isa-debug-exit` device, all under a hard timeout. A hang is a failure, not a slow pass.
- **Fuzz targets.** Every parser of bytes that arrive from another machine or from storage — key events, capability tokens, manifests, changes, Wasm components, network packets — has a libFuzzer target (`-fsanitize=fuzzer`, which ships with LLVM) in its test suite, and the driver's `test` command runs each one for a bounded time. A parser is where untrusted input meets C, and a known-answer test only checks the inputs someone thought of.

**A runner that finds no tests reports failure.** An empty suite is worse than no suite: it is a green check mark over code nobody exercised. Every test suite ships a placeholder `SuiteSmoke` for exactly this reason; delete it when the first real test lands, and never before. The driver fails a suite that ran zero tests, and fails a boot test that produced no result line.

**Run the checkers before you push.** They are seconds of Python, and they are what CI runs:

```powershell
python Build/CheckFormat.py           # clang-format, whole tree. --fix rewrites the offenders
python Build/CheckTree.py             # tree shape, include spelling, R2/R7/R11
python Build/RunClangTidy.py          # reads Out/compile_commands.json, so build first
```

**A green build says nothing about whether it boots.** For anything that touches boot, paging, interrupts, thread scheduling, IPC or a driver, boot it in QEMU and read the serial output. Real hardware is a different claim again: QEMU is not a CPU, so say which one you ran on.

**Report what you actually did.** "Builds clean, not booted" and "builds and boots" are different claims. Never imply the second when you only did the first, and say which configurations you built.

QEMU and its UEFI firmware are development tools. They are not pinned, and CI prints the versions it got.

---

## 4. Layout and formatting

[`.clang-format`](.clang-format) is the authority for C layout: 2-space indent, 140 columns, Allman braces, pointer bound left, includes never reordered. [`.editorconfig`](.editorconfig) covers everything clang-format does not — line endings, UTF-8, final newline, trailing whitespace, and the non-C formats — and repeats the two numbers an editor needs before the first save.

**Line endings are LF, everywhere, on every machine.** [`.gitattributes`](.gitattributes) enforces it. CI runs on Linux, the toolchain does not care, and one answer per file is what keeps a whole-file diff from turning up inside a one-line change.

**This tree is formatted, and CI keeps it that way.** A whole-tree format check here is a no-op. Format what you write, and if the check fires, run `--fix` and commit the result rather than arguing with it.

- **Do not reformat what your task did not touch.** Because the check is green tree-wide, a drive-by reformat is pure churn that buries your actual change.
- **Include order is load-bearing and grouped by hand**, which is why `SortIncludes` is `Never`. A `.c` file includes its own header first, which proves that the header stands alone. Then come other project headers, then the compiler's freestanding headers. A header includes what it uses and nothing more. A formatter reordering these behind a change's back is a correctness risk, not a style preference.
- **A macro has one owner.** It is either passed by the build driver on the command line or `#define`d in exactly one header, and never both. `-Wmacro-redefined` under `-Werror` makes the collision fatal. Configuration macros — `NDEBUG`, the target architecture — belong to the driver.
- **Assembly is not formatted by clang-format.** Each architecture uses one assembler syntax, chosen with its first `.S` file and recorded as an ADR. Match the file you are editing.
- Do not silence a diagnostic with `#pragma clang diagnostic ignored` or a `-Wno-` flag to make a build pass. Fix the cause, or report it.

---

## 5. Rules for this codebase

**R12 — The kernel is mechanism, not policy.** It provides address spaces, threads, IPC, capabilities, interrupt delivery and the mechanism for scheduling threads, and nothing else. Drivers, storage, networking, identity, the Wasm runtime and the placement scheduler run in user space as services. A feature that "would be simpler in the kernel" is a feature that would run with full privilege and no isolation. The answer is no by default, and moving anything into the kernel is an ADR with the reason measured. Every kernel object is reached through a capability, and the kernel keeps no global name table that user space can look anything up in (R19).

**R13 — Everything that boots is freestanding C.** Compile with `-ffreestanding -nostdlib`, and include only the compiler's own freestanding headers — `<stddef.h>`, `<stdint.h>`, `<stdarg.h>`, `<limits.h>`, `<stdatomic.h>` and their kind — never a header from a C library. clang emits calls to `memcpy`, `memmove`, `memset` and `memcmp` even in freestanding mode, so the library provides those four under those names. They are the one exception to the naming table, and `.clang-tidy` names them. The kernel uses no floating-point or SIMD registers (`-mgeneral-regs-only`). On x86_64 it has no red zone (`-mno-red-zone`), because an interrupt would overwrite it. Other architecture flags, such as the code model and position independence, are decided with the boot design and recorded as an ADR. Host tests are the one place a C library is linked, and only into the test executable.

**R14 — No third-party code.** The C language and the LLVM toolchain, and nothing else. Everything that ends up in a boot image or a Wasm app is written here: the bootloader, the UEFI definitions, the routines a C library would otherwise provide, the Wasm runtime, the cryptography, the network stack and the drivers. This is the owner's decision, and it is deliberately strict. If you believe something is unavoidable, propose it in your report with what it buys and what it costs — do not add it. This is a closed list, not a high bar.

**It binds what goes into an image, not what a development tool needs.** QEMU, its UEFI firmware, Python and LLVM itself never ship, so a script under `Build/` or `Tools/` that needs a Python package does not reopen this rule. Third-party *content* — fonts, icons, sounds — is a different question, and it is the owner's: anything under a licence needs the owner's approval before it lands, with the licence text travelling with the bytes.

**Write from the specification, not from someone else's implementation.** Reading other implementations to understand a specification is how anyone learns one. Code transcribed from another implementation is still that implementation's code, under its licence, whatever its variables are called now.

**R15 — Cryptography is written here, and held to a higher bar than the rest.** R14 includes cryptography, by the owner's choice. Nothing here makes hand-written cryptography safe, but these rules make it checkable:

- **Algorithms are chosen by ADR**, from published and analyzed ones. There are no home-made constructions, and no home-made protocol where a published, analyzed one does the job.
- **Constant time.** No branch, loop bound or memory index depends on a secret. MACs, hashes and tags are compared with a constant-time comparison and never with `memcmp`. Review checks for this specifically.
- **Known answers first.** Before anything calls new cryptographic code, the host suite runs it against the specification's own published test vectors. It also runs negative tests: a tampered ciphertext, a wrong key and a truncated tag must all be rejected.
- **Secrets are wiped** with a wipe the optimizer cannot remove — the library's equivalent of C23's `memset_explicit` — as soon as they are no longer needed.
- **Randomness comes from the kernel's CSPRNG**, and never from a timestamp, a counter or an address.
- **Cryptography is its own component**, small and depending on nothing but the library, so that it can be audited as one unit.

Code that only its author has reviewed is not yet trusted with a real secret.

**R16 — Memory is explicit.** The kernel has no general-purpose heap — no `kmalloc` — until an ADR says how kernel memory is accounted to whoever caused it to be used. Unaccounted kernel memory is a denial of service waiting for an agent with a budget. Kernel stacks are small and fixed, so there is no recursion in the kernel and no VLA anywhere (`-Wvla`). In services, every allocation has an owner and a bound. How services allocate, and any pool, slab or arena, is decided by ADR.

**R17 — The floating-point model and instruction set are stated, not inherited.** Every unit compiles with `-ffp-contract=off`. clang's default for C contracts `a*b+c` into an FMA within a statement, which changes float results — and arm64 always has FMA while baseline x86_64 does not, so the same code would give two answers on the two targets. Do not use `-ffast-math` or any of its parts. User space targets the x86-64 baseline (`-march=x86-64`), stated explicitly, until an ADR raises it. CI boots on QEMU's default CPU model, so the floor cannot rise past that without someone noticing. The kernel has no floating point at all (R13).

**R18 — A string you do not write is `const`.** In C a string literal has type `char[N]`, but writing to one is undefined behavior. `-Wwrite-strings` gives literals the type `const char[N]`, so the compiler catches what the language would not. The fix is `const` on the signature, never a cast at the call site. In our images literals live in read-only pages, so a write is a page fault — and in the kernel, a panic.

### Rules with a design source

`Design/Vision.md` constrains how the code is *shaped*, not only what it does. The rules below each cite the characteristic they come from. When a design document settles more, its rules are written here as the next free number, without renumbering anything above. Do not invent a rule, and do not import one from another tree: a rule with no source behind it is a rule nobody can settle an argument with.

**R19 — No ambient authority.** *(Vision: Identity.)* There is no UID, no "current user", no root, and no global namespace that grants access by name. A function that acts on something takes the capability for it as a parameter. It never finds its authority in a global, in thread-local state, or in a lookup by path or name. This applies to system calls (which take capability slots), to IPC requests (which carry the capability they exercise) and to every interface offered to apps. Checking a principal against a list is an ACL, which is the design this system replaces. Anything that can be delegated must be revocable: a capability with no revocation path is a defect.

**R20 — The network is in the signature.** *(Vision: Failure.)* An operation that may leave the machine, or that waits on something that may, never looks like a local call. It takes a deadline, with the unit in its name (R6), and returns a status that tells the caller which *kind* of failure happened. A timeout, an unreachable peer, an answer from a principal not trusted for this question and a conflicting write are different events, and a caller handles them differently. No call that crosses a machine boundary blocks without a deadline. A value that came from another principal says so — in its type, or in a status beside it — until it has been verified. An API never launders a peer's answer into a local fact.

**R21 — Replicated logic is deterministic, and its consistency is declared.** *(Vision: State. Design: [Objects.md](Design/Objects.md#consistency).)* Every replicated object declares, when it is created, how it reconciles: merge (a CRDT), decided by one device, or single writer. The key-event log has rules of its own. Nothing ever gets last-writer-wins by accident. Code that must give the same answer on every replica — merge functions, the rules that judge the key-event log, canonical encodings, content hashing and anything that is signed — follows these rules:

- No `float` where an integer will do. Hold a fraction as an integer count of a stated unit, and say so in the name (R6).
- No iteration whose order depends on addresses, hashes or allocation.
- No wall-clock time. Use logical clocks; wall time enters at one seam, as data.
- No randomness except from the inputs.
- Fixed-width integers and explicitly little-endian encoding.
- Exactly one canonical encoding per type, so that the same object hashes the same everywhere. Never hash or sign a struct's memory: its padding bytes are not part of the value.
- No undefined or implementation-defined behavior: no signed overflow, no out-of-range shifts, no uninitialized bytes.

**R22 — A remote write is safe to retry, and a caller names the evidence it needs.** *(Design: [Failure.md](Design/Failure.md).)* The outcomes an operation can return are the fixed set in Failure.md, and each states whether its effect is none, done or unknown: an interface may attach its own typed detail to one, and never adds a kind of its own.

- **One intent per logical action.** Every write that may leave the machine belongs to an intent ID, created for the action — not the attempt — and stored durably before anything is sent. The intent records the caller, the operation and a fingerprint of the request; the same ID with different contents is rejected.
- **The receiver commits the effect and the intent record in one durable step**, recognizes the intent after a restart, and re-checks the caller's authority before returning a stored result.
- **Retries happen only within the receiver's stated retention.** Within it, *timed out* means "outcome unknown, retry is safe"; never "it failed". Past it, the outcome is *unknown, needs checking*.
- **A retry goes to the receiver the request was sent to.** Where several machines could answer, another one is tried only after *unreachable*, which promises that nothing was sent.
- **An intent made while serving another is derived from it** — from the parent intent and the position of the call — and never made up fresh, so work that runs twice asks for the same things under the same IDs. A change to a merge object needs no intent: it is named by its hash.
- **An outside system keeps that promise only as far as it says it does.** An interface to one declares whether it honors an idempotency key, with its scope and retention, and how to look an outcome up. When it can't guarantee a retry, a timed-out call is looked up or put to the owner — never resubmitted automatically.
- **Only operations an interface declares free of side effects are reads.** Everything else is a write.
- **A call made on behalf of another passes on what is left of the caller's deadline**, not a fresh one.
- **A call that may run on untrusted compute states the evidence it requires**, a result whose evidence falls short is never returned, and a result that qualifies is still only committed by a device of the owner's.

**R23 — Data leaves only through the egress check.** *(Design: [Execution.md](Design/Execution.md#egress).)* No code path sends bytes derived from the owner's objects off the owner's devices — to untrusted compute, a cloud model, an outside system or a log shipped elsewhere — except through the identity broker's egress check, made at the moment of sending. Derived data carries the strictest sensitivity of what it was derived from, including summaries, prompts, logs and diagnostics. The check goes by the instance: an instance is as sensitive as the most sensitive thing it was handed when it started, the runtime sets that label, and no interface lets an app lower it. Placement is a plan, not the protection: a component that decides where to run never thereby decides what may leave. The off-site backup is not an exception: it passes the same check under a rule of its own — only to the storage nodes the owner named, and only as ciphertext, signed metadata and the locked recovery key.

**R24 — Machines talk in the NeuronOS protocol over UDP, and in nothing else.** *(Vision: [scope of the first design](Design/Vision.md#scope-of-the-first-design).)* No image implements TCP, TLS or HTTP, and no code path sends to, or accepts from, anything that does not speak the NeuronOS protocol. The one exception is what IP itself needs in order to work on a link — ARP, neighbor discovery and ICMP. An outside system, a cloud model and cloud storage are out of the first design: where a test or a scenario needs one, it is a mock that speaks the NeuronOS protocol. Reaching anything else is a design decision, not an implementation detail — it is never added as a convenience.

**R25 — Authority is judged from the log, not from the clock or the order of arrival.** *(Design: [Identity.md](Design/Identity.md#held-for-review).)* Whether a change or an event is admitted is a function of the key-event log and of the change itself: its signer, the number its signer gave it, and the log position it cites. It never depends on when the change arrived, on which device saw it first, or on a wall clock, so two devices holding the same log and the same changes always admit the same ones. A device's own authority is its membership in the log and does not expire; only delegated authority — to an agent, to an active object, a hosting or an export decision — carries an expiry, and expiry is checked where a call is received, never inside replicated logic (R21).

**R26 and up are reserved** for rules from design documents still to come.

---

## 6. Working rules

**Stay in scope.** Do what the task asks. Adjacent code that offends you is not part of the task — note it in your report and move on. Unrequested "while I was in there" changes are the main way a young tree acquires regressions it cannot bisect.

**Record decisions as ADRs.** An engineering decision goes in `Design/ADR/` as one file per decision, numbered in order from `ADR-001-<slug>.md`. That covers a boot protocol, an on-disk or on-wire format, a system call, a subsystem's shape, the choice of a cryptographic algorithm, or an exception to a rule here. Each ADR states the context, the decision and what it forecloses, and lands in the same commit as the change that implements it. Figures in an ADR are measured, not estimated — if you quote one, say how you measured it. A decision nobody wrote down gets re-litigated every few months by whoever forgot it.

**Write the tooling early.** `Build/Build.py`, `Build/CheckFormat.py`, `Build/CheckTree.py` and `Build/RunClangTidy.py` are what §1, §2 and §3 lean on, and **none of them exists yet.** Until each one lands, the rules it would enforce are review's job — which is exactly why they are early work rather than housekeeping.

**What CI runs.** [`.github/workflows/build.yml`](.github/workflows/build.yml) runs one Linux job on the pinned LLVM, with a leg each for **X64 Debug and X64 Release**. Each leg checks the tree shape, builds, and runs the host and boot tests. The Debug leg also checks formatting and runs clang-tidy, neither of which depends on the configuration.

**Every step that has something to run blocks, and a step whose input does not exist yet is skipped, not faked.** Each gate is guarded on the file it needs — the checker script, or the build driver — so the workflow is honest about today's empty tree and starts gating the moment that file lands. The guards are the only concession: nothing is `continue-on-error`, and a script that exists and fails still fails the build. Remove a guard once its input is permanently there, not before, and never add one to get past a red build.

**Windows is a development host, not a CI host.** The driver and the checkers have to work there, and nothing in CI proves that they do. If they drift, add a Windows job rather than a workaround.

**Commits and PRs.** Branch off `main`, and make small, focused commits whose imperative subject describes the change, not the process. One change per PR. CI must be green. Never commit build output, `Out/`, `.vs/` or editor state.

---

## 7. Before you hand work back

- [ ] Naming conforms to §1: module word first, `_` on parameters, `g_` on statics, plain fields, `UPPER_CASE` constants, `PascalCase` enumerators that start with their type's name, and no `I`/`C`/`Base`/`_t` affixes.
- [ ] Only the lines the task required were changed: no reformatting, no drive-by fixes.
- [ ] Includes are spelled from the root, and nothing reaches across a layer (§2).
- [ ] A new component was added to the driver's table **and** `.clang-tidy`'s `HeaderFilterRegex`, or the change adds none.
- [ ] No compiler flag in §3 was changed or dropped, and no warning was silenced.
- [ ] Debug and Release still differ in exactly two things.
- [ ] No third-party code (R14). Cryptography meets R15, including the known-answer tests.
- [ ] Anything that may cross the network travels in the NeuronOS protocol over UDP (R24), takes a deadline and reports the kind of failure (R20); a remote write belongs to a durable intent, and an untrusted-compute call names the evidence it requires (R22); nothing leaves the owner's devices except through the egress check (R23). Replicated logic is deterministic (R21), and what it admits is judged from the log alone (R25).
- [ ] Every new parser of bytes from another machine or from storage has a fuzz target (§3).
- [ ] The checkers pass — or, for one not yet written, the report says which and why.
- [ ] It builds X64 in both Debug and Release, and every test suite runs and passes.
- [ ] If it touches boot, paging, interrupts, scheduling, IPC or a driver, it was **booted**, not just built.
- [ ] `Design/ADR/` has a new file if the change *was* a decision.
- [ ] Your report states plainly what you verified, what you assumed, and any rule here you had to bend.
