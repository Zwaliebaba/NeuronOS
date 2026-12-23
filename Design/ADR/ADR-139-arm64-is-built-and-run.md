# ADR-139 — ARM64 is built and run

**Status:** accepted by the owner, 2026-12-23, by a decision card in the project: the second machine of the two-machine
test runs natively on ARM64, with an ARM64 CI job. It replaces the parts of [ADR-016](ADR-016-arm64-is-built-not-run.md)
that say CI does not build ARM64 and that nothing runs there. The rest of ADR-016 stands.

## Context

The owner's second machine for the two-machine test is an ARM64 PC. The x64 programs did not work there under Windows's
emulation: the launcher ran, and every confined service ended with `0xC0000017` while Windows was still loading it. The
launcher sets no mitigation policy; which part of the confinement emulation trips over is not known, and nothing was
loosened to find out. Confinement on ARM64 is the same as on x64.

## Decision

- **CI has one ARM64 job**, `Debug|ARM64` on `windows-11-vs2026-arm`. It builds the tree, checks that the ARM64 ncc makes
  the same bytes from each app as the x64 ncc, runs the suites whose result can differ by processor (`CryptoTests`,
  `EncodingTests`, `IpcTests`, `MergeTests`, `NccCoreTests`, `PlatformTests`, `RuntimeTests`, `SessionTests`,
  `SystemTests`), the demonstrator, the two-machine rehearsal, and `CryptoTests` in Release. The other suites hold logic
  that does not depend on the processor and run on x64.
- **`Asan` and `Fuzz` stay on x64.** No sanitizer runs on ARM64.
- **Apps are still built for x64 alone** ([ADR-027](ADR-027-building-an-app.md)). Their components are the same bytes,
  and the ARM64 package takes them from the x64 build.
- **The two-machine package for ARM64 is made on an x64 PC** (`PrepareInstallations.py --arm64`), with the same
  installations as the x64 one and Visual Studio's and the SDK's ARM64 debug runtime. Those libraries may be copied only
  to one's own machines, so no CI job publishes a package.
- **The first code that names a processor** is `Tests/CryptoTests/TimingTests.cpp`: the counter it reads is the
  time-stamp counter on x64 and `CNTVCT_EL0` on ARM64.

## The first run

The job's first run (GitHub Actions run 51440757425, `windows-11-vs2026-arm`) built the tree and ran it with no change to
any source that ships: the ARM64 ncc made the four apps' components byte for byte as the x64 ncc did, the 1,882 tests of
the nine suites passed, the demonstrator passed, and `CryptoTests` passed in Release, 175 of 175. In the timing tests the
comparison that stops early was seen (|t| over 4,300), so the counter resolves enough, and no primitive's |t| was over
2.3. The two-machine rehearsal failed on its own time limit: it gave a part 60 s to start, and
on this runner the part's firewall rules alone take about that.

## Memory order

ARM64 lets a processor see another's writes in an order x64 would not. Code that relies on x64's order would build and
usually pass. The product sources outside `Tests/` were searched for atomics, fences, interlocked operations, `volatile`
and shared memory. There are no atomics, no fences, no interlocked operations and no memory shared between processes.
`Ipc` moves bytes through named pipes, and the threads of the Windows port meet at `SRWLOCK`s, completion ports and
waits, each of which orders memory on both processors. The one `volatile` is `Crypto/SecureWipe.cpp`, which keeps a write
from being removed and orders nothing between threads.

## What is not shown on ARM64

- **[ADR-101](ADR-101-wiping-and-constant-time-are-checked-on-the-built-code.md)'s results on constant time are x64's.**
  The step tests (`SecretStepsTests.cpp`, `StepRecorder.cpp`) use x64's trap flag and are not built for ARM64. The timing
  tests run there, on another counter and another processor. A green run is not the x64 result carried over. Nothing on
  ARM64 protects real secrets until this is closed.
- The exception for HKDF on AMD family 19h is for that processor alone. A timing failure on ARM64 fails.
- The CI runner is one ARM64 processor. The owner's PC is another.
