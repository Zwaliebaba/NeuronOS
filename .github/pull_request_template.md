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

<!-- Be specific and be honest. "Builds clean, not run" and "builds and runs on Linux" are different
     claims. Say which platforms and configurations you built, and which platform you ran it on. -->

- [ ] `python Build/Build.py` — X64, Debug **and** Release
- [ ] `python Build/Build.py test` — unit tests and system tests pass, and none of the suites is empty
- [ ] `python Build/CheckTree.py`
- [ ] `python Build/CheckFormat.py`
- [ ] `python Build/RunClangTidy.py`
- [ ] Ran it on the platform (**required** if this touches a port, confinement, IPC or the session)

<!-- A checker that is not written yet is not a box to tick. Strike it and say so below. -->

## Conformance

- [ ] Naming follows AGENTS.md §1 — module word first, `_` on parameters, `g_` on statics,
      `UPPER_CASE` constants, `PascalCase` enumerators prefixed with their type, no `I`/`C`/`Base`/`_t`
- [ ] Includes are spelled from the repository root; nothing reaches across a layer (§2); nothing outside a port includes a platform's header (R12)
- [ ] A new component is in the driver's table **and** `.clang-tidy`'s `HeaderFilterRegex`, or this PR adds none
- [ ] No compiler flag from §3 changed or dropped, no warning silenced
- [ ] Debug and Release still differ in exactly two things
- [ ] No third-party code (R14); cryptography meets R15, known-answer tests included
- [ ] Network-crossing calls take a deadline and report the kind of failure (R20), remote writes belong to a durable intent (R22), data leaves only through the egress check (R23), no interface offered to an app names anything on the platform (R26), replicated logic is deterministic (R21)
- [ ] Every new parser of bytes from another machine or from storage has a fuzz target
- [ ] Only the lines the task required were changed

## Anything you had to bend

<!-- Rules you deviated from and why, assumptions you made, things you noticed but left alone.
     An empty section here is a claim; make sure it is true. -->
