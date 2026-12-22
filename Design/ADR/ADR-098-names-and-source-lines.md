# ADR-098 — Names and source lines beside a component

**Status:** accepted. That the object is separate, names its component by hash and holds functions'
names, each instruction's file and line and data labels' names is the design's
([Components.md](../Components.md#the-component-file)). The format and the rest below are this
record's.

## Decision

- **The object is one flat file**, little-endian and unpadded: a mark (`NCNAMES` and a zero), a
  version, the component's hash, then the files, the functions and the data. The layout is in
  [PCode/NameObject.h](../../PCode/NameObject.h).
- **The component is named by `HashOf(HashKind::Component, file)`** (ADR-008). Whoever looks a
  fault up compares it first: names of another build give a wrong line with no other sign of it.
- **A line, and no column.** Words side by side from one line are one run, so the object grows with
  the lines of the source and not with the instructions.
- **The reader is in `PCode`** and the writer in `Tools/ComponentWriter`, as for the component. The
  runtime can then read the object without depending on a tool. `PCode` takes no hash, so the
  object's hash is 32 bytes to it.
- **What the reader takes, the writer gives back byte for byte.** The reader refuses runs that do
  not cover a function once, data out of order, a count that asks for more than is there, and any
  name with a control character, so that a name can be printed to a console as it is. The fuzz
  target `NamesFuzz` holds the round trip.
- **ncc writes the object always**, as `<name>.names` beside `<name>.component`, before the
  component. There is no switch for it: the component's bytes do not depend on it.
- **Names of files are as ncc was given them.** A source named by an absolute path puts that path
  in the object, which is one more reason the object does not travel with the component.

## What this does not do

- **Nothing prints a fault's line yet.** The runtime service and the instance program report the
  kind, the function's number and the instruction's index as before. Printing the lines there, and
  deciding where those programs find the object, is later work.
- **One place, no chain of calls.** A fault report holds the innermost function only
  (`Runtime::FaultReport`). A fault in `strlen` is traced to the library's line, and nothing says
  which line of the app called it. Changing that changes what an instance reports, and is not
  decided here.
- **Data names are recorded and nothing reads them.** The assembler's printer still prints `f1` and
  `L`, and no data label.
- **The assembler writes no object.** Its text has names, and could.
- **The object is not signed**, and nothing but the hash ties it to its component. It is what the
  holder of the source wrote, and is trusted as far as whoever gave it to you.

## How it was tested

`ComponentWriterTests` writes an object whose bytes are spelled out by hand and reads it back, and
holds every refusal. `NccCoreTests` runs programs that fault on the interpreter and looks the fault
up, and holds that the same program under another file name and other line numbers gives the same
component. Built and run with g++ under AddressSanitizer and UndefinedBehaviorSanitizer in the
container, and `NamesFuzz` with clang's libFuzzer; MSVC builds it in CI only.
