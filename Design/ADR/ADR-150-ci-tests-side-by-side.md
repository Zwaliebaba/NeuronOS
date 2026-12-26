# ADR-150 — CI runs tests side by side, and the same files once

**Status:** not yet reviewed by the owner. Taken on 2026-12-26, after the owner asked why CI takes so long. It changes how
the jobs of [ADR-013](ADR-013-the-suites-under-addresssanitizer.md), [ADR-139](ADR-139-arm64-is-built-and-run.md) and
[ADR-141](ADR-141-crypto-is-optimized-in-debug-and-asan.md) run their suites, and not what they check.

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

**3. Debug|x64 and Asan|x64 are two jobs each, not three.** `SERVICE_SUITES` names the suites of the first.

**4. A run is skipped when its files have passed.** The first job hashes every file but Markdown and looks for a run of
this workflow, on a commit of this repository, that passed as a whole on the same hash in the last three days. A run
started by hand always tests.

## What it showed

Every suite in one job, four processes at once, run 51900196696 on 2026-12-26: all 3,868 tests passed in both, and the 30
that Asan skips were the same 30.

| | One after another | Side by side |
|---|---|---|
| Asan, all suites | 162 and 170 min over three jobs (builds of 8 to 12 min) | 54 min (build 8 min) |
| Debug, all suites | 53 and 83 min over three jobs (builds of 6 to 13 min) | 55 min (build 14 min) |

Runners differ by up to two times, so read each figure beside its build. The Debug runner was the slowest of these, and
scaled by its build the gain there is about two times. Under Asan it is about three.

## What this forecloses, and what is lost

- **A test shares its process with other tests than before.** A test that only passes after another one in its suite is
  found by this, and a fault that needs two particular tests in one process may no longer show.
- **A test on the simulated platform must not touch the real machine.** One that does belongs in `ALONE`.
- **A skipped run does not catch what changes without a commit:** the runner's image and its compiler. Hence three days.
- **A test that fails now and then gets one chance fewer to do so,** because `main` is not tested a second time.

## What was considered and not done

- **Only the suites that a change can reach.** Nine of the last thirteen merges with code changed `Encoding`,
  which every service's suite is built on, so it would seldom save much.
- **Running the fuzz targets side by side.** They run for a fixed time, so each would try fewer inputs.
