# ADR-022 — Fuzzing the component reader

**Status:** accepted by the owner, 2026-12-20: that fuzz targets live in a `Fuzz/` grouping as
one project each and CI runs each for 60 seconds; that the seeds are compiled fresh by ncc from
`Apps/CompilerTests` and nothing binary is committed; and that the fuzz configuration is `Asan`
with libFuzzer added, unoptimized. And for the second target, the description reader: that its
seeds are cut from the seed components, and that a P-code text in `Build/RunFuzz.py`, assembled by
Pasm, adds what ncc does not write yet. The rest follows from the trials below and was
confirmed by the owner, as written, on 2026-12-22.

## Context

AGENTS.md §3 gives every parser of bytes from another machine or from storage a libFuzzer
target, and left how the fuzz projects are laid out to the first one. The first is the reader of
a component, `Runtime::Component::Verify`: it is the one place where a component's bytes, which
come from somewhere else (R27), meet C++, and everything the interpreter does afterwards trusts
what it accepted. The verifier checks no hash over the whole file, so a mutated component reaches
every rule rather than stopping at a checksum.

MSVC supports libFuzzer through `/fsanitize=fuzzer` and calls that support experimental. The
open questions were whether it builds and runs under `/WX` on CI's image, where its runtime comes
from, how fast it is, and what it reports. Only a run could say.

## Decision

- **A fuzz target is a project of its own, in `Fuzz/<Name>Fuzz/`**, flat like every other
  project. `Fuzz/` is a grouping like `Tests/`: it holds one directory per target and nothing
  else. A target is a console application whose one source file defines
  `LLVMFuzzerTestOneInput`, the name and signature libFuzzer calls, and references the libraries
  it exercises. The first is `ComponentFuzz`, which references `Runtime`, `PCode`, `Crypto` and
  `CoreLibrary`. `Build/CheckProjectFiles.py` holds the directory's shape and the dependency
  graph as it does for the rest.
- **A target holds more than "it did not crash".** For each input, `ComponentFuzz` requires that
  a refusal names the rule that refused it, and that an accepted component holds what the
  interpreter will trust without checking again: code a whole number of instructions, every
  function's instructions inside the code and its slots within bounds, every named interface and
  export in range. It reads every byte of every section, so that AddressSanitizer sees a section
  that points outside the file, and it verifies the accepted file a second time, which must
  succeed. A broken requirement calls `std::abort`, which libFuzzer reports as a crash with the
  input saved.
- **`Fuzz|x64` is a fourth configuration: `Asan` with libFuzzer.** It is `Asan` with `EnableFuzzer`
  set and nothing else changed, so it is unoptimized. `Crypto` alone differs, since it is optimized in
  `Asan` ([ADR-141](ADR-141-crypto-is-optimized-in-debug-and-asan.md)). `Build/CheckProjectFiles.py`
  holds that: `EnableFuzzer` is set in `Fuzz` and nowhere else, a library's `Fuzz` matches its `Asan`
  setting for setting apart from `EnableFuzzer`, and a fuzz target carries the sanitizer's settings,
  `EnableFuzzer`, the debug libraries and no optimization.
- **Every library has it, because a target sees coverage only in instrumented code.** The libraries
  have `Fuzz|x64`. A fuzz target has only `Fuzz|x64`, and the solution maps it to `Fuzz` in every
  other configuration and does not build it there. The test suites and the applications are not built
  in `Fuzz`. There is no `Fuzz` on ARM64, for the reason there is no `Asan` there (ADR-013, ADR-016).
- **Seeds are compiled, not committed.** `Build/RunFuzz.py` runs ncc over every program in
  `Apps/CompilerTests`, with the C library, and gives the components it writes to
  `ComponentFuzz` as its corpus. Each run starts from those seeds alone, and nothing it finds is
  kept unless it fails. A new compiler test is a new seed with no other change, and a change to
  what ncc emits reaches the fuzzer on the next run.
- **CI runs each target for 60 seconds in a job of its own**, `Fuzz|x64`, beside the others: it
  builds ncc in Debug, builds the solution in `Fuzz`, and runs `RunFuzz.py`. A finding fails the
  job, and the input that caused it is uploaded with the job.
- **The sanitizer's runtime is put on the `PATH`.** MSBuild copies it beside a unit-test DLL
  (ADR-013) and not beside an application, so the job puts the MSVC tools' binary directory, which
  holds it, on the `PATH`, as found through `VsDevCmd`. Whether a target finds the runtime without
  that step was not tried.
