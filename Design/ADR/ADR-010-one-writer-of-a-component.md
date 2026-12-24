# ADR-010 — One writer of a component

**Status:** accepted. That there is a library of its own, its name and how far it reaches are the
owner's decisions (2026-12-19). What this records beyond them is its shape, what stayed in the
assembler, and how the move was checked.

## Context

The assembler was the only thing that wrote a component file, and the writing was inside it: the
canonical encoding of an interface's description, the order in which interfaces that name each
other are encoded, the constants pool, the header and the sections
([ADR-005](ADR-005-the-text-form-as-the-assembler-reads-it.md)). The compiler is the next thing
that writes one, and it writes all of the same.

Two fronts that each write the file are two definitions of the format. The risk is not a file the
verifier refuses, which is noticed at once. It is two descriptions of one interface that differ in
a byte, so that the hash that names the interface differs, and a component the compiler built and
a component the assembler built do not link, with nothing wrong in either.

There were two ways to one writer. The compiler could write the text form and hand it to the
assembler's core, which costs no new project and makes every compiled component readable on its
way through. Or the writing could become a library both fronts call. The owner chose the library:
the compiler is then not bound to what the text form can say, and it does not format and re-read
text to reach a format it already holds as data.

## Decision

- **`ComponentWriter` is a static library, `Neuron::ComponentWriter`, with a suite
  `Tests/ComponentWriterTests`.** It may depend on `PCode`, `Crypto` and `CoreLibrary`. `Assembler`
  depends on it, and so does the compiler. `Runtime` does not, and it does not depend on `Runtime`.
- **Parts in, bytes out.** In writing a component it knows no text, no name of a label, a function
  or a constant, and no line number. A front resolves its own names and jumps and hands over
  numbers. [ADR-098](ADR-098-names-and-source-lines.md) has since added the writer of the object of
  names and source lines beside a component. For the component it holds three things:
  - `EncodeInterfaces`: a set of interfaces, as `InterfaceParts`, to each one's description in the
    canonical encoding and the hash that names it. An interface that passes a handle of another
    holds the other's hash, so the function also owns the order they are encoded in and refuses a
    circle. A run names its handle's interface by its place in the set, or as the interface it is
    in.
  - `ConstantPool`: the constants section, with one entry for equal numbers when a front asks for
    the index of a number, and an entry added as it stands when a front asks for that.
  - `WriteComponent`: the header and every section, from `ComponentParts`. It computes every count
    and length in the header from the parts, pads each section and gives each function the place
    of its first instruction.
- **It writes what it is given.** A kind, a shape, a role or a version is written as the number
  handed in, whether or not the design gives that number a meaning, and an instruction is a word.
  It refuses only what it cannot write: a count that does not fit its field, a handle of an
  interface that is not in the set, a circle, and a result over the ceiling the caller stated
  (R16). **The verifier stays the only judge of a component** (R27). A check added to the writer
  is a help to whoever writes the front and is never what the runtime leans on, and a test needs
  to be able to write a component the verifier must refuse.
- **Three things are not written as given**, because the parts have nowhere to say them. A state
  an operation is not allowed in is written as three zero bytes, whatever the two states of the
  step say, and a run that is not a handle is written as naming no interface, whatever its target
  says. *(owner, 2026-12-19)* And zeros at the end of the memory image, past its read-only part,
  are not written, since the memory is zero past the image and the verifier refuses an image
  that ends in one ([ADR-004](ADR-004-what-the-verifier-refuses.md)); the read-only size is
  written as given. A component that breaks any of the three is written by hand, in a test, or
  with `.header` and `.word`.
- **The constants are written in the order given.** The verifier wants them in the order the
  code first loads them. A front that asks `ConstantPool` for each number's index as it emits the
  code gets that order; one that does not is refused by the verifier, not by the writer.
