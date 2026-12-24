# ADR-069 — The demonstrator's components

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

## Context

[ActiveObjects.md](../ActiveObjects.md#the-demonstrator) gives four steps with a merge object, an
object the central machine decides, and a caller on the edge.

## Decision

- **Three apps.** `Apps/Tally` is the merge object, `Apps/Ledger` the central object and
  `Apps/Caller` the caller, a program with `main`.
- **`TallyRecord` counts first and posts second.** It adds to its counter, then posts the same
  amount to the ledger. Where the post ends *unreachable*, *timed out*, *busy* or *not committed* it
  has the runtime keep it ([ADR-068](ADR-068-what-an-active-object-is-handed.md)) and answers
  *done*, with a result that says the post is owed.
- **`Ledger` writes a console line for each post it applies.** That is how a test sees that the owed
  post arrived, and arrived once.
- **The caller records 1**, then watches the object until it is synced and owes nothing. Where both
  machines write, the first ends after its record, and the second also waits until it reads both. It
  prints a line for each outcome and each state, and ends with status 1 after 24 waits of 5 seconds
  without a change.

## How it was tested

`DemonstratorTests` in `NccCoreTests` compiles each app with ncc, verifies it and runs it on the
interpreter, with the test answering as the runtime would. It does not show that the runtime service
serves these interfaces, that a write is kept, or that anything crosses between machines. The system
tests do ([ADR-070](ADR-070-the-system-tests.md)).