- **`Build/RunClangTidy.py` checks a project in its Debug|x64 settings, or in its first
  configuration if it has no Debug**, which for a fuzz target is `Fuzz|x64`.

## What the trial showed

Measured on CI's `windows-2025-vs2026` runner, MSVC 14.52.37025, 2026-12-20, with 33 seeds:

| Run | What changed | Fuzz job |
|---|---|---|
| 50571027588 | The configuration as decided | Green. 76,595 inputs in 61 s, 1,255 a second; 493 added to the corpus; peak 432 MB. No coverage figure, since MSVC's libFuzzer printed no `cov:` |
| 50571358187 | `Optimization` set to `MaxSpeed` in `Fuzz`, for the run only | Green. 143,024 inputs in 61 s, 2,344 a second; 485 added; 4,633 features at the end |
| 50571795869 | A read past a heap block whenever the first two bytes are `7F 7F`, for the run only | Green, which is to say the canary was not found: 70,094 inputs in 61 s, 1,149 a second, 6,667 features |
| 50572116831 | A read one byte past a heap block on every refused input, for the run only | Failed on the first input libFuzzer tries, the empty one. AddressSanitizer reported `heap-buffer-overflow`, `READ of size 1`, with the target's file and line for the read and for the allocation; `RunFuzz.py` named the saved input, the job failed, and the input was uploaded with it |

The job took 2 min 32 s in the first run: building ncc 36 s, building the fuzz configuration
23 s, compiling the seeds 16 s, and fuzzing 61 s. It runs beside the Debug and `Asan` jobs and is
shorter than either, so it adds no time to the pipeline today.

The same target built with clang 23.1.7 at `-O1 -fsanitize=fuzzer,address,undefined` on Linux,
with the libraries' sources compiled into it and stand-ins for the few headers only MSVC has,
reached a coverage of 742 in 60 s from
the 33 seeds, at about 13,000 inputs a second, and 39 from no seed. With one verifier rule
disabled in a scratch copy of `Runtime` — a function whose parameters outnumber its slots was
accepted — it found the planted defect in 2 of 4 one-minute runs, at about 17,000 inputs a
second.

The seeds are large, which is the likeliest reason the first canary went unfound. ncc compiles the C
library into each component, so the 33 seeds came to 2,419 KB, about 73 KB each, and a mutation
lands on a given byte rarely. Seeds with less in them are the cheapest way to make each input
count for more.

**So the minute in CI is a smoke test, not a search.** It runs about what clang runs in six
seconds, and clang found a one-rule defect in half of its minutes. What CI shows is that every
target builds, accepts its seeds and survives the shallow mutations around them. Finding deep
defects takes longer runs by hand, `python Build\RunFuzz.py --ncc x64\Debug\Ncc.exe --seconds
3600`, and a finding from one becomes a known-answer test in the library's suite.

Optimizing doubled the rate and did not close the gap to clang, so most of MSVC's cost is its
instrumentation, not `/Od`. It was not taken: it would make `Fuzz` differ from `Asan` in more
than one switch, and it gives worse stack traces in a report, for a speed-up that leaves the
conclusion above as it is.

## The second target: the description reader

`Fuzz/DescriptionFuzz` hands made-up bytes to `PCode::ReadInterfaceDescription`, the one reader
of an interface's description, which the verifier and the printer both call. Inside a component
the reader sees only the descriptions ncc writes, at a place a mutation of 73 KB rarely touches;
on its own, every input is a description of a few hundred bytes.

- **It references `ComponentWriter`, `PCode`, `Crypto` and `CoreLibrary`**, and never `Runtime`:
  the reader is `PCode`'s, and the check below needs the writer, which ADR-010 keeps apart from
  the runtime.
- **An accepted description holds what its users index by**: every operation's protocol steps
  and values, and every value's runs, inside the tables it was read into, and every handle's
  interface among those it names.
- **It is written back, and must come back as the bytes it was read from.** The description is
  turned into the parts a front hands `ComponentWriter::EncodeInterfaces`, the one writer of a
  description for the assembler and ncc alike. A description names other interfaces by their
  hashes, and nothing can make an interface from its hash, so each named one is stood in for by
  an interface of no operations with a name of its own, and the bytes must match with the
  stand-ins' hashes where the named ones' were. This holds the reader and the writer to one
  encoding, which is the risk ADR-010 names.
