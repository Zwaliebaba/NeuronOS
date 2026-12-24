# ADR-004 — What the verifier refuses

**Status:** in force in the code. The rules marked *owner* were decided by the owner on
2026-12-19. The rest follow from [Components.md](../Components.md), were settled while writing the
verifier, and were confirmed by the owner, as written, on 2026-12-22.

## Context

[Components.md](../Components.md#the-p-code-machine) says what the verifier checks in outline:
every instruction is known, every slot is in its frame, every jump stays in its function, every
call matches what it calls, and the file's sections follow one another with no room to choose.
Writing it turned up cases the outline does not reach. Each needed one answer, because a
component has one spelling and the interpreter checks nothing the verifier has already checked
(AGENTS.md R27).

## Decision

The rules are the enumerators of `Runtime::VerifyFault`, one rule each, grouped much as the verifier
applies them. Those the design states outright are not repeated here. The ones it did not state:

- **A function has at least one slot** *(owner)*. Every call then takes at least one frame slot,
  so the frame slots a component declares bound the depth of its calls, and the interpreter needs
  no second limit.
- **A byte that means nothing is zero, and things that could be written two ways are written
  one way** *(owner)*. In a description: the two states after a call that is not allowed are
  zero, and two runs of one kind that lie side by side are one run. In the code: `call`'s `b` is
  zero when the function takes no parameters, and its `c` is zero when it returns nothing.
  Otherwise one interface would have several hashes and one component several spellings.
- **The memory is no larger than 2⁶⁴ − 1 − 65,536 bytes.** It begins at address 65,536 and an
  address is 64 bits, so anything larger has bytes with no address, and the place of the call
  area, which is counted from the end, would wrap.
- **The count of interfaces is held against 65,536, and against the room the section has, before
  a list is made for it.** The reader in `PCode` first made the list and the verifier counted
  afterwards, so a file of 64 MiB of empty entries cost 192 MiB before it was refused; the
  printer, which shares the reader, sized four tables by the same count and reached 1.6 GB. The
  independent review found both.
- **A component lists at most 65,536 interfaces.** `calli` names one in 16 bits. An entry past
  that could never be called, and the ceiling bounds every table the verifier makes from the list
  (AGENTS.md R16).
- **`calli`, `retryi` and `lookupi` ([ADR-116](ADR-116-looking-an-outcome-up.md)) name an interface
  the component imports, or one that is only named.** A component that also holds handles of an
  interface it exports lists that interface twice.
- *(owner, 2026-12-19)* **No two operations of an interface have one name.** The reader in
  `PCode` refuses such a description, as it already refused a name that is empty or is not
  shaped like a C identifier, so the verifier and the printer refuse it alike. An app's C says
  which operation it means by name, and the independent review found that nothing held the
  names apart. The search is a sort of the names, not a comparison of each with each: an
  interface has up to 65,535 operations. Two things the review also raised stay allowed, by the
  same decision: a name that is a keyword of C, which is the compiler's to refuse, and an
  interface with no operations, which is something to be named.
- **Every hash an interface names is the hash of an entry in the list**, no interface names the
  same one twice, and an entry of role 3 is named by some entry and is no other entry's
  interface. Role 3 then means exactly "here because something names it".
- **An exported function takes the slots its operation passes and returns a value.** The count is
  the handle, then one slot for a parameter of shape 1 or 2 and two for shape 3, then one slot
  for a result of shape 1 or 2 and three for shape 3. What the runtime does with the value returned
  is in [ADR-009](ADR-009-calls-across-an-interface.md).
- **`ret` and `retv` are checked wherever they stand**, not only as a function's last
  instruction.
- *(owner, 2026-12-19)* **The constants section holds each number once, in the order the code
  first loads it, and every entry is loaded.** The code is read in the order it stands — function
  after function, instruction after instruction — and the first `constw` of each entry must name
  the next entry not yet loaded: one that stands further on is *constant out of order*, reported
  at that instruction. An entry no `constw` names is *constant unused*, and an entry whose number
  an earlier entry already holds is *constant repeated*; each is reported with its index, and
  where several entries break one rule the first is reported. A compiler that asks for a
  constant's index as it emits the code gets this order without trying, and so does the
  assembler's `=`. The search for a repeat sorts the numbers with their places, so it is not a
  comparison of each with each.
- *(owner, 2026-12-19)* **The memory image does not end in a zero byte past its read-only part.**
  The memory is zero past the image, so a zero at its end could be stated or not: one component,
  two files. The read-only part keeps its zeros, since its size says which bytes can't be
  written. *Image ends in zero* is checked with the rest of the memory's sizes.

How the verifier is built:

- **`Runtime::Component` is the verified component, and `Component::Verify` is the only way to
  make one.** A function that takes a `Component` takes bytes every rule was checked on
  (AGENTS.md R6: a distinct type where a mix-up is a security defect).
- **A `Component` owns a copy of its file.** The design says the interpreter runs the code from
  the file's bytes as they are; it runs them from this copy, which nothing else can change after
  the check. The copy is the size of what the caller passed, and the caller bounds that.
- **The header's sizes are checked against the file's size before anything is read by them.**
  Every loop in the verifier is then bounded by the size of the file. The one search that would
  not be linear — finding a named interface in the list — goes through the list sorted by hash.
- **The first versions are 1**: of P-code, and of the interface encoding *(owner)*.

## What this forecloses

- A function of no slots, which a compiler could otherwise emit for an empty `void f(void)`. It
  emits one slot.
- A constants section laid out by anything but first use — sorted, grouped by function, or
  shared between components — and a constant written for a load that was later optimized away.
  A compiler that drops code drops its constants with it, and numbers what remains again.
- A component of more than 65,536 interfaces, or one that calls an interface it exports without
  also importing it.
- Borrowing the bytes of a component in place, without a copy. A file mapped read-only by the
  port could be verified where it lies; that is an optimization for when files are large, and it
  needs the port to promise that the mapping can't change.

## Notes

- **The hashes of interfaces are put in an order to find one among many.** AGENTS.md R15 has
  hashes compared in constant time. These are public names and no secret depends on them, and
  the comparison that decides whether two are the same is still the constant-time one; the order
  only says where to look.
- **Every part of a component now has one accepted spelling.** The constants section and the
  memory image were the last parts with more than one, and were left so at first, as the
  compiler's choice; the owner decided to demand one spelling before the compiler exists rather
  than after.
