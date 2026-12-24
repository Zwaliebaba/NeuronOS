# ADR-141 — Crypto is optimized in Debug and Asan

**Status:** not yet reviewed by the owner. Taken on 2026-12-23, when the suites had outgrown CI's limits. It makes one
exception to AGENTS.md §3, which says that Debug and Release differ in exactly four things, and it changes what
[ADR-013](ADR-013-the-suites-under-addresssanitizer.md) runs under AddressSanitizer. Release, and what
[ADR-101](ADR-101-secrets-and-the-optimized-build.md) checks there, stay as they are.

## Context

On 2026-12-23 `BrokerCoreTests` alone took 54 minutes under AddressSanitizer in CI, one Asan job was cancelled at its
limit of 90 minutes, and the suites of the Debug job took about 90. Every open pull request waits for those jobs.

Nobody knew what the time went to, so it was measured before anything was changed. The suite was built for Linux with
g++ 13 and no optimization, which is the nearest the container has to MSVC's Debug, and its 411 tests were run on one
core. The whole process was stopped about 570 times, spread over the run, and each time the call stack was read:

| Where the run was | Share of the samples |
|---|---|
| The broker checking a signature (`VerifySignature`, called by `CheckGroup`) | 33% |
| The tests' own key helper making a key again from its seed, and signing | 24% |
| Other cryptography: hashes, the handshake, wrapping keys | 17% |
| Everything else: the simulation, the IPC, the encodings, the tests | 26% |

So three quarters of the time is our own cryptography, compiled without optimization. Most of it is arithmetic in the
field of Curve25519, where every step is a call that an optimizer would have put inline. No single test stands out: 60
of the 411 take three seconds or more, and the rest still add up to a third of the run.

The time is spread too widely for a change to a few tests to help, and the broker's own checks are what the tests are
there to prove.

## Decision

**1. The tests' key helper keeps what it has worked out.** `TestKey` in `Tests/BrokerCoreTests/Household.h` made the
signing key from its seed on every use: once for the key group, once more for the name, and three times for one
signature. Now each number's key is made once in a run of the suite, and each signature it gives is kept by the hash
it signs. `Household::Wrapping` does the same for the keys that unwrap. Ed25519 gives the same bytes for the same key
and hash, so a test gets exactly the bytes it got before, and each is still made by the real signer. Nothing the
broker does is kept: it checks every signature itself, each time. No test's body was changed.

**2. `Crypto` is built optimized in Debug and in Asan.** In `Debug|x64`, `Debug|ARM64` and `Asan|x64` its
`Optimization` is `MaxSpeed`. MSVC refuses `/RTC` beside an optimization, and Edit and Continue has no use there, so
its Debug also sets `BasicRuntimeChecks` to `Default` and `DebugInformationFormat` to `ProgramDatabase`, which its
Asan had already. It keeps `_DEBUG` and the debug runtime, so the standard library's own checks of an index or an
iterator stay on, and AddressSanitizer still instruments every access that is left. No other project changes.

**3. `Crypto` stays unoptimized in Fuzz.** The fuzz targets run for a fixed time, so nothing waits for them, and they
keep running the code as it was written under the sanitizer.

**4. CI still runs `CryptoTests` under AddressSanitizer on an unoptimized `Crypto`.** The Asan job that runs the rest
of the suites ends with one more build of `Crypto`, with `Build/UnoptimizedCrypto.props` named in MSBuild's
`ForceImportAfterCppTargets`, and runs `CryptoTests` on it. The step reads the build's log and fails unless the
compiler was given `/Od` and never an optimization, so that it can't quietly test the optimized library a second time.

**5. `Build/CheckProjectFiles.py` holds all of it.** Outside Release, every project's `Optimization` has to be
`Disabled`, which nothing checked before. The one exception is named in `OPTIMIZED_PROJECTS`, with the configurations
and the three settings it has to carry there. A second library joins that list by an ADR, not by an edit.

## What it showed

On Linux, with g++ 13, one core, all 411 tests passing in each row:

| `BrokerCoreTests` | Time |
|---|---|
| Nothing optimized, as before | 14 min 22 s |
| The key helper keeps its keys (1) | 9 min 44 s |
| `Crypto` optimized (2) | 4 min 34 s |
| Both | 4 min 20 s |
| Everything optimized, for comparison | 1 min 30 s |