- **What it does not check is that the spelling is the only one.** The writer writes what it is
  handed, so a reader that let a second spelling through, two runs that should have been one,
  would hand it back unchanged and pass. Those rules are held by `PCodeTests`, which has a
  description for each that breaks it alone.
- **Its seeds are cut from the seed components**, by the interface section's framing alone, in
  `RunFuzz.py`: each different description once. A cut that finds none fails the run.
- **The seed components include a P-code text in `RunFuzz.py`, assembled by Pasm each run**, so CI
  builds Pasm beside ncc. ncc's components import NcConsole and NcProgram alone, and ncc writes no
  named interface yet, so without the text no seed carries a handle, a splittable link or an
  interface that names another. The text has an interface that names two others, handles lent and
  given, a block and a counted array, splittable links and protocols over several states. It is
  text assembled by the assembler in the tree, so it follows the format as the components do, and
  ComponentFuzz is given it too.

Measured with clang 23.1.7 at `-O1 -fsanitize=fuzzer,address,undefined` on Linux, as above, for a
minute each:

| Seeds | Descriptions | Accepted in the corpus at the end | Of them: naming another, with a handle, splittable |
|---|---|---|---|
| ncc's components alone | 2 | 24 | 0, 0, 0 |
| with the seed text | 6 | 37 | 17, 18, 24 |

Three defects were planted in a scratch copy of the writer, each run twice:

| Defect | Found |
|---|---|
| The states after a call written in the wrong order | At once, on the seeds, in both runs |
| A named interface numbered one too high | At once, on the seeds, in both runs |
| The second named interface numbered one too high, the first right | Not in either run, about 10 million inputs each, while no seed named two. After the seed text was given a second named interface, at once in both |

The last row is why the seed text names two interfaces, and it is the general lesson: what no seed
holds, a minute of mutation seldom builds.

On CI, in run 50574870646, DescriptionFuzz ran 233,228 inputs in 60 s, 3,823 a second, from the
six seeds to 6,759 features. clang ran 150,000 to 240,000 a second in the runs above, on another
machine, so MSVC's cost on an input this small is some forty times clang's, against ten on a
component. A minute in CI finds what the seeds are close to and little else. The planted defects
above were found on the seeds themselves, before any mutation, and libFuzzer runs every seed
first, so a minute in CI would find them too. ComponentFuzz, given the seed text as well, ran at
1,333 a second. The job took 3 min 46 s, of which the two targets took 2 min 19 s with the seeds made,
and it still ends before the Debug and `Asan` jobs.

## The third target: a call's values

`Fuzz/CallValuesFuzz` is for the routines of `Runtime/CallValues.h`, which turn a call's operands and
results into bytes and back ([ADR-009](ADR-009-calls-across-an-interface.md),
[ADR-046](ADR-046-splittable-links-in-the-runtime.md)). Those bytes come from another machine, and
were not to before this target existed (AGENTS.md §3).

- **An input is a description and what a call takes.** The description is read by `PCode`'s reader
  and one it refuses ends the input, since in the runtime it comes from a component that was
  verified. A caller's memory and slots follow, and bytes to use as a message and as an answer.
- **Three messages are decoded for each input**: the one the encoder makes from the caller's slots,
  that one damaged in one byte or cut short, and one made up. Bytes made up from nothing seldom have
  the length their counts ask for, so the damaged one is what reaches past the first check. Answers
  go the same ways, and one more: an answer with one more element than the caller has room for.
- **It holds what the header promises.** What is refused has changed no memory. What is taken lies in
  the call area and encodes back to the same bytes and the same handles. One number of handles fits a
  message and any other is refused. What the encoder makes, the decoder takes, unless the call area
  is too small; and no answer to a call that was made is refused for an address.
- **Its seeds are the descriptions DescriptionFuzz starts from**, each with a call of zeros and a call
  of ones for its first three operations. `RunFuzz.py` knows nothing of how a call is laid out.

Run with clang 18.1.3 at `-O1 -fsanitize=fuzzer,address,undefined` on Linux, 2026-12-22: 2.6 million
inputs in a minute, 43,000 a second, from 36 seeds, with no finding. Twelve defects were planted one
at a time in a scratch copy of `CallValues.cpp`, among them a missing check of a `bool`, of a count, of
the bytes or handles left over, of the room for an answer and of memory that can't be written, a sign
not extended and a handle written in the wrong place. The first version of the target and the seeds
found nine in 25 seconds each. The other three needed what no seed had: a run of two handles, an array
of nothing but handles, and an array that is a result. The seed text has them now, the
answer past its room is made on purpose, and all twelve are found, the slowest in 6 seconds. That is
some 250,000 inputs, so a defect of that depth may take MSVC the whole of its minute or longer.

