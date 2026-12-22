# ADR-007 — What the interpreter decides where the design is silent

**Status:** in force in the code. Settled while writing the interpreter, from
[Components.md](../Components.md); the one point marked *(owner)* was decided by the owner, who
confirmed the rest, as written, on 2026-12-22. Nothing here was measured: where a choice is about
speed, it says so.

## Context

[The instructions](../Components.md#the-instructions) gives every instruction one result or says
that it stops the instance. Writing the interpreter turned up cases where two readings both fit
the text, and places where C++ or the processor would have chosen for us. Each needed one answer,
the same on every machine (AGENTS.md R21, R27).

## Decision

**Steps and the pause**

- **A step is counted for every instruction that begins**, including one that stops the instance.
- **A count that is full stays full.** Every addition to it stops at 2⁶⁴−1, the one for an
  instruction as much as the one for a length. A run whose count is full is paused wherever steps
  are charged, whatever its budget, so it still goes forward and is never out of the runtime's
  hands. The count for an instruction first wrapped to zero, after which a budget meant nothing
  for 2⁶⁴ steps; `compare` over a large memory fills the count quickly, since it adds its whole
  length. The independent review found that.
- **A block instruction adds its length only when it does its work.** One that stops the instance
  adds nothing, and one of no bytes adds nothing. `compare` adds its whole length wherever the
  first difference lies, so the count does not depend on how a machine compares bytes.
- **The budget is looked at after a jump, a call, a return and a block instruction**, and the
  instance is paused there once it has counted at least its budget. So a run may count more than
  its budget, by what lies before the next such instruction, and a stretch without a jump is
  bounded by the length of its function. The design charges at jumps, calls and returns; a block
  instruction is added because one instruction may otherwise do work as long as the memory.
- **A budget of zero runs nothing**, and any other budget runs at least one instruction.
- **Where an instance pauses is not part of P-code.** The count is exact and the same everywhere;
  the pause is the runtime's own business, and an instance can't see it. A test runs one program
  whole and a step at a time and compares the result, the memory and the count.
- *(owner, 2026-12-19)* **A frame costs its slots when it is made.** `call`, `callp` and `callpv`
  add the slot count of the function they enter, once its frame has fit, and so does entering a
  function from outside. A call that stops the instance adds nothing. A frame was first free: a
  call cost one step whatever its size, which is up to 65,536 slots that the runtime zeroes. The
  independent review counted that as work an app got for one step, and the owner's answer is
  that the count shows everything the runtime writes.

**Faults**

- **An access is held against the memory first, and against the part that can't be written
  second.** An address below the memory's start is always kind 1, never kind 2.
- **`b` + `n` wraps at 64 bits.** A sum that wraps is at most 65,534, which is below the memory's
  start, so it stops the instance like any other address there.
- **`copy` checks both of its ranges before the part that can't be written**, and each block
  instruction checks everything before it writes a byte.
- **A call through a pointer checks the pointer first and the frame second.** A pointer that names
  no function, or one of another shape, is kind 5 whatever room there is.
- **The slot a pointer is read from is read whole.** A number with any bit set above the table's
  size names no function.
- **A 32-bit division looks at the low half of its divisor**, as it does at the low half of
  everything else. A divisor whose low half is zero stops the instance whatever the upper half
  holds.
- **A fault names the instruction that stopped**, in the function it is in. For a call that is the
  call itself, in the caller.

**Arithmetic**

- **Integers are worked in unsigned types throughout.** A signed division or remainder by minus
  one never reaches the processor: the quotient is the negation, which wraps, and the remainder is
  zero. A shift to the right that copies the sign bit is built from the unsigned shift.
- **The upper half of a 64-bit product is built from 32-bit halves**, with no intrinsic of one
  compiler. It has not been measured against one.
- **Floating point is the processor's**, in the rounding a process starts with: to nearest, ties
  to even, nothing flushed to zero. Nothing in NeuronCore changes that mode, and the port that
  starts a process must not. A result is rewritten to the one bit pattern when its bits say it is
  not a number; the test is on the bits, not on a comparison a compiler could fold.
- **A conversion is only asked of C++ where C++ defines it.** A floating-point number is held
  against the limits of the integer type before it is converted, and a binary64 number against
  the largest binary32 number before it is rounded to one.
- **A floating-point division by zero is worked out, not asked of C++**, which leaves it
  undefined though binary arithmetic defines it: zero or what is not a number, divided by zero,
  is not a number, and anything else is infinity with the sign the two give it. The header also
  asserts that `float` and `double` are binary32 and binary64. The division was first left to the
  processor, which gave the same answers on every compiler tried; the independent review pointed
  out that nothing but the processor said so.
- **An unsigned 64-bit integer is converted through the signed conversion**, which is one
  instruction of the processor and rounds once: below 2⁶³ directly; from there up, by halving it
  with the lost bit kept as a mark, converting, and doubling. The other way, 2⁶³ is taken off
  first. What a compiler emits for the unsigned conversions is then never relied on.
- **The square root is `std::sqrt`.** IEEE 754 requires it correctly rounded, and the tests hold
  it to that on the compiler that builds the tree.

**Dispatch**

- **The interpreter is one loop around one `switch`**, reading each instruction from the
  component's bytes. It is the smallest thing that is correct. How fast MSVC makes it could not be
  measured where this was written, and no other form was tried.

## What this forecloses

- **A pause in the middle of an instruction.** A block instruction runs to its end, so the longest
  an instance holds its process without a pause is one block of the size of its memory, plus one
  function's length of instructions.
- **Reading the rounding mode or the exception flags.** The design already says there are none to
  read.
- **Relying on the count while paused to equal the budget.** It is at least the budget, and the
  same on every machine for the same budget.
