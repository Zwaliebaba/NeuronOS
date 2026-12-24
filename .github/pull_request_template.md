<!--
  AGENTS.md §7 is the checklist this mirrors. Delete the parts that do not apply; do not delete
  the parts that do because they are inconvenient.
-->

## What this changes

<!-- One paragraph. What the change does, not what you did to make it. -->

## Why

<!-- The problem, or the decision this implements. Link the design document or ADR if there is
     one; add one under Design/ADR/ if this change IS a decision (AGENTS.md §6). -->

## How it was verified

<!-- Be specific and be honest. "Builds clean, not run", "built by CI only" and "builds and runs on
     Windows 11" are different claims. Say which configurations you built, and where. -->

- [ ] `msbuild NeuronCore.slnx /p:Configuration=Debug /p:Platform=x64` — clean
- [ ] `msbuild NeuronCore.slnx /p:Configuration=Debug /p:Platform=ARM64` — clean (CI also runs it: ADR-139)
- [ ] Release built and tested locally (CI does not build it — AGENTS.md §6)
- [ ] Every test suite runs and passes, in Debug and in `Asan`, and none of them is empty
- [ ] `python Build\CheckProjectFiles.py`
- [ ] `python Build\CheckFormat.py`
- [ ] `python Build\RunClangTidy.py`
- [ ] Ran it, and on which version of Windows (**required** if this touches a port, confinement, IPC or the session)

<!-- A check you could not run is not a box to tick. Strike it and say so below. -->

## Conformance

- [ ] Naming follows AGENTS.md §1 — `_` on parameters, `m_` on class state, `g_`/`sm_` on statics,
      `UPPER_CASE` constants, `PascalCase` enumerators in an `enum class`, no `I`/`C`/`Base`/`_t`
- [ ] Includes are spelled from the repository root; nothing reaches across a layer (§2); nothing outside a port includes a platform's header or uses the part of the standard library that reaches the platform (R12, R13)
- [ ] New, removed or moved files are in the `.vcxproj` **and** the `.filters`; a new project is in the `.slnx` **and** `.clang-tidy`'s `HeaderFilterRegex`, or this PR adds none
- [ ] No setting from §3 changed or dropped, no warning silenced
- [ ] Debug and Release still differ in exactly four things, each configuration on ARM64 matches it on x64, `Asan` differs from Debug only in what the sanitizer needs, and `Fuzz` from `Asan` only in `EnableFuzzer`
- [ ] No third-party code and no package (R14); cryptography meets R15, known-answer tests included
- [ ] Network-crossing calls take a deadline and report the kind of failure (R20), remote writes belong to a durable intent (R22), data leaves only through the egress check (R23), no interface offered to an app names anything on the platform (R26), replicated logic is deterministic (R21)
- [ ] Every new parser of bytes from another machine or from storage has a fuzz target, and every fuzz target ran clean in `Fuzz|x64`
- [ ] Only the lines the task required were changed

## Anything you had to bend

<!-- Rules you deviated from and why, assumptions you made, things you noticed but left alone.
     An empty section here is a claim; make sure it is true. -->
