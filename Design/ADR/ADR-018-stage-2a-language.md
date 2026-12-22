# ADR-018 — Stage 2a's language

**Status:** chosen while building, and accepted by the owner, 2026-12-22, as written.

## Context

Stage 2a of [Compiler.md](../Compiler.md#the-stages) adds unions and bit-fields, initializers that name what they set,
compound literals, and `alignas`. Stage 1 refused each of them as *not supported yet*
([ADR-012](ADR-012-ncc-stage-one.md)). Each one leaves something to the implementation, or needs a ceiling that C
doesn't give. The reference compiler ([ADR-015](ADR-015-the-reference-compiler.md)) settles most of them: where C
leaves a choice, ncc makes the one clang makes for x86-64 Linux, and a compiler test holds the two to the same output.

## Decision

- **Unions** are laid out with every member at offset 0. The size is the largest member's, rounded up to the
  strictest alignment among them.
  - A union and a struct share one tag name space: `union U` after `struct U` is a redeclaration.
  - An anonymous struct or union member is reached through its record, by a chain of member accesses, as C23 says.
- **Bit-fields are laid out as the System V ABI for x86-64 lays them out**, which is what clang does. This replaces
  the line stage 1's table gave, "packed from the low bit of a unit of its declared type", with what that means
  exactly:
  - A bit-field goes in the next free bits, from the least significant, unless it would cross a boundary of a unit
    of its declared type. In that case it starts the next unit.
  - A bit-field of width zero ends the unit.
  - An unnamed bit-field takes up its bits and does not align the record. A named one aligns the record as its type
    would.
  - Any integer type may hold a bit-field, as in clang: `bool`, the character types, `short`, `int`, `long`,
    `long long`, and an enum.
  - A plain `int` bit-field is signed.
  - The width is at most the type's bits, and a `bool` holds one bit. Only an unnamed bit-field may have width zero.
- **A bit-field is read and written through the unit of its type that holds it.**
  - The ABI places each bit-field inside one such unit. The record is as aligned as that unit, so the unit is
    always inside the record.
  - A write reads the unit, replaces the field's bits, and writes the unit back.
  - The value of an assignment to a bit-field, or of an increment before it, is read back after the write. So it is
    what the field holds, not the value before truncation.
- **A bit-field is promoted by its width only if its type is no wider than `int`.**
  - If its values all fit an `int` it reads as an `int`, and otherwise as an `unsigned int`.
  - A bit-field of a wider type keeps its type, as in clang: `unsigned long x : 5` is an `unsigned long`.
  - The address and the `sizeof` of a bit-field are refused, as C says.
- **Designators follow C23 6.7.10.**
  - A designator can name an element or a member, and a member inside an anonymous member too. Designators can be
    chained, as in `.inner[1].y`.
  - The next initializer goes to the subobject after the one designated, and climbs out of each level it has used
    up.
  - An unnamed bit-field is skipped, as C says.
  - A later initializer for the same subobject overrides an earlier one.
  - A brace list or a string for a subobject that a designator may already have written first zeroes that
    subobject. So the parts the second list doesn't name are zero again, as in clang. That zeroing is a piece of its
    own, and only an initializer with a designator in it produces one.
  - An array of unknown size is as long as its highest designated element. An index of an array of unknown size is
    checked against `OBJECT_SIZE_MAX_BYTES` before anything is laid out (R16).
- **A compound literal has the storage that C23 6.5.3.6 gives it.**
  - Outside a function it is an unnamed object with static storage. Its address is a constant.
  - In a function it is an unnamed local in the frame. The expression initializes it each time it is evaluated, so
    a loop gets its initial values back on every pass.
  - A storage-class specifier in a compound literal, which C23 allows, is not accepted yet.
- **`alignas` takes a power of two up to 4096, or 0, which asks for nothing.**
  - It may not ask for less than the type's own alignment.
  - It is allowed on an object and on a member, but not on a `typedef`, a function, a parameter, a type name or a
    bit-field.
  - An object with static storage may ask for up to 4096, a page of the memory. One in the frame may ask for up to
    16, which is what every frame is aligned to.
  - A local that needs more than 16, from `alignas` or from its type, is *not supported yet*.

## Confirmed by the owner

1. Following clang's x86-64 layout for bit-fields, including every integer type as a bit-field's type and a plain
   `int` bit-field being signed.
2. A local aligned to at most 16. Aligning the frame further would cost an instruction in every function, for every
   program, so a local that asks for more is refused rather than served.
3. Overriding initializers are tested only in the suite. Clang's `-Wextra` warns on them and `-Werror` makes that
   fatal, so no compiler test can hold the two compilers to the same answer. The other way would add
   `-Wno-initializer-overrides` to ADR-015's flags.
4. Compound literals with a storage-class specifier, such as `(static int[]){...}`, left for later.

## What this forecloses

- **A bit-field layout of ncc's own.** A record that holds bit-fields has the same bytes under ncc and under clang,
  and a compiler test checks them byte by byte. Changing that would cost the only outside check that bit-field code
  has.
- **Writing a bit-field without touching the rest of its unit.** A write to one bit-field reads and writes the
  bits beside it. Two threads writing neighbors would race, but ncc offers no threads
  ([Compiler.md](../Compiler.md#the-stages)), so nothing can.
