# ADR-002 — Errors are returned, and nothing throws

**Status:** accepted by the owner, 2026-12-19.

## Context

AGENTS.md had no rule for how native code reports an error. The first code is the runtime's
trusted core, which parses bytes an attacker chose, and it uses the standard library (AGENTS.md
R13), where an allocation that fails throws `std::bad_alloc`.

## Decision

- **No function in NeuronCore's native code throws an exception, and none catches one.** A function
  that can fail returns a status its caller must look at: a `[[nodiscard]]` `bool`, an
  `enum class`, or a `std::expected`. A function that fails leaves its outputs as they were unless
  it says otherwise.
- **Functions are `noexcept`.** An exception that reaches the edge of one ends the process through
  `std::terminate`, which is the intended result and not an accident.
- **An allocation that fails ends the process.** Every allocation is bounded by a stated ceiling
  before it is made (AGENTS.md R16), so memory that runs out beneath those ceilings means the
  machine is out of memory, not that the input was hostile. The ceiling check is the defence;
  `std::bad_alloc` and `std::length_error` are never the way an input is refused.
- **The parts of the standard library that report bad input by throwing are not given unchecked
  input.** No `.at()`, no `std::stoi` and its kind, no `value()` on an `optional` or `expected`
  that has not been asked first. Text becomes a number through `std::from_chars`.
- **A test suite is the exception**: the unit-test framework reports a failed assertion by
  throwing.
- **Exception handling stays enabled in the compiler**, because the standard library and the
  unit-test framework are written for it.
- **clang-tidy holds the line.** Its `bugprone-exception-escape` check reports any `noexcept`
  function that an exception can leave. `.clang-tidy` tells it to ignore the three types the
  standard library throws when an allocation fails — `bad_alloc`, `bad_array_new_length` and
  `length_error` — and nothing else, so any other exception that could escape is a finding.

## What this forecloses

- **Recovering from memory exhaustion.** A process that must survive it — none is designed yet —
  needs a decision of its own.
- **Error text.** A status says which rule was broken, and where when that helps; it is a number.
  Turning it into words is the job of whatever shows it to a person, and the assembler's front is
  the first such thing.