Its first run on CI (51004660448) failed, on a defect in the target and not in the runtime: it took a
length from the input and asked how much was left in the arguments of one call, whose order is the
compiler's, and MSVC's is not clang's. It was reported as a timeout of 11 seconds, with no line of
ours in the stack. A check of the debug library that fails, and `std::abort` with it, most likely waits
there for somebody to close a window. So a timeout on CI may be a broken promise: run its input
elsewhere, with `-D_GLIBCXX_DEBUG`, before looking for a loop. The job's log has the input in base64.

What it does not check: that the encoding is the one `Design/Components.md` lays down, since a reader
and a writer that are wrong together agree. `CallValuesTests` holds that, against bytes written by hand.

## The fourth target: a running instance

`Fuzz/InstanceFuzz` runs `Runtime::Instance`, which will execute components from other machines. Its
input is a program: a component, and the bytes that say what is called, with which values and handles,
and how each call that comes out is answered. A component the reader refuses ends the input. One that
is accepted becomes two members of one instance, and that instance is made twice. One is run whole and
the other a few steps at a time, and the target holds them to this:

- **The two agree**, on every status, value, fault, call out, answer, step and byte of memory.
- **A retry is the same call.** The target keeps its own list of the writes whose outcome is unknown,
  outside the instance. While a write is on it, the only call let out on that handle has the same
  operation, bytes, numbers and handles, and a stop that needs checking is reported when one is left.
- **Handles go where the interface says.** One that was given is gone, one that was lent is gone when
  the call has returned, none is given twice in one call, and a component never holds more than its limit.
- **Refusing changes nothing**: neither the state, nor the memory, nor the step count.
- **A call out is well formed**: its bytes decode against the interface, and its deadline is no later
  than the one the caller gave.

Its seeds are a component written for it in P-code's text form, assembled by `Pasm`, with a set of
scripts and 64 strings from a fixed start. The scripts are there because chance did not reach a retry.

On Linux with clang, AddressSanitizer and UndefinedBehaviorSanitizer, two processes ran
29.5 million inputs in 45 minutes, 11,000 a second together, with no finding.
Twenty-two defects were planted one at a time in a scratch copy of `Instance.cpp`. The first version
found 11 in 30 seconds each. With the scripts and two more checks it finds 20, each in under a second,
because a seed reaches them all. The unchanged copy ran clean. **Two it does not find:**
a call back into a component that is still in a call, let through where it must be refused, and a lent
handle that stays held after its call and so refuses a later one. Both instances do the same wrong
thing, and the target has no model of which component is in a call or holds what. `RuntimeTests` holds
those two rules (`ACallBackIntoAComponentThatIsWaitingStopsTheInstance` and
`ALentHandleIsTheReceiversUntilTheCallReturns`), and a target that is to hold them needs that model.

The decoder's target, above, was also run for longer: 284 million inputs in 65 minutes, in two
processes, with no finding. CI's minute remains a smoke test.

## What this forecloses

- **No coverage figure.** MSVC's libFuzzer reports features (`ft:`) and no `cov:`, so
  `RunFuzz.py` prints the features, and a coverage report from MSVC needs another tool.
- **No corpus is kept between runs.** A CI run does not build on the last one, and an input that
  reached new code is lost unless it failed. Keeping a corpus would mean committing binary files
  or storing them outside the tree, and is its own decision.
- **Fuzzing from Visual Studio is untried.** CI is the evidence. Whoever first builds `Fuzz` in
  the IDE and runs a target says what happened.
- **Nothing on ARM64**, as for `Asan`.
- **Every further target follows this shape**: a project in `Fuzz/`, a `SEED_MAKERS` entry in
  `RunFuzz.py` that makes its seeds from something in the tree, and nothing binary committed.
  The assembler and the printer's round trip are the next candidates.
- **A seed that ncc can write comes from ncc.** The seed text in `RunFuzz.py` is for what ncc does
  not write yet, and what it holds moves to `Apps/CompilerTests` as ncc learns it.