- **An interface is its hash, so one that is in the set twice is named once.** A component may
  list one interface at two places. A third interface with a handle of each names one interface,
  not two, and both runs say the same number. The writer first told them apart by place, and
  wrote one hash twice, which the verifier refuses; the independent review found that. The limit
  of 255 named interfaces is still counted by place, which refuses a little more than it must.
- **The ceiling of `EncodeInterfaces` is for all descriptions together**, not for each: they are
  all part of one component, and each is alive until the file is written.
- **It returns a fault and never throws** ([ADR-002](ADR-002-errors-are-returned.md)):
  `WriteFault`, with the index of the interface it was found in where there is one.
- **What stayed in the assembler** is the text: the lexer, names and labels, the line a fault is
  reported at, the `.header` directive, and the printer. `.header` overrides a field of the header
  after the file is written, by storing into the bytes the writer returned, so the writer has no
  door for a header that disagrees with its sections.
- **`RuntimeTests` may use `ComponentWriter`**, for the same reason it may use `Assembler`
  ([ADR-001](ADR-001-the-first-projects.md)): one test there writes a component from parts and
  has the verifier accept it and the interpreter run it, including a call out through the
  interface the writer encoded.
- **`Tests/RuntimeTests/ComponentBytes.h` stays a writer of its own**, by hand, and is not moved
  onto the library. It is what the verifier's tests are built from, and a verifier tested only
  against files from the one writer would accept whatever that writer and the reader in `PCode`
  agree on, right or wrong.

## How it was tested

Everything here ran in a Linux container, with clang 23 under AddressSanitizer and
UndefinedBehaviorSanitizer and with g++ at `-O2`, against a stand-in for `CppUnitTest.h`. MSVC
built it in CI only.

- **The assembler writes the same bytes as before.** The assembler from before the change and the
  assembler on top of the library were run over the inputs the fuzz runs had collected: 4,647
  texts of which 822 assemble, 551 components of which 210 print and assemble again, and 261
  files for the verifier of which 1 does. For all 5,459 the two gave the same bytes, or the same
  fault at the same line. The assembler's suite, 103 tests, passes unchanged.
- **The library's own suite** holds a description and a whole component written out byte for byte
  from [Components.md](../Components.md#the-interfaces-encoding), so it does not lean on the reader
  in `PCode`, and then reads a larger component back through that reader.
- **Mutation.** 144 single changes to the library's three source files, run against its own suite
  alone: 1 does not compile, 119 are caught. Of the 24 that are not, 20 move a limit that takes
  2³² entries to reach, and 4 change nothing that can be seen: clearing a list that is already
  empty, walking again from an interface that is already encoded, reading an interface's targets
  a second time, and a cast. Two were gaps in the suite, an operation's name of exactly 255 bytes
  and exactly 65,535 operations, and are closed.

## A difference in what is reported

The assembler used to resolve the names of the interfaces a handle is of while it walked them, and
now resolves all of them before the library walks. A text that is wrong in two ways at once, a
name no interface has in one interface and a circle among others, may now be refused for the
other of its two faults. Each fault is still reported at the line it was reported at before. No
input in the corpora above shows the difference.

## What this forecloses

- **The compiler does not write a component by any other route.** Not through the text form, and
  not with an encoder of its own. A compiler that could also print `.pasm` for a reader is a
  convenience that may be added; it is not how a component is made.
- **The writer is not a place for rules.** "The compiler would never emit that" is not something
  the library checks for the runtime, and a second verifier in it would be a second definition of
  what a component may be.
- **The description's encoding has one writer and one reader**, in two projects, which share the
  constants in `PCode` and nothing else. A change to the encoding is a change to both, to the
  version number and to [Components.md](../Components.md#the-interfaces-encoding).
- **The order of the constants section stays the front's** ([ADR-005](ADR-005-the-text-form-as-the-assembler-reads-it.md)):
  the pool keeps entries in the order they were asked for. Two fronts given the same program
  therefore need not write the same file, and a component's hash names the file, not the program.
