# ADR-027 — Building an app in the solution

**Status:** accepted by the owner, 2026-12-20, as written. The owner chose that the first app is
`Apps/Hello` and is built but not run outside the tests, that each app is a project of its own, and
that apps are built on x64 only, and then accepted the rest.

## Context

AGENTS.md §3 says that the solution builds the compiler first and then every app with it, that MSVC
never produces what an app ships as, and that how an app's build is attached to the solution is
settled with the first app, as an ADR. Until now nothing in the solution ran ncc. The compiler tests
compile `Apps/CompilerTests` inside `NccCoreTests` (ADR-015), and `Build/RunFuzz.py` compiles the same
programs with the `Ncc.exe` a build made (ADR-022). Stage 3 finished the language the design offers
([Compiler.md](../Compiler.md#the-stages)), so an app is now a thing worth building.

The rules the answer has to fit:

- **The solution is the build.** There is no build script, and a developer builds, debugs and runs
  everything from Visual Studio (§3).
- **No third-party code, and that includes the build.** MSBuild's project types for a project that
  compiles nothing come as NuGet packages, which R14 rules out. What a `.vcxproj` gets from Visual
  Studio itself, a Utility project, is what is left.
- **ARM64 is cross-compiled** (ADR-016). In the ARM64 configuration the solution builds an ARM64
  `Ncc.exe`, which can't run on the x64 machine doing the build.
- **Ncc is built in Debug and Release only.** An application has no `Asan`, and nothing but a library
  and a fuzz target has `Fuzz` (ADR-013, ADR-022).
- **A component is the same bytes on every processor**, because P-code is ([Components.md](../Components.md)).

## Decision

- **The first app is `Apps/Hello`** *(owner)*. It prints one line and returns 0. It exists to settle the
  shape of the build before a real app needs it. When it was added nothing outside the tests ran a
  component, because the runtime service didn't exist, so `NccCoreTests` compiles `Apps/Hello/Hello.c`
  with the library, runs it on the interpreter and holds it to what its leading comment says it prints.
  The comment has the form a compiler test's has, so the suite reads it with the same function. Hello is
  not a compiler test: it is not in `Apps/CompilerTests`, and the reference compiler does not build it.
- **Each app is a project of its own** *(owner)*: `Apps/<Name>/<Name>.vcxproj` and its `.filters`, beside
  the app's C. It is a Utility project, so MSVC compiles nothing in it.
  - **Its sources are `None` items.** Visual Studio shows `.c` and `.h` files listed this way and
    compiles none of them. A `ClCompile` item would hand them to MSVC.
  - **It references `Tools/Ncc`, and nothing else.** The reference carries
    `ReferenceOutputAssembly` and `LinkLibraryDependencies` as false: it orders the build and links
    nothing. An app's C links nothing of NeuronCore. It reaches NeuronCore through the interfaces
    in `Apps/Nc`.
  - **One target, `NccComponent`, runs after `Build`.** It depends on `ResolveProjectReferences`, so
    Ncc is built first even under `/m`. It then runs the `Ncc.exe` of the same configuration from
    `$(OutDir)`. Its inputs are the app's files, the library's `.c` files, every header under `Apps/`
    and `Ncc.exe` itself, so a change to any of them builds the app again. Its output is
    `$(OutDir)<Name>.component`, for example `x64\Debug\Hello.component`. It adds that file to
    `FileWrites`, so Clean and Rebuild remove it.
  - **ncc is run as the tests run it.** The working directory is the repository's root, each file is
    named from there with `/`, and the order is the app's `.c` files, then the library's, with
    `-I Apps/Libc -I Apps`. A file's name reaches the component, through `__FILE__` in an assertion
    for example, so naming from the root keeps the bytes the same wherever the tree is checked out.
- **Apps are built on x64 only** *(owner)*. The solution maps an app to x64 on ARM64 and builds it in
  neither `Debug|ARM64` nor `Release|ARM64`. Nothing is lost, because the component is the same bytes.
  `Asan` and `Fuzz` map an app to Debug and build it in neither, because neither builds an Ncc to run.
  The apps are the first projects with no ARM64 build, and `NeuronCore.slnx` says so where it lists
  the rules.
- **`Build/CheckProjectFiles.py` knows a third kind of project, the app.** It is any project under
  `Apps/`, and it is held to the following:
  - Debug and Release on x64 alone, `Utility` on `v145`, no `ClCompile`, `ClInclude` or `Link`, and
    at least one `.c` among its `None` items.
  - One project reference, to Ncc.
  - `OutDir` anchored on `$(SolutionDir)`.
  - Its files registered as `None` items in both the project and the filters.
  - It is exempt from what only C++ needs: the include spelling, `HeaderFilterRegex`, and R7, R2 and
    R11 as C++. The `Apps` rule holds an app's files to R7, R2 and R11 as C, as it already did.
  - Every directory in `Apps/` is either one of the three that belong to no project (`Nc`, `Libc`,
    `CompilerTests`) or an app with a project of its own. Only an app's directory may hold anything
    but `.c` and `.h`, and then only its own `.vcxproj` and `.filters`.
- **A test program is compiled with the library's `.c` files and no other.** The suite used to compile
  every `.c` under `Apps/` except the compiler tests' programs. An app has a `main` of its own, so
  the suite now compiles only `Apps/Libc`'s `.c` files and offers every header under `Apps/`, as ncc
  offers every header under an include directory.
- **CI checks that every app built its component.** After the solution builds in Debug|x64, a step
  fails when an app has no `x64\Debug\<Name>.component`. A Utility project whose target never ran
  builds green and writes nothing, the same trap as a test suite with no tests (AGENTS.md §3).
- **The target is in `Build/App.targets`, which every app's project imports last.** An app's project says
  what the app is made of, and nothing of how it is built. The checker holds each to that import and to
  no target of its own. With one app the target stood in its project. The apps that followed copied it,
  and five had a copy each before it was moved. A change to the file builds every app again.

## Consequences

- **AGENTS.md §2 changes:** `Apps/` is no longer a place with no project. The tree diagram, the
  `Apps/<Name>/` bullet and §3's sentence on how an app is attached now point here.
- **A component's memory and stack are ncc's defaults.** Compiler.md's third open point settled that a
  build states them as options to the core, taken from ncc's command line. ncc's front takes no such
  option yet, so when it does, they become properties of the app's project, passed by `NccComponent`.
- **Every app compiles the whole library from its C**, because there is no format for a compiled
  library. ncc keeps only the functions an app reaches, so the cost is time and not size.
  `Hello.component` is 2,399 bytes. That was measured on Linux with ncc's front built by g++ against
  this tree, running the project's command line, and two runs gave the same bytes.
- **A change to any header under `Apps/` builds every app again.** That includes a compiler test's
  header. The inputs are coarse on purpose: a list narrower than ncc's include directories could
  miss a header that ncc reads.
- **ncc's errors were not in MSBuild's canonical form** when this was written. They are since
  [ADR-028](ADR-028-several-errors-from-one-compile.md).
- **Debug and Release build the same component.** Each uses the `Ncc.exe` of its own configuration,
  and nothing checks that the two give the same bytes. A Release build of the solution is now also
  the first time Release's ncc runs anywhere.
- **What this forecloses:**
  - An app built by a script beside the solution.
  - An app's C compiled by MSVC for any purpose.
  - Apps as items of one project shared by every app.
  - A component built in an ARM64 configuration.
  - A signed manifest and installing are not part of it: there is no signature in a component
    ([Components.md](../Components.md)), and a manifest is designed with installing.

## How it was checked

In a Linux container, which has no MSBuild ([AGENTS.md §3](../../AGENTS.md#3-build-and-verify)):

- `CheckProjectFiles.py` passes on the tree with Hello in it. Each of the following gives the one
  finding meant for it:
  - a directory in `Apps/` with no project;
  - an unregistered `.c` file in an app;
  - a file of another kind in an app;
  - a project file in `Libc`;
  - a `ClCompile` item in an app;
  - an app built in `Debug|ARM64`.
- `NccCoreTests` runs 725 tests with 0 failures, `HelloRunsAsItsFileSays` among them.
- The command line `NccComponent` runs, with ncc's front built by g++, writes `Hello.component`, and
  writes it again with the same bytes.
- The project's MSBuild has not run here. The Windows CI job's solution build is its first build, and
  the step above is what shows that the target ran.
