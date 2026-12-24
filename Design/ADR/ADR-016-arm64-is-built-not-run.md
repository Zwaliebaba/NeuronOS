# ADR-016 — ARM64 is built, and not run

**Status:** accepted by the owner, 2026-12-19: that every project builds for ARM64 as well as
x64, that CI builds and runs x64 only, that `Asan` stays x64 only, and that the ARM64 settings
sit beside the x64 ones in each project file. A CI job that compiled Debug|ARM64 was tried and
then dropped by the owner's decision of 2026-12-20: ARM64 is built on the owner's machine when
it is needed. [ADR-139](ADR-139-arm64-is-built-and-run.md) replaces two parts of this, 2026-12-23: CI builds ARM64
now, and what can differ by processor runs there.

**Replaced in part, 2026-12-23, by [ADR-139](ADR-139-arm64-is-built-and-run.md):** CI builds and runs ARM64. What this
ADR says of CI not building ARM64, and of nothing having run there, is history. The rest stands.

## Context

AGENTS.md §3 said x64 was the only processor and forbade ARM64 configurations. The owner wants
the tree to build for ARM64 on Windows too. CI should still run on x64 alone.

An x64 machine cannot run ARM64 code. Whatever is built for ARM64 on one can only be compiled
and checked, never tested. So the question is how much of ARM64 can be held without running it, and
how to say plainly what isn't held.

Where the two processors differ in a way this code can see, the design already decided the
answer, so the interpreter does not depend on the processor:

- **A result that is not a number has one bit pattern** ([Components.md](../Components.md)).
  arm64 produces it by itself, and on x86-64 the interpreter rewrites what the processor gives.
- **Converting a floating-point number to an integer saturates**, and the interpreter checks the
  range itself rather than relying on what the conversion instruction does.
- **Contraction.** AGENTS.md R17 rules out FMA contraction because arm64 always has FMA and
  baseline x64 doesn't. Microsoft documents that since Visual Studio 2022, `/fp:precise`
  generates no contractions on any target; only `/fp:contract` or `/fp:fast` enables them.
  Every project states `/fp:precise`, and the checker already refuses anything else.
- **The baseline.** Without an `/arch` switch, MSVC targets SSE2 on x64 and Armv8.0-A on ARM64
  (Microsoft's `/arch` pages). R17's "no `/arch` switch" therefore names a baseline on each
  processor, and it is the same rule on both.

## Decision

- **Every project but an app's ([ADR-027](ADR-027-building-an-app.md)) has `Debug|ARM64` and
  `Release|ARM64`** beside `Debug|x64` and `Release|x64`. Each configuration on ARM64 is the same
  configuration on x64, setting for setting.
  - The ARM64 blocks are copies of the x64 blocks under their own `Configuration|Platform`
    condition, as the Visual Studio wizard writes them. The shared, unconditioned block of
    settings stays as it was.
  - `Build/CheckProjectFiles.py` compares every property and every item setting of each ARM64
    configuration with its x64 counterpart and reports any difference, citing this ADR. The
    shape rules (v145, C++23, `/W4 /WX`, `/sdl`, `/fp:precise`, no `/arch`, the precompiled
    header, the include path) apply to the ARM64 configurations as they do to the x64 ones.
- **`Asan` stays x64 only** (ADR-013). In the solution, `Asan|ARM64` maps each project that has
  `Asan` to its `Debug` and doesn't build it. A project without `Asan` keeps its `Asan|*` rule.
  The checker requires both rules.
- **Build output goes to `ARM64\<Configuration>\`** at the repository root. Intermediates go to
  each project's own `ARM64\` folder, which is ignored like `x64\`.
- **CI does not build ARM64** (owner decision, 2026-12-20). ARM64 is built on the owner's
  machine, from Visual Studio or with `msbuild /p:Platform=ARM64`, when it is needed. What
  stands in for it in CI is the platform alignment rule above, as it stands in for Release
  (AGENTS.md §6). It holds the settings and not the code: code that compiles only for x64 shows
  first in the next ARM64 build.
- **No code is written for one processor.** When this was written nothing named `_M_ARM64` or
  `_M_X64`; since [ADR-139](ADR-139-arm64-is-built-and-run.md) only the timing and step tests of
  `CryptoTests` do. Code that must would be an ADR ([Platform.md](../Platform.md)).
  `CoreLibrary/Machine.h` asserts a 64-bit little-endian machine, and ARM64 Windows is one.

## Trial

Before it was dropped, a CI job cross-compiled the tree for ARM64 on the `windows-2025-vs2026`
image, with toolset v145 and `/warnaserror`, and then read the machine field of every executable
and suite it built. The first run, 50543032521:

- **Build:** Debug|ARM64 cross-compiled with no warnings in 48 s. The whole job took about a
  minute.
- **Machine check:** all seven suites, `Pasm.exe` and `Ncc.exe` reported machine `0xAA64`.
- **Runner:** the runner image needed nothing added. MSVC's ARM64 tools and the ARM64 unit-test
  library are already on it.
- **Release:** a one-off run, 50543611131, set both Windows jobs to Release for this record
  alone; the workflow was not changed. Release|ARM64 cross-compiled with no warnings in 1 min
  52 s, and its nine images were `0xAA64`. Release|x64 built in 1 min 41 s, and its suites
  passed 1,100 of 1,100 tests, the same count as Debug|x64 in 50543032521.

## What this forecloses

- **The suites have never run on ARM64.** The following are designed and not tested:
  - that the interpreter gives the same results on both processors;
  - that the one pattern for not-a-number comes out of arm64 unaided;
  - that every conversion saturates the same way;
  - that encodings are byte-identical on both ([Objects.md](../Objects.md) asks for that check
    before any replicated encoding is trusted).

  Running ARM64 is a later decision. GitHub offers an ARM64 Windows runner for a public
  repository, and whether its image carries toolset v145 is untried. Until a run exists,
  nothing may claim that ARM64 works.
- **No `Asan` on ARM64.** A sanitized build that nothing runs would be offered without anyone
  knowing that it works.
- **No ARM64EC, no Win32, no x86, no ARM.** Each would be a decision of its own.
- **No raised floor on either processor.** An `/arch` switch on ARM64 is refused like one on
  x64 (R17), and raising either floor is an ADR.
