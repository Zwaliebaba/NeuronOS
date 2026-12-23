# The compiler

**Status:** accepted by the owner, 2026-12-22. It was written as a draft on 2026-12-19 and brought
up to date with `main` the same day, after the tools moved to `Tools/`. All of [the
stages](#the-stages), 1 to 3c, are built, as of 2026-12-20. [ADR-012](ADR/ADR-012-ncc-stage-one.md)
records stage 1: what was built, what it took from this draft, and what it chose where this draft
was silent. The later stages have ADRs of their own, linked where each stage is described. The
owner's decisions are marked *(owner)*: five of that day, and later the reference compiler, the
split of stage 2 and the shape of the allocator. Everything else was proposed here, and the points
that needed the owner are gathered in [Open, for the owner](#open-for-the-owner); the owner
confirmed their proposals the same day. It builds on [Components.md](Components.md), which says what
the compiler accepts and what it writes, and on [ADR-004](ADR/ADR-004-what-the-verifier-refuses.md),
[ADR-009](ADR/ADR-009-calls-across-an-interface.md),
[ADR-010](ADR/ADR-010-one-writer-of-a-component.md) and
[ADR-011](ADR/ADR-011-development-tools-live-in-tools.md).

## What this document is for

*(owner)* **The compiler is called ncc.** That is the command a developer types, and the name it
goes by in prose.

[Components.md](Components.md#the-compiler) settles the two ends: ordinary C23 goes in, and one
component file comes out. It says nothing of what lies between. This document does: the phases,
what each holds, how C is laid onto slots and onto the instance's memory, the order the language
is built in, and how the result is tested.

What the request called a P-code executable is a component whose sources define `main`. It
exports the interface `NcProgram`, and whoever starts it calls the one operation of that
interface ([Components.md](Components.md#writing-an-interface)).

## What simple means

- *(owner)* **The language is not cut down: it is built in stages.** The target stays ordinary
  C23, as Components.md has it. What is simple is the compiler, not the C it accepts.
- **There is no optimizer and no second form of the program.** The compiler reads C into a tree
  that carries types, and writes instructions straight from that tree. P-code names up to 65,536
  slots in three fields, which is the shape an intermediate form would have had, so one would say
  the same thing twice.
- **The compiler is not trusted** (AGENTS.md R27). A mistake in it gives a wrong program, and the
  verifier and the interpreter still hold that program to every rule. So where a simpler compiler
  costs speed or size in what it writes, simple wins. Where it would cost a wrong result, it
  never does.
- **What that costs is known in kind and not in size.** Every condition is a comparison and then
  a jump, every index is widened and scaled each time, and nothing is kept from one statement to
  the next. The [example](#an-example) shows it. How much slower that is has not been measured,
  and optimization stays deferred ([Components.md](Components.md#deferred)).
- **Slots cost steps as well as room.** A call is charged one step for each slot of the frame it
  makes, which the runtime zeroes ([Components.md](Components.md#the-p-code-machine), *Counting
  steps*). A compiler that gives every local a slot of its own for the whole function pays that
  at every call, and an app's budget is counted in those steps.
- **The same sources give the same component, byte for byte.** A manifest names a component by
  its hash, so a build that differed from one run to the next would make a different component
  each time. Nothing in the core reads a clock, a path of the machine it runs on, or an order
  that depends on an address or a hash (AGENTS.md R21 names the same things for another reason).
- **It reports several errors, and stops at 20** *(owner)*. Each unit is read to its end: the
  parser skips what is left of a statement, a member or a declaration with an error in it, and
  goes on. What comes after reading runs only when reading found none, and stops at its first
  ([ADR-028](ADR/ADR-028-several-errors-from-one-compile.md)).
- **It warns of four things, and a warning fails nothing** *(owner)*: a local or a parameter
  nothing uses, an implicit conversion that may change a value, a `case` the statement before it
  falls into, and a comparison that makes a signed value unsigned. The component is the same with
  or without them. The app's library raises none, so CI, which builds with `/warnaserror`, fails
  on one ([ADR-029](ADR/ADR-029-what-ncc-warns-of.md)).

## Where it lives

Three projects, added when the first code is written and not before.

| Project | Directory | Kind | Holds | May depend on |
|---|---|---|---|---|
| `NccCore` | `Tools/NccCore` | static library, `Neuron::NccCore` | ncc's core: sources in memory to a component's bytes in memory | `ComponentWriter`, `PCode`, `Crypto`, `CoreLibrary` |
| `Ncc` | `Tools/Ncc` | executable, `Neuron::Ncc` | ncc's front: reads the source files, calls the core, writes the component | `NccCore` and what it may depend on |
| `NccCoreTests` | `Tests/NccCoreTests` | unit-test DLL | The suite. It also runs what it compiled | `NccCore` and what it may depend on, and `Runtime` |

- *(owner)* **The compiler's core and its front are development tools, and live in `Tools/`**
  ([ADR-011](ADR/ADR-011-development-tools-live-in-tools.md)), beside `ComponentWriter`, the
  assembler and `Pasm`. Their suite is in `Tests/`, where every suite is. Their namespaces
  are named for the project, `Neuron::NccCore` and `Neuron::Ncc`, and not for the directory.
- **Adding them is one change** (AGENTS.md §6): the directories; `NeuronCore.slnx`, with the two
  tools in its `/Tools/` folder and the suite in `/Tests/`; `.clang-tidy`'s `HeaderFilterRegex`,
  which names each tool by its directory, `Tools[/\\]NccCore` and `Tools[/\\]Ncc`; and in
  `Build/CheckProjectFiles.py` the directories in `PROJECTS`, the edges in
  `ALLOWED_DEPENDENCIES`, and `Ncc` in `APPLICATION_PROJECTS` and `TOOL_FRONT_PROJECTS`.
  AGENTS.md §2 and ADR-001's table name every project, so they change with it.
- **The front's project is `Ncc`, and the command is `ncc`.** A project and its directory are
  PascalCase, with an acronym written as a word (AGENTS.md R4, R7), so the build makes `Ncc.exe`.
  Windows looks a command up without regard to case, so typing `ncc` runs it, and no rule is bent
  to spell the file in lower case.
- *(owner)* **The core carries the name too: `NccCore`.** It is ncc's core and nothing else, and a
  generic `Compiler` would say nothing about which. It is two projects and not one because the
  core touches no platform, so that it is unit-tested and fuzzed, and the front reads and writes
  the files (AGENTS.md R13); a unit-test DLL can't link an executable either.

- *(owner)* **The compiler writes a component through `ComponentWriter`, and by no other way**
  ([ADR-010](ADR/ADR-010-one-writer-of-a-component.md)). It hands over finished parts: each
  interface as its operations and runs, each function as its words, the constants, the memory
  image and the numbers of the header. It never writes the text form to make a component.
- **`ComponentWriter` resolves nothing, so the compiler does.** A jump's target, a function's
  number and the address of data are numbers by the time a word is made. The compiler needs no
  help with that from the assembler, and the assembler none from it.
- **`NccCore` does not depend on `Runtime` or on `Assembler`.** A test that compiles a program
  and runs it lives in `NccCoreTests`, which is allowed `Runtime` for that, as `RuntimeTests`
  is allowed `Assembler` ([ADR-001](ADR/ADR-001-the-first-projects.md)).
- **Looking at what the compiler wrote needs nothing new.** `Pasm print` prints any
  component as text ([ADR-005](ADR/ADR-005-the-text-form-as-the-assembler-reads-it.md)).
- **The front is the only part that touches a file** (AGENTS.md R13). It has no suite of its own,
  like `Pasm`.

The core is one function. This shows its shape and is not its final spelling.

```cpp
// Tools/NccCore/Compiler.h
namespace Neuron::NccCore
{

/// One file of the set: a name as an `#include` would write it, and its bytes.
struct SourceFile
{
  std::string_view name;
  std::span<const std::uint8_t> bytes;
  bool isCompiled = false; // a file that is compiled, not one that is only included
};

/// What a build states because it can't be worked out. Zero means: work it out, or take the default.
struct CompileOptions
{
  std::uint64_t memoryBytes = 0;
  std::uint64_t stackBytes = 0;
  std::uint64_t frameSlotCount = 0;
  std::uint64_t callAreaBytes = 0;
};

struct CompileOutput
{
  std::vector<std::uint8_t> component;
  NameTable names; // each function's name, each instruction's file and line, each data label
};

struct CompileFailure
{
  std::vector<CompileError> errors; // in the order they were found: no more than 20 (ADR-028)
  bool isStopped = false;           // there was one more
};

[[nodiscard]] std::expected<CompileOutput, CompileFailure> Compile(std::span<const SourceFile> _sources,
                                                                   const CompileOptions& _options) noexcept;

} // namespace Neuron::NccCore
```

## From sources to a component

Each phase runs once, over everything, and hands the next a whole result.

| Phase | Takes | Gives |
|---|---|---|
| The preprocessor | The source set | For each compiled file, its tokens, each with the file and line it came from |
| The parser | One file's tokens | A tree of declarations, statements and expressions in which every expression has its type and every conversion is written out |
| Joining | Every file's tree | One program: each external name with its one definition |
| Reaching | The program | The functions and data that something can reach |
| Laying out | What was reached | An address for every piece of data, a number for every function, and the memory image |
| Generating | One function's tree | Its words, its slot count, and the file and line of each word |
| Describing | The interfaces declared | Each interface as `InterfaceParts`, and each call across one |
| Writing | All of the above | The component's bytes, through `ComponentWriter` |

### The source set

- **The core is given every file at once, as names and bytes.** A name is a relative path
  written with `/`. An `#include` is found in the set by its name and nowhere else: first beside
  the file that includes it when it is written in quotes, then from the top of the set.
- **The front gathers the set.** It is told which files to compile and which directories hold
  headers and the library, and it hands over every file under those directories. It can't know
  which headers a compile will ask for without preprocessing, and the world is closed and small,
  so it does not try.
- **A file is UTF-8.** Any other byte sequence is an error at the byte where it stands.
- **A resource is bytes for `#embed` and nothing else** *(owner)*. The front adds every file under
  each `--embed-dir`, as gcc and clang spell it, as a resource: its bytes are never read as text,
  and `#include` never finds it. `#embed` looks beside the file that has it when the name is in
  quotes, and then in the embed directories ([ADR-023](ADR/ADR-023-stage-3a-language.md)).

### The preprocessor

- **It is a full C23 preprocessor from the first stage.** An interface is a header whose markers
  are macros with arguments ([Components.md](Components.md#writing-an-interface)), so nothing an
  app includes can be read without one.
- **It works on tokens, not on text.** A macro's expansion is tokens that keep the place they
  were written at, so an error inside an expansion is reported where the macro was used and can
  say where it was defined.
- **`__DATE__` and `__TIME__` are fixed texts**, the same in every build. C23 allows that where
  the time is not available, and here it never is.
- **`__FILE__` is the name the file has in the set**, never a path of the machine.
- **`#pragma once` is honored**, since the drafted headers use it. Every other `#pragma` is an
  error until one is given a meaning, so that a misspelled one is not silently dropped.

### The parser

- **It is written by hand, as one function for each rule of the grammar.** Expressions go by
  precedence in one loop. C can't be parsed without knowing which names are types, so the parser
  keeps the tables of names as it goes and checks what it reads in the same pass.
- **What it builds is checked and complete.** Every expression has its type, every conversion C
  makes without being asked is a node of its own, every name is joined to its declaration, and
  every constant expression C requires has its value. The phases after it report no errors of
  the language: what they can still refuse is a size.
- **A type is one entry in a table, and equal types are one entry.** Whether two types are the
  same is then a comparison of two numbers.
- **Nodes and types live in standard containers and name each other by index.** Nothing is
  allocated one node at a time, and the count of each is held under a ceiling (AGENTS.md R16).
- **Every function's whole body is read before any of it is written as P-code.** Whether a local
  ever has its address taken decides where it lives, and that is only known at the closing
  brace.

### Joining and reaching

- **Each compiled file is a translation unit, as C has it.** A `static` name belongs to its file,
  and a macro does not pass from one file to the next.
- **External names are joined by the compiler, since there is no linker.** A name defined twice,
  or used and defined nowhere, is an error. So is a name that two files declare with types that
  do not agree, which a linker would have let through.
- **Only what can be reached is written.** The walk starts at the functions that carry out the
  exported operations, and follows every call, every address taken and every initializer. An
  app's library reaches it as source ([Components.md](Components.md#the-compiler)), and without
  this every component would hold all of it.
- **What is not reached is still checked.** An error in a function nobody calls is an error.
- **Functions are numbered from 1** in the order of the files as given and of the definitions in
  each, and the functions the compiler makes itself come last. Data is laid out in the same
  order.

### The memory

An instance's memory has one size and begins at address 65,536
([Components.md](Components.md#the-p-code-machine)). The compiler divides it:

| Part | Holds | In the memory image |
|---|---|---|
| Read-only | String literals, and objects with static storage whose type is `const` | Yes |
| The stack | Locals that live in memory. It grows downwards, towards the read-only part | Yes, as zeros |
| Data | Objects with static storage that begin as something other than zero | Yes |
| Zero data | Objects with static storage that begin as zero | No |
| The heap | What the library's allocator gives out | No |
| The call area | The values of a call that enters the component, which the runtime puts there | No |

- **The stack lies directly above the part that can't be written, and grows towards it.** A stack
  that runs out then writes to a byte that can't be written, or to an address below the memory,
  and the instance stops at that instruction with fault 2 or fault 1. No check is compiled in.
  With the stack anywhere else, running out would overwrite the heap or the data, and turn up
  later as a wrong value.
- **That costs the stack's size in every component file**, because the memory image runs from
  the first address to the last byte that is not zero, and the data lies above the stack
  ([Open](#open-for-the-owner)).
- **Addresses are final when code is generated.** The memory always begins at the same address,
  so the address of a string or of a global is a number the compiler knows. Nothing is fixed up
  afterwards.
- **A pointer in an initializer is that number in the image**: the address of data, or the number
  of a function.
- **The memory size, the stack, the frame slots and the call area are stated by the build where
  they can't be worked out.** The call area can be when no exported operation takes or returns a
  counted array: it is then the largest any one operation needs
  ([ADR-009](ADR/ADR-009-calls-across-an-interface.md)). The frame slots can be when no function
  reached calls itself, directly or through others, and none is called through a pointer: they
  are then the deepest chain of calls. Otherwise each has a default, which is a named constant
  chosen with the first programs that run.

### Slots

- **A function's slots are, in order:** the stack's address; where to put the result, if the
  function returns a struct or a union; its parameters; the address of its further arguments, if
  it takes a varying number; its locals; and then the slots its expressions need.
- **The stack's address is every function's first parameter.** A function that needs room in
  memory subtracts from its own copy, and a function that calls another passes its copy on.
  Nothing is restored on return, and nothing an app writes through a bad pointer can move the
  stack, because a slot is not in the memory.
- **A local lives in a slot unless it can't.** It lives on the stack in memory if its address is
  taken, or if it is an array, a struct or a union.
- **Each local has a slot of its own for the whole function.** The slots that expressions need
  are taken and given back as a stack, and are free again when the statement ends. The
  function's slot count is the most that were in use at once. Every call of the function costs
  that many steps, so the count is kept as low as this scheme allows and no lower: reusing the
  slot of a local whose life has ended is an optimization, and deferred.
- **A function that needs more than 65,536 slots is refused**, in the first version. Components.md
  leaves it to the compiler to reuse slots or keep values in memory instead. A function that
  large has not been met.
- **Every function has at least one slot**, which the verifier requires
  ([ADR-004](ADR/ADR-004-what-the-verifier-refuses.md)). Here that is always so.
- **A value of 32 bits or fewer is held with the upper half of its slot all zeros, or all copies
  of bit 31.** Every way such a value gets into a slot keeps to that: a 32-bit instruction leaves
  zeros, a load widens as its name says, and a number that arrives from the runtime is widened as
  a load widens it ([ADR-009](ADR/ADR-009-calls-across-an-interface.md)). The one case that would
  break it is narrowing a 64-bit value, and there the compiler writes `zext32`. So `jz` and `jnz`,
  which look at all 64 bits, give the right answer for an `int`.
- **A `char` or a `short` in a slot is already widened to 32 bits**, as its type says: C computes
  with nothing narrower. Storing to it narrows again, with `sext8to32`, `zext8` and their kind.
- **Widening to 64 bits is always its instruction**: `sext32to64` for a signed value and `zext32`
  for an unsigned one. Leaving it out where the upper half is known is an optimization, and
  deferred.

### Instructions

- **An expression is generated into a slot that whoever asked for it names.** So `a = b + c`
  with all three in slots is one instruction, with no copy after it.
- **Operands are evaluated from left to right, and arguments too.** C leaves the order open. One
  fixed order is one result, and a test must not depend on it, because a reference compiler may
  choose another.

| In C | In P-code |
|---|---|
| `+` `-` `*` | `add`, `sub`, `mul`, in 32 or 64 bits by the type; `fadd` and its kind for floating point |
| `/` `%` | `divs`, `rems` for a signed type; `divu`, `remu` for an unsigned one; `fdiv` |
| `<<` `>>` | `shl`; `shrs` for a signed type, `shru` for an unsigned one |
| `&` `\|` `^` `~` | `and`, `or`, `xor`; `~` is `xor` with all ones |
| `<` `<=` | `lts`, `les`, `ltu`, `leu`, `flt`, `fle` |
| `>` `>=` | The same with the two slots swapped |
| `==` `!=` | `eq`, `ne`, `feq`, `fne` |
| `&&` `\|\|` `?:` `!` | `jz` and `jnz` around the parts; a value that is needed is 0 or 1 |
| A condition | The comparison into a slot, then `jz` or `jnz`. A floating-point condition is `fne` against zero first, so that minus zero is false |
| `-x` | `sub` from zero; for floating point, `xor` on the sign bit |
| A conversion | `sext…`, `zext…`, `f32to64`, `f64to32`, `i32stof64` and their kind; to `bool`, `ne` against zero |
| `*p`, `a[i]`, `s.m`, `p->m` | A load or a store of the width and the sign of the type. A member's offset goes in the instruction's `n` when it is at most 65,535, and is added to the address first when it is more |
| `p + i`, `p - q` | The index widened to 64 bits and multiplied by the element's size; the difference divided by it |
| Assigning a struct; starting one as zero | `copy`; `fill` |
| A constant | `const32`, `const64`, or `constw` with an entry of the constants |
| Calling a function by name | `call` |
| Calling through a pointer | `callp`, or `callpv` when nothing comes back |
| Calling an imported operation | `calli` ([Interfaces](#interfaces)) |
| `if`, loops, `break`, `continue`, `goto` | `jz`, `jnz`, `jmp` |
| `switch` | A chain of `eq` and `jnz`, as Components.md has it |
| `return` | `ret`, `retv` |

- **A jump is written with its target empty and filled in when the function ends.** That is the
  only thing that is ever patched, and it is patched before the function's words leave the
  generator.
- **Running off the end of a function that returns a value returns zero.** C only leaves it
  undefined if the caller uses the value, and `main` is defined to return 0 that way. The
  verifier wants every function to end in a return or a jump, so one is always written.

### Calls

- **The arguments are generated into a run of slots, side by side**, because `call` copies a
  run. The run is the stack's address, then where the result goes if there is one in memory,
  then the arguments.
- **A struct or a union passed by value is copied by the caller** into room on its own stack,
  and the address of the copy is the argument. One that is returned is written by the function
  to the address it was given ([Components.md](Components.md#the-p-code-machine)).
- **A function that takes a varying number of arguments is passed one more slot**: the address
  of a block on the caller's stack that holds the further arguments, 8 bytes each. `va_arg`
  reads one and moves on. A struct among them is there as the address of a copy.
- **A function pointer is the function's number, and zero is the null pointer.** `callp` checks
  the count of slots and whether a value comes back, and that count includes the slots the
  compiler adds. So calling through a pointer of a type that does not fit, which C leaves
  undefined, mostly stops the instance with fault 5.

### An example

```c
int Sum(const int* _values, int _count)
{
  int total = 0;
  for (int index = 0; index < _count; ++index)
  {
    total += _values[index];
  }
  return total;
}
```

What the compiler described here writes for it, printed as text:

```
.function Sum returns params 3 slots 7
    ; s0 the stack, s1 _values, s2 _count, s3 total, s4 index, s5 and s6 for the expressions
    const32    s3, 0
    const32    s4, 0
test:
    lts32      s5, s4, s2
    jz         s5, done
    sext32to64 s5, s4
    const32    s6, 2
    shl64      s5, s5, s6
    add64      s5, s1, s5
    ld32s      s5, s5, 0
    add32      s3, s3, s5
    addi32     s4, 1
    jmp        test
done:
    ret        s3
.end
```

Ten instructions run for each element. A compiler that kept the address of the element in a
slot and stepped it would run five. That difference is what simple costs.

### Interfaces

How an interface is written is in [Components.md](Components.md#writing-an-interface). This is
what the compiler makes of it.

- **An interface is a struct type that carries the interface marker**, and its operations are the
  functions marked as a read or a write whose first parameter is a pointer to that type, in the
  order they are declared. A function that takes such a pointer and has no marker is an ordinary
  function.
- **An operation's name, in the description, is the function's whole name**: `JournalOpen`, not
  `Open`. A rule that cut the interface's name off the front would be one more thing that had to
  be the same everywhere, and the name is part of the hash ([Open](#open-for-the-owner)).
- **No two operations of an interface have one name, and no name is a keyword of C.** The
  verifier refuses the first ([ADR-004](ADR/ADR-004-what-the-verifier-refuses.md)) and leaves the
  second to the compiler. Both hold by construction here: an operation's name is the name of a C
  function, which is unique among the external names and can't be a keyword.
- **A component exports an interface when its sources define every operation of it**, and
  imports one when they call an operation and define none. Defining some and not others is an
  error. An interface that is neither is listed only if another one names it.
- **`NcProgram` is exported when a compiled file defines `main`.** The operation is carried out
  by a function of the library, written in C, which makes `argc` and `argv` from the bytes it
  was passed and calls `main`. That is all the compiler knows about `main`.
- **The compiler turns each interface into `InterfaceParts`** and gives the set to
  `EncodeInterfaces`. A struct becomes its runs: the compiler walks the struct's members in order
  of their places, and joins two runs of one kind that lie side by side, which the verifier
  requires ([ADR-004](ADR/ADR-004-what-the-verifier-refuses.md)).
- **A type that may not cross is refused where the operation is declared**, with the reason: a
  pointer without a count, a struct that holds a pointer, an enum that does not state its type,
  a union.
- **A call of an imported operation is a `calli` in place.** The arguments are generated into the
  slots that `calli` reads, in the order the interface gives them, whatever order the C
  parameters stand in. The slot that receives the outcome and its detail is the 8 bytes of the
  `NcResult` the call returns.
- **For each exported operation the compiler writes a small function of its own** that the
  exports section names. It takes the slots the runtime passes, puts the top of the stack in the
  first slot, calls the C function with its parameters in their C order, and returns the
  `NcResult` it wrote as one slot. Reordering the slots, the stack's address and the result that
  C returns through memory are all dealt with there, so the C function is an ordinary function
  that the component's own code may also call.
- **The slot the handle arrives in is zero for now, and the function overwrites it** with the top
  of the stack. What a component is told about its caller waits for handles as values
  ([Components.md](Components.md#the-compiler)).
- **Of the `NcResult` an exported function returns, only the detail reaches the caller**, and
  only when it is zero or 256 and up. Across a fused link a call that was carried out is *done*,
  whatever outcome the C function named ([ADR-009](ADR/ADR-009-calls-across-an-interface.md)).
  The compiler passes the result on as the function wrote it and adds no rule of its own.
- **An answer that is not the operation's results stops the instance**, with fault 8, at the
  instruction that returned it ([ADR-009](ADR/ADR-009-calls-across-an-interface.md)): a `bool`
  result that is neither 0 nor 1, or a counted array whose count is more than its room. The
  compiler stores a `bool` as 0 or 1, so only code that writes the bytes through another type, or
  a count it did not check, reaches it. The runtime makes that check, and the compiler adds none
  to the function it writes.
- **The handle for an import is a number the compiler knows**: imports are numbered from 1 in
  the order their interfaces are first declared in the files as given. The source asks for it
  through one marker of the NeuronCore header, drafted here as `NC_IMPORT(Type)`, which the
  compiler replaces with that number.
- **A call that can never be in order is an error.** Components.md has the compiler check what it
  can see of a protocol. Stage 3c follows the handle of each import through one function, from
  any state its protocol can reach, and refuses a call no state it can be in allows. That is a
  help and not the enforcement ([ADR-026](ADR/ADR-026-stage-3c-protocol-check.md)).

```c
static const uint8_t TEXT[] = "hello\n";

NcResult result = NcConsoleWrite(NC_IMPORT(NcConsole), NcConsoleStreamOutput, TEXT, 6);
```

```
    const32 s5, 1        ; the handle of the first import
    const32 s6, 1        ; NcConsoleStreamOutput
    const32 s7, 65536    ; TEXT, in the part that can't be written
    const32 s8, 6
    calli   s4, NcConsole.NcConsoleWrite    ; s4 = the outcome and its detail
```

### Names and lines

- **The generator notes the function, the file and the line of every word it writes, from the
  first version.** Adding that later would mean going back through every place a word is made.
- **The core writes those notes as the object beside the component**
  ([ADR-098](ADR/ADR-098-names-and-source-lines.md)), and the front writes it to a file: the
  component's name with `.component` replaced by `.names`.

## What C means here

**What the standard leaves to the implementation**

| Question | Here |
|---|---|
| The sizes of the types | LP64: `int` 32 bits, `long` and a pointer 64 ([Components.md](Components.md#the-p-code-machine)) |
| `char` | Signed, 8 bits |
| `long double` | `double` |
| `wchar_t`, `char32_t`; `char16_t` | 32 bits; 16 bits |
| `_BitInt(N)` | At most 64 bits wide. It takes 1, 2, 4 or 8 bytes, the fewest that hold N bits, aligned to its size ([ADR-023](ADR/ADR-023-stage-3a-language.md)) |
| Shifting a negative number right | Copies the sign bit |
| Converting to a narrower signed type | Keeps the low bits |
| An enum that does not state its type | `int`, or the first of `unsigned`, `long`, `unsigned long` that holds its values |
| A struct | Its members in order, each at the next multiple of its own alignment. The largest alignment is 8, unless `alignas` asks for more: up to 4096 for an object with static storage, 16 in the frame ([ADR-018](ADR/ADR-018-stage-2a-language.md)) |
| A bit-field | As the System V ABI for x86-64 lays it out: from the low bit of a unit of its declared type, starting the next unit rather than crossing one. Any integer type may hold one, and a plain `int` bit-field is signed ([ADR-018](ADR/ADR-018-stage-2a-language.md)) |
| The source and execution character sets | UTF-8 |
| A pointer as an integer | The address; for a function, its number |
| `main` | `int main(void)` or `int main(int, char**)` |

**What the standard leaves undefined.** Components.md
[defers](Components.md#deferred) what the compiler does with it. The answer proposed here is the
one a compiler without an optimizer gives anyway: **it never reasons from what C leaves undefined.
Each construct becomes its instruction, and gets whatever that instruction does.**

| In C | What happens |
|---|---|
| Signed overflow | Wraps |
| A shift by the width or more, or by a negative count | The count is taken modulo the width, which for a `_BitInt` is its slot's |
| Division by zero | Fault 3 |
| The most negative number divided by −1 | Wraps |
| A null pointer, followed | Fault 1 |
| A write to a string literal or a `const` object | Fault 2 |
| An access past the end of an array, still inside the memory | Reads or writes the component's own data |
| A floating-point number too large for the integer it is converted to | Saturates |
| A local read before it is set | Whatever its slot or its bytes last held. The same on every run |
| A stack that runs out | Fault 2 or fault 1 ([The memory](#the-memory)) |
| Calls too deep for the frame slots | Fault 4 |

- **None of that is a promise to whoever writes an app.** It is what makes a run give the same
  result on every machine ([Execution.md](Execution.md#checking-results-by-re-running)). A test
  program stays inside what C defines.
- **A constant the compiler works out is what the instruction would have given.** C requires
  some expressions to be worked out while compiling: the size of an array, a `case`, what a
  static object starts as. The compiler does so by P-code's rules, with wrapping, saturating and
  the one pattern for a result that is not a number. Every other expression is left to its
  instruction, so that there is as little as possible to keep in step
  ([Open](#open-for-the-owner)).
- **A division by zero in a constant that C requires is an error.** Anywhere else it is compiled,
  and stops the instance if it is reached.

## What the compiler knows beyond a header

Components.md has each such addition be an ADR, and defers the attributes the macros expand to.
This section stands in for that ADR.

- **Each marker expands to a C23 attribute with the prefix `nc`**: `[[nc::interface(fused)]]`,
  `[[nc::states(Type)]]`, `[[nc::read]]`, `[[nc::write]]`, `[[nc::protocol(from, done, none)]]`,
  `[[nc::count(parameter)]]`, `[[nc::room(room, outCount)]]`, `[[nc::lend]]`, `[[nc::give]]`. Each
  stands where the drafted headers already put its macro, which C23's grammar allows.
- **An attribute may name a parameter that comes after it**, as `NC_COUNT(_byteCount)` does. The
  compiler keeps the attribute's tokens and reads them when the parameter list is complete.
- **ncc defines one macro that no other compiler does, `__NCC__`**, and the NeuronCore header goes
  by it to choose between the attributes and nothing. A name that begins with two underscores is
  the implementation's to define, which ncc is.
- **Some instructions have no spelling in C**, and the library needs them. Each is a function
  declared in one header of the library and marked as built in, and a call of it becomes the
  instruction:

  | The library's | Becomes |
  |---|---|
  | `memcpy`, `memmove`; `memset`; `memcmp` | `copy`; `fill`; `compare` |
  | `__nc_sqrt`, `__nc_sqrtf` (`sqrt` and `sqrtf` are ordinary functions that set `errno` and then use them) | `fsqrt64`, `fsqrt32` |
  | The bit counts of `<stdbit.h>` | `clz`, `ctz`, `popcnt` |
  | The upper half of a product | `mulhs64`, `mulhu64` |
  | The last step of `exit`; `abort` | `end`; `stop` |
  | `va_start` and `va_arg`, as `__nc_va_start` and `__nc_va_arg` | Reading the slot of further arguments; a load and a step of 8 ([ADR-019](ADR/ADR-019-stage-2a-library.md)) |
  | The handle of an import | Its number |
  | Where the heap begins and ends: `__nc_heap_begin`, `__nc_heap_end` | Two addresses the compiler knows ([ADR-017](ADR/ADR-017-the-allocator.md)) |

- **`retryi` is spelled `NC_RETRY(call)`**, which `Nc.h` makes `__nc_retry(call)`: the call, made as a
  retry of the write that is unresolved on its handle. The call is of a write on a splittable
  interface this component imports, and anything else is an error
  ([ADR-047](ADR/ADR-047-asking-for-a-retry-in-c.md)).
- **`lookupi` is spelled `NC_LOOK_UP(call)`**, in the same way and under the same rules, and asks what
  became of that write ([ADR-116](ADR/ADR-116-looking-an-outcome-up.md)).

## The stages

Each stage ends with programs that run on the interpreter. The pipeline is whole from the first
stage. A later stage adds language and adds no phase.

| Stage | What it adds | What then runs |
|---|---|---|
| 1 | Every phase above. The preprocessor in full. Integers, `bool`, pointers, arrays, structs, enums, `typedef`, functions and function pointers. Every statement. Static objects with constant initializers, and string literals. What the drafted headers use of C23: attributes, an enum that states its type, `constexpr` objects, `nullptr`, `static_assert`. Importing and exporting interfaces, and `main`. Of the library: starting a program, writing text to the console, the block routines, `exit` and `abort` | A program with `main` that computes with integers and prints |
| 2a | Functions with a varying number of arguments. Unions and bit-fields. Initializers that name what they set, and compound literals. `alignas` and `alignof`. Of the library: `printf` and its kind for integers and strings, the allocator, strings and character classes | Command-line C that computes with integers |
| 2b | `float` and `double`, and `printf` for them | Ordinary command-line C |
| 3 | The rest of C23: `_Generic`, `typeof`, `auto`, `_BitInt` up to 64 bits, `#embed`, wide and UTF-8 characters and strings, variably modified types. The check of a call against its protocol. Of the library: `<stdbit.h>`, `<stdckdint.h>`, and the mathematics Components.md defers | What is left |

- **Stage 1 is the smallest that prints, and it is not small.** Printing goes through
  `NcConsoleWrite`, which returns a struct, is declared with attributes in a header, and is
  reached through `calli`. So structs, the whole preprocessor and interfaces can't wait.
- **`printf` is in stage 2** because it takes a varying number of arguments. Stage 1's programs
  print with routines that take a string or a number.
- **Stage 2 is split, and floating point comes last** *(owner)*. Floating point is where an
  expectation its author only believes is most likely to be wrong, so 2b comes after the
  reference compiler is in place, and every program it adds is a compiler test.
- **The allocator is written in C, in `Apps/Libc`** *(owner)*: `malloc`, `free`, `realloc` and
  `calloc` over a free list in the component's heap, whose size is fixed when it is built.
  `malloc` gives a null pointer when the heap can't hold what is asked for. P-code is not
  changed, and the runtime only bounds the region
  ([ADR-017](ADR/ADR-017-the-allocator.md)).
- **Stage 2a's language follows the reference compiler where C leaves a choice**: unions, bit-fields,
  designators, compound literals and `alignas`, with the ceilings each needs
  ([ADR-018](ADR/ADR-018-stage-2a-language.md)).
- **Stage 2a's `printf` fails on what it cannot print**: a floating conversion returns a negative
  number until stage 2b. `va_list` points into the block of further arguments, and the library has
  one locale and no `errno` yet ([ADR-019](ADR/ADR-019-stage-2a-library.md)).
- **Stage 2b's constants are refused rather than rounded to the end of the range**: a floating constant that
  overflows, or that is nonzero and underflows to zero, is an error. A floating value may be in an integer constant
  expression only as what a cast converts. `float` and `double` are worked out at compile time by P-code's rules, and
  the reference compiler does not fuse a multiply and an add ([ADR-020](ADR/ADR-020-stage-2b-floating-point.md)).
- **Stage 2b's library prints and reads the exact value** *(owner)*: `printf`'s floating conversions and `strtod`
  round once, from the exact binary or decimal value, on big integers, so the digits are the ones glibc prints.
  `<math.h>` has the routines whose result is exact, and no routine sets `errno`, which the library does not have yet
  ([ADR-021](ADR/ADR-021-stage-2b-library.md)).
- **Stage 3 is split into the language, the library and the protocol** *(owner)*: 3a, 3b and 3c, one pull request for
  each piece. Stage 3a infers no more than C23 does: `typeof` keeps an operand's qualifiers, `auto` infers one type
  for a whole declaration, and `_Generic` drops the controlling expression's qualifiers. A character must be one code
  unit of its encoding, two different prefixes do not join, and `#embed` reads only what the front put in the set.
  A `_BitInt` is at most 64 bits wide, lives in one slot cut to its width, and never crosses an interface. A pointer
  to an array whose size is not constant is offered, and the array as an object is not
  ([ADR-023](ADR/ADR-023-stage-3a-language.md)).
- **Stage 3b's library keeps to C, and to glibc where C leaves a choice** *(owner)*: `errno`, with glibc's numbers;
  `<stdckdint.h>` and `<stdbit.h>` written in C over `_Generic`; one locale, whose multibyte encoding is UTF-8; and the
  string and conversion basics of `<wchar.h>`. Its `float` mathematics rounds correctly, its `double` mathematics is
  within one unit in the last place, and MPFR is the oracle for both
  ([ADR-024](ADR/ADR-024-stage-3b-library.md)).
- **Stage 3c checks a call against its protocol within one function** *(owner)*: only the handles of
  imports are followed, a function is entered with them in any state they can reach, and a call
  that no state it can be in allows is an error. Nothing is reported that the runtime could allow
  ([ADR-026](ADR/ADR-026-stage-3c-protocol-check.md)).
- **Not offered, and said so with the standard's own macros:** arrays whose size is not constant,
  as objects (`__STDC_NO_VLA__`); atomics; threads; complex numbers. C23 lets an implementation
  leave each out. `setjmp` is already decided ([Components.md](Components.md#the-compiler)), and
  a program has no files.

## Errors and ceilings

- **An error is a number and a place** ([ADR-002](ADR/ADR-002-errors-are-returned.md)): which
  rule was broken, in which file of the set, at which line and column. The words for each
  number are one function, as the assembler has it. The front prints each error in the form
  MSBuild reads, `file(line,column): error NCE0701: words`, with the number as its code and the
  file's path made absolute ([ADR-028](ADR/ADR-028-several-errors-from-one-compile.md)). A
  warning is the same with `warning NCW0201`, and the two are printed in the order of their places
  ([ADR-029](ADR/ADR-029-what-ncc-warns-of.md)).
- **Everything the core holds has a ceiling** (AGENTS.md R16), each a named constant: the files
  in a set and their bytes together, how deep one file includes another, the tokens one macro
  may expand to, the nodes of a tree, the functions of a component, and the bytes of the
  component it writes.
- **How deep anything nests has a ceiling too.** The parser and the generator call themselves
  once for each level of a nested expression, statement or declarator. A source of ten thousand
  opening brackets would otherwise end the process, not the compile.

## Tests

- **Each phase has tests of its own**: the tokens a text gives, what a macro expands to, the size
  and layout of a type, the value of a constant expression, the description an interface
  becomes.
- **A program is compiled, verified and run, and what it printed is compared.** The test holds
  the C as text in its own source, as the runtime's tests hold P-code
  ([ADR-005](ADR/ADR-005-the-text-form-as-the-assembler-reads-it.md)). It provides the console
  itself, through the door the runtime has for that
  ([ADR-009](ADR/ADR-009-calls-across-an-interface.md)).
- **A program that stays inside what C defines is built by a reference compiler as well** *(owner)*:
  clang on Linux, pinned with the format check
  ([ADR-015](ADR/ADR-015-the-reference-compiler.md)). Each such program is a file in
  `Apps/CompilerTests/` whose leading comment says what it prints and the status it ends with;
  the suite holds ncc to those lines, and a Linux job holds clang to them under its sanitizers.
  What only ncc can be asked — a fault, a refusal, what a component holds — stays in the suite
  with the expectation written in the test, which is the author's own belief and the weaker kind.
- **Generated code is tested by running it, not by reading it.** A test that compared the
  instructions would fail on every change to the generator that changed nothing.
- **The verifier accepts every component the compiler writes.** Every test checks it, and it is
  what a fuzz target for the core holds to: whatever the bytes of the source, the compile ends in
  an error or in a component that verifies (AGENTS.md §3).
- **One interface gives one hash, whoever built the component.** A test holds a description
  written out as bytes from Components.md's tables, and the compiler must give the same bytes
  for the header that describes it. This is the risk ADR-010 names.
- **Compiling twice gives the same bytes**, with the files handed over in the same order.
- **A constant worked out by the compiler equals the one the interpreter computes.** For each
  operator a test compiles the expression once as a constant and once through variables, and
  compares.

## Open, for the owner

The owner confirmed each proposal below on 2026-12-19, with what was chosen while building stage 1
([ADR-012](ADR/ADR-012-ncc-stage-one.md#confirmed-by-the-owner)). They stay here as the reasons.

1. **An operation's name in the description.** Proposed: the function's whole name. The text
   form's example in Components.md writes `.operation Add` for a function `AdderAdd`, which reads
   the other way. The two fronts have to agree, or one interface gets two hashes.
2. **The stack inside the memory image.** Proposed: yes, for a fault at the instruction where the
   stack runs out. The cost is the stack's size in zeros in every component file. The other way is
   a check compiled into every function that takes room on the stack, with the stack above the
   heap and nothing added to the file.
3. **Where a build states the memory, the stack, the frame slots and the call area.** Proposed:
   as options to the core, which the front takes from its command line. Then a component's hash
   depends on the command line as well as on the sources. Stating them in the source would
   avoid that. An app's project passes them, once ncc's front takes them
   ([ADR-027](ADR/ADR-027-building-an-app.md)).
4. **P-code's arithmetic in one place.** It is in `Runtime/Arithmetic.h`, which the compiler may
   not include. Proposed: the compiler works out as little as C requires and a test holds the two
   together. Moving that header into `PCode` would give one definition and no test to keep.
5. **The attributes, the macro that names this compiler, and the built-in functions**
   ([above](#what-the-compiler-knows-beyond-a-header)). Their spellings are the ones above.
6. **Components.md says nothing stops the core from being compiled to P-code later.** That was
   written before NeuronCore's own code moved to C++. The core is C++23 with the standard
   library, and the compiler in this tree compiles C. Either the sentence goes, or the compiler
   is to be written in the C it accepts, which would be a different project.
7. **The reference compiler.** Decided *(owner)*: clang on Linux, in CI
   ([ADR-015](ADR/ADR-015-the-reference-compiler.md)).
8. **One interface, imported and exported by one component.** The runtime allows it. In C the
   operation is one function name, which can't be both defined here and called through a handle.
   Proposed: not offered until something needs it.

## Deferred

Decided later. Not to be read as decided by omission.

- **Optimization**, of any kind: keeping a value across statements, reusing a local's slot,
  leaving out a widening, a `switch` that is not a chain.
- **Warnings past the four.** A macro or a `static` function nothing uses, a local read before
  it is set ([ADR-029](ADR/ADR-029-what-ncc-warns-of.md)).
- **Going on after an error in a directive.** One ends its translation unit
  ([ADR-028](ADR/ADR-028-several-errors-from-one-compile.md)).
- **A function of more than 65,536 slots.**
- **The library itself**: which of the standard's headers it has, stage by stage.
- **A component that imports the same interface more than once.**
- **Debugging**, with Components.md.
