# ADR-013 — The suites under AddressSanitizer

**Status:** accepted by the owner, 2026-12-19: that a third configuration, `Asan`, is tried for
the test suites, that CI runs it, and that this record is written from what the trial showed. The
rest follows from the trial and was confirmed by the owner, as written, on 2026-12-22.
[ADR-141](ADR-141-crypto-is-optimized-in-debug-and-asan.md) has since had `Crypto` optimized in
`Asan`, with one more run of its suite on an unoptimized one.

## Context

AGENTS.md §3 left open whether the unit suites run under AddressSanitizer, and as what
configuration, until there was evidence that it works under `vstest.console.exe`. MSVC has
AddressSanitizer and no other sanitizer, and the code that must have no undefined behavior —
the verifier, the interpreter, the encodings — reads and writes buffers whose sizes came from
somewhere else. An out-of-bounds access there is the defect that matters most and is the one
AddressSanitizer finds.

Microsoft documents three things that bore on the trial. `/fsanitize=address` does not combine
with `/RTC`, incremental linking or Edit and Continue (`/ZI`). Its runtime is a DLL beside the
compiler, not in System32. And a process that is only partly sanitized, which a suite inside
vstest's test host is, may misreport or crash. Only a run could say which of these bit.

## Decision

- **`Asan|x64` is a third configuration**, beside Debug and Release. It is Debug with
  `EnableASAN`, and it differs from Debug in exactly what the sanitizer needs and nothing else:
  `EnableASAN` is `true`, `LinkIncremental` is `false`, `BasicRuntimeChecks` is `Default`, and
  `DebugInformationFormat` is `ProgramDatabase` rather than Edit and Continue.
  `Build/CheckProjectFiles.py` holds those four as `SANITIZER_SETTINGS` and fails a project
  whose `Asan` drifts from its Debug on anything else, or that turns the sanitizer on in Debug
  or Release.
- **It is for the suites, so every library they link carries it too.** A suite whose library
  is not instrumented tests its own code and nothing else. Every library and every suite has it. The
  applications, such as `Pasm` and `Ncc`, do not: in the solution's `Asan` each is mapped to its
  Debug and not built. (The trial below ran before `NccCore` landed, with six suites.)
- **CI runs it as a job of its own**, `Asan|x64`, beside the Debug job, and since then as three,
  each with a part of the suites: it builds in `Asan` and runs each suite on its own through
  `vstest.console.exe`, so that the job names the suite a report came from. The checkers do not run
  in it.
- **The `Asan` job builds one project at a time** (`/m:1`). For a unit-test project, MSBuild
  copies the sanitizer's runtime DLL into the output directory (`CopyAsanBinariesToOutDir`,
  which `Microsoft.Cpp.UnitTest.props` sets). All six suites share one output directory, so in
  a parallel build they copy the same file at once, and the copy that loses retries with warning
  MSB3026. The job builds with `/warnaserror`, so that warning failed it. Building serially is
  the fix that turns nothing off, and the copy is kept: it is what lets a suite load the runtime,
  which is on no `PATH` the test host has.

## What the trial showed

Measured on CI's `windows-2025-vs2026` runner, MSVC 14.52.37025, 2026-12-19:

| Run | What changed | Asan job |
|---|---|---|
| 50519720242 | The configuration, built with `/m` | Failed in the build: MSB3026 on `clang_rt.asan_dynamic-x86_64.dll`, two suites copying it at once |
| 50520524052 | Built with `/m:1` | Green: 587 of 587 tests passed, in six suites |
| 50521123674 | A test that reads one byte past an 8-byte `new[]` block, added for the run only | AddressSanitizer reported `heap-buffer-overflow`, `READ of size 1`, with the test's file and line for the read and for the allocation, and aborted. vstest exited non-zero, the job named `CoreLibraryTests.dll` and failed, and the other five suites still ran and passed |
| 50521650804 | The canary gone, and the step that put the runtime's directory on the `PATH` dropped | Green: 587 of 587. Each suite loads the runtime from the copy beside it |

Times from the last run, read from the job logs against the Debug job of the same run: building
took 40 s serially against Debug's 33 s in parallel, and the six suites took 2 min 18 s against
1 min 34 s, of which about 55 s is vstest starting before the first suite. The whole job took
3 min 10 s; the Debug job, which also runs clang-tidy, 3 min 22 s. The two run side by side, so
`Asan` adds no time to the pipeline today. Times on a shared runner vary from run to run: in
50520524052 the same build took 58 s.

None of Microsoft's warnings about a partly sanitized process showed up: nothing was misreported
in the green run, and nothing crashed but the canary.

## What this forecloses

- **A finding stops its suite.** AddressSanitizer ends the process at the first report, so the
  rest of that suite does not run and leaves no result file. The job still fails and names the
  suite; the report is in the log.
- **Building and running `Asan` from Visual Studio is untried.** CI is the evidence. The IDE
  builds projects in parallel, so the runtime's copy may show there as warning MSB3026 and a
  retry. Whoever first runs the suites from Test Explorer in `Asan` says what happened.
- **`Asan` is x64 only.** ARM64 has Debug and Release
  ([ADR-139](ADR-139-arm64-is-built-and-run.md)); a sanitized ARM64 build that CI never runs would
  be offered without anyone knowing it works.
- **Other sanitizers.** MSVC has none. Undefined behavior other than a bad memory access is
  still caught by how the code is written and by tests of the edges (AGENTS.md §3).
- **A fourth configuration** — the fuzz targets' — is its own decision,
  [ADR-022](ADR-022-fuzzing-the-component-reader.md).
