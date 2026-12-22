# ADR-053 — The content of a change to a merge object

**Status:** chosen while building, 2026-12-22, for the owner to confirm. Every number and layout
here becomes permanent with the first content that leaves a test.

## Context

[ADR-048](ADR-048-the-merge-types.md) says what an operation on a merge object is, and left its
bytes to this ADR. [Objects.md](../Objects.md#crdt-types) says a version's stored form is its
operations, and [ADR-043](ADR-043-the-canonical-encodings.md) gives the change that makes a version
no content of its own: a write names a manifest, and the manifest names the chunks. So the
operations of one change are what those chunks hold, and this ADR is their format. AGENTS.md R21
asks for one encoding, and R16 for a ceiling before every allocation.

Two things an operation needs are not known when its bytes are written.

- **Its change's hash.** The change names the manifest, which names the chunks, which hold the
  operations. An operation can't carry the hash of the change it is in.
- **Its height.** ADR-048 has the height computed from the history by whoever applies an
  operation, never taken from the signer.

## Decision

- **The content of a change is a version of two bytes, which is 1, a count of four bytes, and that
  many operations.** A reader refuses another version before it looks at anything else, as
  *unsupported version*. The conventions are those of ADR-043: numbers are little-endian, nothing
  is padded, a list is a count of four bytes and its elements, a value is a length of four bytes
  and the bytes, and a choice is one byte numbered from 1.
- **An operation does not carry its id.** Its change is the one whose content this is, its number
  is its place in the list, counted from 0, and its height is its change's.
- **An operation that is named is written in one of two ways**, and the first byte says which:
  - 1, an earlier operation of this change: its number, four bytes, which is below the number of
    the operation that names it;
  - 2, an operation of another change: that change's hash, 32 bytes, and the number, four bytes.
    The hash is not zero and is not this change's.
- **No height is written.** A reader gives each operation of this change the change's height, and
  asks the history for the height of every other change that is named. Until it has, the name has
  height 0, and a merge type refuses an operation with such a name.
- **An operation is**: its object, which is one byte, 1 for the object itself or 2 followed by the
  name of the put that created a nested one; its kind, one byte; and what the kind holds.

  | Kind | Holds |
  |---|---|
  | 1 Counter's add | the amount, eight bytes, two's complement |
  | 2 Register's write | the value; the writes it replaces, a list of names |
  | 3 Set's add | the element, a value |
  | 4 Set's remove | the adds it takes out, a list of names |
  | 5 Map's put | the key, a value; 1 nothing, 2 a value, or 3 an object and its kind in one byte: 1 counter, 2 register, 3 set, 4 map, 5 sequence; the puts it replaces, a list of names |
  | 6 Sequence's insertion | 1 at the start, or 2 and the name of the element it goes after; the element, a value |
  | 7 Sequence's remove | the elements it takes out, a list of names |

- **One format serves all five types.** The content of a change to a counter is a list of
  operations of kind 1 on the object itself, and so on. Whoever applies it holds the object's type.
- **The ceilings**: 4 MiB and 65,536 operations in one change's content, and ADR-048's 4096 names
  in a list and 65,536 bytes in a value. A count is also held against the bytes that are left
  before anything is reserved for it. Content has at least one operation.
- **One list of operations has one spelling.** Every choice byte is checked, nothing may follow the
  last operation, and the writer refuses what the reader would refuse. The tests and the fuzz
  target hold the two to each other: whatever is read is written back as the bytes it was read
  from.
- **The reader says that content is well-formed, and nothing more.** That a list of names is in
  ascending order, and that a name points backwards, is judged by the merge type when the operation
  is applied, because both need the heights.
- **The code is `Merge/Content.h`**, in `Merge` and not in `Encoding`, so that the types and their
  bytes change together. Its fuzz target is `Fuzz/MergeFuzz`.

## For the owner to confirm

1. **The ceilings on one change**: 4 MiB and 65,536 operations. A larger edit is several changes.
2. **An operation that a merge type refuses does not make its change invalid.** The other
   operations of the change are applied, on every device alike.
3. **Text costs about 13 bytes a character**, before encryption, because each character is an
   insertion. A run of text as one operation is the optimization ADR-048 leaves for later, and it
   takes version 2 of this format.

## What this forecloses

- **Reading content without its change.** The bytes do not say whose they are: a reader is told
  the change's hash and height, and gets them from the history.
- **Applying a change before the changes it names are known**, as far as their heights go. The
  merge types take operations in any order, and the heights are what needs the history.
- **A signer that states a height.** There is no field to state it in.
