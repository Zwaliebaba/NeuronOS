# ADR-150 — A quick check for each change, and the slow ones every night

**Status:** decision 5, that the slow checks run every night on `main`, was taken by the owner on 2026-12-26, by a decision
card in the project. The rest is how it is done, and is not yet reviewed by the owner. It changes when the jobs of
[ADR-013](ADR-013-the-suites-under-addresssanitizer.md), [ADR-022](ADR-022-fuzzing-the-component-reader.md),
[ADR-139](ADR-139-arm64-is-built-and-run.md) and [ADR-141](ADR-141-crypto-is-optimized-in-debug-and-asan.md) run.

## Context

A run took about two hours, of which 63 to 81 minutes were `BrokerCoreTests` under AddressSanitizer. Building took 6 to 13
minutes a job. The times are those of the steps of runs 51851811099 and 51884325761, 2026-12-25 and 26.

- **vstest runs the tests of one DLL one after another.** The runner has two cores that show as four processors, and
  about one of the four was in use.
- **A run was eleven jobs.** About twenty run at once, so of the runs that came in together each waited 15 to 30 minutes.
- **The same files were tested again.** Every merge starts a run on `main`, mostly on the files the pull request had just
  passed with. A commit of Markdown alone on a branch that also changes code starts one too, because GitHub's path
  filter looks at the whole pull request.

## Decision

**1. `Build/RunTests.py` runs the suites.** It asks each DLL for the names of its tests, deals them into batches of about
25, and runs as many vstest processes at once as there are processors. It fails when a test has no result, so a
process that ended early can't pass as a short one.

**2. What uses the real machine runs alone, at the end:** `PlatformTests`, `IpcTests`, `LauncherCoreTests`,
`InstanceCoreTests` and the class `RealInstallationsTests`. They wait on the real clock. All other suites run on the
simulated platform, whose clock does not know how busy the machine is.

`RulesTests` starts before every other suite, and its test of every order of root key replacements (ADR-151) is six tests, one
for each first event. As one test it took 40 to 80 minutes under AddressSanitizer. In the night of 2026-12-29 it started late
and ran on after all else had ended, so the job reached its limit of two hours with no test failed.

**3. The suites are split over two jobs, not three.** `SERVICE_SUITES` names those of the first.
Under AddressSanitizer they are three since 2026-12-30: `RulesTests` and `SystemTests` have a job of their own. In two, the
longer job took 69 minutes on a fast runner and 130 on one half as fast, with a limit of 150.

**4. A run is skipped when its files have passed.** The first job hashes every file but Markdown and looks for a run of
this workflow, on a commit of this repository, that passed as a whole on the same hash in the last three days. A run
started by hand always tests.

**5. A change waits for `build.yml`, and `nightly.yml` runs every night on `main`.** Nightly are the suites unoptimized and
under AddressSanitizer, ARM64, and the fuzz targets. Every change still waits for every test, the demonstrator, the
two-machine rehearsal, both checkers, the reference compiler and the timing tests of the cryptography in Release.

**6. The tests that a change waits for run on optimized code.** `Build/Optimized.props` turns the optimizer on for one
build of `Debug|x64`. `_DEBUG` and the debug runtime stay, and warnings are still errors. `Build/MakeFilter.py` lets each
of the two jobs build only what its suites need.

**7. A change also waits for `Fuzz`, `Asan` and `Debug|ARM64` to build,** in two jobs that run nothing. Added the same
evening, when nightly runs on a branch showed three files on `main` that no longer compiled: `WorkspaceHost.cpp` for the
fuzz targets and `BackupTests.cpp` under AddressSanitizer (C1128, too many sections), and `BrokerRootKeysTests.cpp` for
ARM64 and in plain Debug (C4702, unreachable code). `Fuzz` and ARM64 take six minutes each to build and `Asan` 8 to 15,
which is less than the tests beside them take.

`BrokerCoreTests` and `WorkspaceHost.cpp` are compiled with `/bigobj` for it, in every configuration. `WorkspaceHost.cpp` is
still to be split.

## What it showed

Every suite in one job, four processes at once, run 51900196696 on 2026-12-26: all 3,868 tests passed in both, and the 30
that Asan skips were the same 30.

| | One after another | Side by side |
|---|---|---|
| Asan, all suites | 162 and 170 min over three jobs (builds of 8 to 12 min) | 54 min (build 8 min) |
| Debug, all suites | 53 and 83 min over three jobs (builds of 6 to 13 min) | 55 min (build 14 min) |

Runners differ by up to two times, so read each figure beside its build. The Debug runner was the slowest of these, and
scaled by its build the gain there is about two times. Under Asan it is about three.

With every project optimized (run 51904046493), the Debug suites took 13 minutes, all passing, after a build of 22 minutes on
a slow runner.

The check that a change waits for, as decided here, run 51927950552, all green. A job's whole time is from its start to its end:

| Job | Build | Tests | Whole job |
|---|---|---|---|
| Tests (services) | 16.5 min | 9.1 min | 26 min |
| Tests (rest) | 15.2 min | 7.9 min | 25 min |
| Crypto in Release | 0.9 min | 9.5 min | 11 min |
| clang-tidy, two jobs | | 10.8 and 4.7 min | 11 and 5 min |

So a change waits about 26 minutes once its jobs have runners. Leaving the test projects unoptimized was tried beside it
(run 51927945658): the suites then took 14.5 and 13.9 minutes, the builds 11.1 and 14.2, and the slower job 30.

AddressSanitizer on optimized code was tried in the same run and is not used: in `NccCoreTests` and `ObjectStoreCoreTests`
processes ended without a result. No report was printed. The cause was not looked for; the compiler's tests of deep nesting
are among them, so running out of stack is a guess.

## What this forecloses, and what is lost

- **A fault that only a nightly job finds can be on `main` for up to a day,** and in every branch that takes `main` in
  meanwhile. That is memory misuse that does no visible harm, a difference on ARM64, a parser that a fuzz target breaks,
  and what `/RTC` reports: a variable that was never set and a damaged stack frame. A branch can be tried before its
  merge by starting `nightly.yml` on it by hand.
- **Nobody is stopped by a red night.** Somebody has to look at it.

- **A test shares its process with other tests than before.** A test that only passes after another one in its suite is
  found by this, and a fault that needs two particular tests in one process may no longer show.
- **A test on the simulated platform must not touch the real machine.** One that does belongs in `ALONE`.
- **A skipped run does not catch what changes without a commit:** the runner's image and its compiler. Hence three days.
- **A test that fails now and then gets one chance fewer to do so,** because `main` is not tested a second time.

## What was considered and not done

- **Only the suites that a change can reach.** Nine of the last thirteen merges with code changed `Encoding`,
  which every service's suite is built on, so it would seldom save much.
- **Running the fuzz targets side by side.** They run for a fixed time, so each would try fewer inputs.