Keeping the keys is a third of the gain by itself and little beside an optimized `Crypto`, where making a key costs a
tenth of what it did. It is kept because it costs nothing and because Fuzz, and whoever turns the optimization off to
debug, still have the slow library.

These are g++'s figures, not MSVC's.

**With MSVC the gain is smaller.** On CI's `windows-2025-vs2026` runners, 2026-12-24, the step that runs the suites,
with both changes (run 51475507021) and on main just before them (run 51471242452). Runners differed in speed by up
to 1.8 times, so the Build step of the same job is given beside each as a measure of the machine:

| Job | Before: suites (build) | After: suites (build) |
|---|---|---|
| Debug\|x64 | cancelled unfinished after 110 min (9.8 min) | 61 min (8.9 min) |
| Asan\|x64, `BrokerCoreTests` alone | 31 min (6.1 min) | 38 min (10.8 min) |
| Asan\|x64, the rest | 53 min (10.8 min) | 42 min (10.9 min) |
| Asan\|x64, the slow suites | 44 min (8.1 min) | 30 min (5.9 min) |

So the Debug suites take a little over half the time they took. Under AddressSanitizer the suites other than the
slow ones gain a quarter, and `BrokerCoreTests` took longer on a machine that also built 1.8 times slower: scaled by
the build it is about 1.4 times faster, and unscaled it shows no gain. The slow suites are the compiler's and the
runtime's, and the change is not expected to reach them. An earlier run of the same change, before the Asan jobs
were split in three, gave 36 minutes for the Debug suites against 77 on main.

Why MSVC gains less than g++ is not known. The job logs can't be read from where this was written. A guess, not
checked: with `_DEBUG` the standard library checks every index into an array or a span, those checks stay inside
`Crypto`'s loops when it is optimized, and the sanitizer instruments each access as well. The step of decision 4 ran
and passed, in 5.7 minutes, so there the compiler was given `/Od` and no optimization.

## What this forecloses, and what is lost

- **A weaker check of `Crypto` itself in the Debug and Asan suites.** An optimizer may remove an access that is out of
  bounds when nothing uses what it read, may keep a variable in a register where the sanitizer would have guarded its
  place on the stack, and puts functions inline, so a report names fewer frames. Step 4 is there for that: `Crypto`'s
  own suite still runs on the unoptimized library under the sanitizer. What no longer does is every other suite's use
  of `Crypto`: a bad access that only `BrokerCoreTests` would provoke, and only in unoptimized code, is not found any
  more. The fuzz targets cover a part of that.
- **`/RTC` is gone from `Crypto` in Debug.** It reported the use of a local variable that was never set, and a
  damaged stack frame. Asan never had it. Compiler warning C4701 and the unoptimized Asan run of step 4 stand in for
  it.
- **Stepping through `Crypto` in the debugger is harder in Debug.** Variables are optimized away and lines run out of
  order. To debug it, set its `Optimization` to `Disabled` for the session and don't commit that.
- **Debug and Release no longer differ in exactly four things for every project.** For `Crypto`, Debug is optimized
  and differs from Release in the runtime checks and the debug information format as well. The checker knows the
  exception by name.
- **In return, every suite now runs `Crypto` close to how it ships.** A fault that only the optimizer brings out
  would have shown only in the Release run of `CryptoTests`, and now shows in every suite that signs or checks.
- **It is not Release.** `_DEBUG` is still defined, nothing is optimized across files, and the timing and step tests
  of ADR-101 still run in Release alone: Debug's optimized `Crypto` says nothing about whether a secret decides a
  branch.
- **ARM64 follows x64**, as [ADR-016](ADR-016-arm64-is-built-not-run.md) asks, and CI runs it there
  ([ADR-139](ADR-139-arm64-is-built-and-run.md)).

## What was considered and not done

- **Keeping what the broker has checked.** A third of the time is the broker checking signatures it has, in many
  tests, checked before. A memory of checked signatures in the product would change what a check costs and what the
  tests prove, and it is a design choice, not a way to make tests faster.
- **A shortcut in `Crypto` for tests.** None was added. The tests run the code that ships.
- **Faster arithmetic.** `Ed25519.cpp` does both multiplications of a check in constant time, though a check sees
  only public values. Changing that is a change to cryptography that an expert is still to review.
- **Optimizing every project in Debug.** It would give 1 min 30 s on Linux, and it would take the runtime checks and
  the debugger from all of the code to do it.
- **Dropping or shortening tests.** Not done.
