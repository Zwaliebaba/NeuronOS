# Components, P-code and the compiler

**Status:** first design, agreed with the owner; last changed 2026-12-22, when the owner accepted
the four parts that were still drafts. It covers the scope set in
[Vision.md](Vision.md#scope-of-the-first-design), and builds on [Execution.md](Execution.md),
[Failure.md](Failure.md), [ActiveObjects.md](ActiveObjects.md) and [Platform.md](Platform.md).

Entries marked *(follows)* were not asked as separate questions; they are consequences of a decision
above them. They are written down so that they can be challenged.

## Why

NeuronCore has an instruction set and a compiler of its own. The usual choice would be WebAssembly
and its Component Model, which exist so that programs in many languages, from many vendors, can
call each other. NeuronCore is a closed world with one language and one owner, so that is a cost
without a use here. Its own instruction set and compiler let it say what a general one can't: that
a value is a capability, that calls on it come in an order, and that a call between two parts of
an app may cross the network.

What is given up is an outside reference. WebAssembly has a published specification, a public test
suite and more than one compiler to compare. P-code has only what is written here
([The compiler](#the-compiler)).

## Words

- **A component** is one unit of P-code with the interfaces it imports and exports. It is what is
  signed, verified, started and placed.
- **An app** is one or more components.
- **P-code** is the instruction set a component is written in.
- **An interface** is a C header that says what a component offers or asks for.
- **A handle** is a capability as an app holds it.
- **A link** is one component's import joined to another's export.

## P-code

- **Every component is P-code**, and the same bytes on every platform
  ([Platform.md](Platform.md#three-contracts)). No app is native code.
- **Each component has one flat memory.** A pointer in the app's C is an address in it, and the
  runtime checks every access against its bounds. A fault in an app's own code can corrupt that
  component's memory and nothing else.
- **An instance usually holds one component, and then the two words mean the same.** An instance
  that holds several, joined by fused links ([Components and links](#components-and-links)), holds
  a memory, a table of handles and a set of frame slots for each. Where this document says "the
  instance's memory", it means the memory of the component whose code is running.
- **A handle is not memory** *(follows)*. In the app it is a number that names an entry in a table
  the runtime keeps for that instance. An app can copy the number and can make numbers up, and all
  it can ever name that way is something it was already handed.
- **A component is verified before it runs** ([Execution.md](Execution.md#components)). The verifier
  checks that it is well-formed: that every jump lands on an instruction, that every call matches
  what it calls, and that it uses only what this version of the runtime supports. A component that
  fails is refused, not run.
- **Every instruction has one defined result, or stops the instance** *(follows)*. Nothing in P-code
  is undefined or left to the machine: not overflow, not a shift, not division by zero, not what a
  floating-point operation returns. That is what lets a result be checked by running it again
  ([Execution.md](Execution.md#checking-results-by-re-running)). There are no threads inside an
  instance.
- **The runtime trusts no compiler** *(follows)*. Everything above is enforced by the verifier and
  the interpreter on the bytes they are given, whoever produced them (AGENTS.md R27).
- **The runtime is an interpreter first** ([Execution.md](Execution.md#the-runtime)). Turning P-code
  into the machine's own instructions comes later, where measurements show it matters, and is done
  when a component is installed and not while it runs *(follows)*: a confined process that can
  write instructions and then run them is a weaker confinement
  ([Platform.md](Platform.md#confinement)).

## The P-code machine

**The verifier and the interpreter are kept small before anything else.** They are what every
other promise rests on (AGENTS.md R27), so where a choice below trades their size against speed,
against the size of a component or against work for the compiler, their size wins.

**The machine**

- **It is a register machine.** Each function declares a number of slots, a call gets a frame of
  that many, and an instruction names the slots it reads and writes.
- **A slot is 64 bits and has no type.** The instruction carries the type: adding two 32-bit
  integers, two 64-bit integers and two doubles are three different instructions.
- **Verification is structural** *(follows)*. The verifier checks that every instruction is one
  this runtime knows, that every slot it names is inside its function's frame, that every jump
  stays inside its function, and that every call matches what it calls. It infers no types and
  follows no paths, so it is one pass over the code.
- **P-code can't tell a handle from a number** *(follows)*. That is safe, because a handle is only
  an index into a table. It also means the verifier can never prove that calls on a handle come
  in order: the runtime's check is the only enforcement of a protocol, and will stay so
  ([Handles and protocol state](#handles-and-protocol-state)).
- **A 32-bit instruction reads the low half of a slot and writes its result with the upper half
  zero.** That goes for a 32-bit float as for a 32-bit integer. Widening a signed value to 64 bits
  is an instruction of its own. Both first processors do the same with their own 32-bit
  operations, so a later translation has nothing to add.
- **Arithmetic is on 32 or 64 bits only** *(follows)*. C widens anything narrower before it
  computes. A value of 8 or 16 bits exists in memory, and the instruction that loads it says how
  it is widened.
- **A frame's slots start as zero**, and so does every byte of an instance's memory that the
  component does not set *(follows)*. Nothing an instance reads was left there by something else.

**Instructions**

- **An instruction is one 64-bit word, in one of two forms.** Both begin with a 16-bit opcode. One
  continues with three 16-bit fields, the other with one 16-bit field and a 32-bit constant. A
  field most often names a slot. No bit is spare.
- **A function has from 1 to 65,536 slots.** A function that needs more is the compiler's to deal
  with, by reusing slots or by keeping values in memory. One that declares none is refused: every
  call then takes at least one of the instance's frame slots, so the frame slots a component
  declares also bound how deep its calls go.
- **Every word in a function is an instruction** *(follows)*. A constant too wide for the word is
  kept in a table beside the code and loaded by its index. So "a jump lands on an instruction" is
  a check of a number against a range, and nothing else.
- **A jump goes to an instruction in the same function**, by its index. There are no structured
  blocks: C has `goto` and `switch`, and with untyped slots a jump needs nothing more to be safe.

**Calls**

- **Frames and return addresses are not in the instance's memory.** The interpreter keeps them. A
  fault in an app's own code can corrupt its data, and can never change where a call returns.
- **A call copies a run of slots.** The instruction names the function, the first of a run of the
  caller's slots, and a slot for the result. As many slots as the function has parameters are
  copied into the first slots of the new frame, and returning copies one slot back.
- **A function returns one value or none** *(follows)*. A struct comes back through memory, and the
  arguments of a function that takes a varying number of them are passed through memory. Both are
  the compiler's work, and the runtime sees only slots and stores.
- **A component declares how many slots its frames may take in all**, as it declares its memory.
  That many are set aside when the instance starts, and a call whose frame does not fit stops the
  instance. So how deep calls go is bounded, known before the start and the same on every machine
  (AGENTS.md R16).
- **A local whose address is taken lives in the instance's memory** *(follows)*, on a stack the
  compiler lays out there. The runtime knows nothing of that stack: it is data like any other.
- **A function pointer is an index into the component's table of functions.** A call through one
  checks that the index is in the table, that the function there takes as many slots as the call
  passes, and that it returns a value if the call expects one. Otherwise the instance stops.
- **That check knows nothing of C's types.** It is what keeps the frames sound and no more. A call
  through a pointer of the wrong type with the right count goes through, and what it corrupts is
  that app's own data.

**Memory and C's types**

- **An address is 64 bits.** So is a C pointer in an app.
- **The data model is LP64 on every platform**: `int` is 32 bits, `long` and a pointer are 64. An
  app's types have the same sizes everywhere, whatever the platform's own C does — and on Windows,
  the one platform there is for now, the platform's own `long` is 32 bits.
- **An instance's memory has one size, which its component declares.** It has exactly that from
  start to stop and never grows, so how much an instance can take is known before it starts
  (AGENTS.md R16), and the bound in every check is a constant.
- **A generous size costs little** *(follows)*: the platform backs only the pages an instance has
  touched. An app that needs more than it declared gets a refusal from its own allocator, which is
  part of the app, and what it does then is its own business.
- **An instance's memory begins at address 65,536, not at zero.** Every address below that stops
  the instance, like one past the end. A null pointer in C is address zero, so the commonest bug
  in C stops at once and does not turn up later as corrupted data.
- **A function pointer of zero names no function** *(follows)*. Functions are numbered from one,
  and a call through zero stops the instance like any other number outside the table.
- **An access is allowed when it lies wholly inside the memory**, and the check is made so that it
  can't overflow *(follows)*: the access is no wider than the memory, and its address less 65,536
  is no more than the memory's size less the width. An address below the start wraps to a huge
  number in that subtraction and fails the same comparison.
- **The first bytes of the memory can't be written.** The component declares how many, and the
  compiler puts string literals and `const` objects there. A store, a `fill`, the receiving
  side of a `copy`, or a result that a call across an interface would write, stops the instance if
  it touches one of those bytes; reading them is ordinary.
  So a write through a pointer to something constant stops at once, as it does in NeuronCore's
  own code (AGENTS.md R18).
- **What this costs is paid in a later translation to the machine's own instructions**
  *(follows)*. With 32-bit addresses a translator can reserve the whole range and let the
  processor's page protection do the checking. With 64-bit addresses every access keeps an explicit
  check. The interpreter checks either way. This is known and accepted.
- **What it buys, beside no 4 GiB limit**, is that an app's types are laid out as a C compiler
  lays them out for a 64-bit Linux machine *(follows)*. That was to let the comparison with a
  reference compiler ([The compiler](#the-compiler)) cover programs whose output depends on
  layout. On Windows every C compiler makes `long` 32 bits, so the reference is clang on Linux,
  which lays types out as P-code does
  ([ADR-015](ADR/ADR-015-the-reference-compiler.md)).

- **Three instructions work on a block of memory: copy, fill and compare.** Each takes addresses
  and a length and checks its ranges once. C copies structs constantly, and a loop of single
  loads and stores in an interpreter is many times slower.
- **A block instruction that would leave the memory stops the instance before it writes a byte**
  *(follows)*, and a copy whose two ranges overlap gives what copying through a third place would.
  Each has one result, like every other instruction.

**Arithmetic**

- **Integers wrap.** Addition, subtraction and multiplication keep the low bits of the result.
- **A shift uses its count modulo the width** of the value shifted.
- **Division by zero stops the instance.** Dividing the most negative number by minus one wraps
  like everything else *(follows)*: the quotient is that number again, and the remainder is zero.
- **Floating point is IEEE 754 binary32 and binary64, rounded to nearest, ties to even.** There is
  no other rounding mode and there are no exception flags, so C's `<fenv.h>` has nothing to control
  *(follows)*.
- **A result that is not a number has one bit pattern**, the same for every operation on every
  machine: `7FF8000000000000` for binary64 and `7FC00000` for binary32, the quiet one with its
  sign bit clear. arm64 gives that by itself; on x86-64 the interpreter rewrites what the
  processor gives. A compiler test must not print such a value *(follows)*, because the reference
  program on x86-64 would print it with a minus sign.
- **Converting a floating-point number to an integer saturates.** A number too large gives the
  largest integer of that type, one too small gives the smallest, and one that is not a number
  gives zero. C leaves all three undefined, and the processors disagree.
- **`long double` is `double`.** It is binary64, and there are no instructions for anything wider.
  A reference compiler ([The compiler](#the-compiler)) has to agree for a test that uses the type
  to be compared *(follows)*: MSVC does, and clang can be told to for x86-64 and refuses for
  arm64.

**Counting steps**

- **Every instance has a step counter**, charged at each jump, each call and each return. For the
  same component and the same inputs it reads the same on every machine, which wall-clock time never
  does.
- **A charge is the number of instructions executed since the last one.** So a long stretch
  without a jump is not free.
- **An instruction also costs what the runtime writes for it** *(owner's decision, 2026-12-19)*.
  An instruction that works on a length, such as copying a block, adds that length, and a call
  adds the slots of the frame it makes, which the runtime zeroes. So the counter is the
  instructions an instance has run and the memory the runtime touched for them, and no single
  instruction buys an amount of work that the count does not show.
- **A call across an interface costs its instruction and everything the runtime writes for it**:
  the bytes of the message, the bytes of the other side's call area that the message is laid out
  in, zeros included, the frame of the function that is entered, and the bytes of the answer. The
  encoding is canonical, so that is the same on every machine. Waiting for the other side costs
  nothing here: that is what the deadline is for. A call the runtime refuses costs what had been
  written when it was refused: its one step if that was nothing, and otherwise the bytes too
  ([ADR-009](ADR/ADR-009-calls-across-an-interface.md)).
- **When the budget runs out the instance is paused, not stopped.** It is intact, at the instruction
  it had reached, and the runtime decides: more steps, or stop it.
- **The budget is looked at where steps are charged, and after an instruction that works on a
  length** ([ADR-007](ADR/ADR-007-what-the-interpreter-decides.md)). A run may so count more than
  its budget, by what lies before the next such place. The count itself is exact: an instruction
  that stops the instance is counted, and adds nothing more.
- **The same pause is how the runtime interrupts an instance** *(follows)*, for a deadline or to
  stop it. Straight-line code ends and every loop jumps, so no instance holds its process longer
  than the runtime lets it.
- **An instance can't tell that it was paused** *(follows)*. If it could, running it again would
  not give the same result ([Execution.md](Execution.md#checking-results-by-re-running)).
- **This is the mechanism, not the ceiling.** What budget an instance gets, and who sets it, is
  still deferred ([Execution.md](Execution.md#instances)).

**Limits**

- **The format puts no limit on a component's memory, frame slots or call area.** Each device has
  ceilings of its own, and a component that declares more than a device allows is not started
  there: placement passes that device by ([Execution.md](Execution.md#placement)).
- **Whoever starts an instance hands in its memory and states the ceiling for its frame slots**
  ([ADR-006](ADR/ADR-006-an-instance-and-the-memory-it-is-handed.md)). The runtime sizes nothing
  by a number a component declares before it has held that number against a ceiling
  (AGENTS.md R16).
- **A component may therefore run on some of your devices and not on others** *(follows)*. What a
  device's ceilings are is still deferred, with the other ceilings
  ([Execution.md](Execution.md#instances)).

**Versions**

- **A component states the version of P-code it was built for, and a runtime runs exactly one.** A
  component of any other version, older or newer, gets *unsupported version*
  ([Failure.md](Failure.md#outcomes)).
- **When P-code changes, every component is rebuilt from its C and signed again.** The world is
  closed, so the source is at hand. The interpreter and the verifier carry no history, which is
  the point.
- **A rebuilt component is a different component** *(follows)*. Its hash changes, so everything
  that names a component by hash has to be made again: the manifest of every app that uses it, and
  each decision that placed or hosted the old one.
- **An app's manifest may name a build of each component for more than one version of P-code.**
  Each device runs the build that its runtime matches. For a change of version the new builds are
  published beside the old, your devices change one by one, and the old builds are dropped
  afterwards. No runtime carries a second version.
- **Two builds of one component are meant to behave the same, and only the compiler's tests say
  that they do** *(follows)*. They are different bytes under different hashes, and nothing in the
  runtime compares them.
- **A result can be re-run only on a device of the version it was made under** *(follows)*
  ([Execution.md](Execution.md#checking-results-by-re-running)). During a changeover that is some
  of your devices and not all, and afterwards it is none: whatever needed that check has to have
  had it before the old version is gone.

## The instructions

**The interpreter in this tree runs this list as it is written here.** It follows from the
decisions in [The P-code machine](#the-p-code-machine). What writing the interpreter settled
beyond it is in [ADR-007](ADR/ADR-007-what-the-interpreter-decides.md), which the owner has
confirmed. Nothing in it has been measured.

- **There are 123 instructions, numbered from 1 in the order below.** Number 0 is never an
  instruction, so a word of zeros is not code.
- **`a`, `b` and `c` are slots**, the three 16-bit fields of the word in that order. **`k` is the
  32-bit constant** of the other form, which has room for one slot beside it. An instruction that
  uses fewer fields than its form has leaves the rest zero, and the verifier checks that. Where a
  field holds a number and not a slot — a function's number, a count of parameters, an offset — its
  row says so. An instruction whose row shows `k` is in the form with the constant, and every
  other is in the form with three fields.
- **A function's last instruction is `jmp`, `ret`, `retv`, `stop` or `end`**, so running off the end
  of a function can't happen. `ret` appears only in a function that returns a value, and `retv` only
  in one that does not.
- **Five instructions find a further value in the slot after one they name**: `callp`, `calli`,
  `retryi` and `lookupi` their arguments, and `compare` its second address. That is how an
  instruction that needs four things fits in three fields without a second word.
- **`stop` is always a fault and `end` never is.** A `stop` is the same kind of event as a division
  by zero or an access outside the memory, so nobody has to read a number to know which of the two
  happened.
- **A fault is one of a fixed list of kinds**, which is part of this version of P-code:

  | Kind | What happened |
  |---|---|
  | 1 | An access outside the memory |
  | 2 | A write to the part of the memory that can't be written |
  | 3 | A division by zero |
  | 4 | A call whose frame did not fit in the frame slots |
  | 5 | A call through a pointer that names no function, or one that takes or returns something else |
  | 6 | A call back, across a fused link, into a component that was waiting |
  | 7 | The app stopped itself with `stop` |
  | 8 | An answer, across a fused link, that is not the operation's results |

- **A fault is reported as its kind, the function's number and the instruction's index.** Kind 8
  is reported in the component that gave the answer, at the instruction that returned it. For
  kind 7 the report also carries the number from `stop`, which is the app's own and which
  NeuronCore does not read. So an app can't make a fault look like one the runtime raised. The
  number that `end` reports is the app's own in the same way.
- **There is no jump through a table.** A `switch` is a chain of comparisons until measurements say
  otherwise.

**Moving and constants**

| No. | Name | Fields | What it does |
|---|---|---|---|
| 1 | `mov` | `a` `b` | `a` = `b`, all 64 bits |
| 2 | `const32` | `a` `k` | `a` = `k`, upper half zero |
| 3 | `const64` | `a` `k` | `a` = `k` widened to 64 bits as a signed number |
| 4 | `constw` | `a` `k` | `a` = entry `k` of the constants section |

**Integer arithmetic**

An instruction whose name ends in `32` reads the low half of its slots and writes its result with
the upper half zero. A shift uses `c` modulo 32 or 64.

| No. | Name | Fields | What it does |
|---|---|---|---|
| 5 | `add32` | `a` `b` `c` | `a` = `b` + `c` |
| 6 | `add64` | `a` `b` `c` | `a` = `b` + `c` |
| 7 | `sub32` | `a` `b` `c` | `a` = `b` − `c` |
| 8 | `sub64` | `a` `b` `c` | `a` = `b` − `c` |
| 9 | `mul32` | `a` `b` `c` | `a` = `b` × `c`, low bits |
| 10 | `mul64` | `a` `b` `c` | `a` = `b` × `c`, low bits |
| 11 | `divs32` | `a` `b` `c` | `a` = `b` ÷ `c`, signed, rounded towards zero; stops if `c` is zero |
| 12 | `divs64` | `a` `b` `c` | `a` = `b` ÷ `c`, signed, rounded towards zero; stops if `c` is zero |
| 13 | `divu32` | `a` `b` `c` | `a` = `b` ÷ `c`, unsigned; stops if `c` is zero |
| 14 | `divu64` | `a` `b` `c` | `a` = `b` ÷ `c`, unsigned; stops if `c` is zero |
| 15 | `rems32` | `a` `b` `c` | `a` = remainder of `b` ÷ `c`, signed, with the sign of `b`; stops if `c` is zero |
| 16 | `rems64` | `a` `b` `c` | `a` = remainder of `b` ÷ `c`, signed, with the sign of `b`; stops if `c` is zero |
| 17 | `remu32` | `a` `b` `c` | `a` = remainder of `b` ÷ `c`, unsigned; stops if `c` is zero |
| 18 | `remu64` | `a` `b` `c` | `a` = remainder of `b` ÷ `c`, unsigned; stops if `c` is zero |
| 19 | `and32` | `a` `b` `c` | `a` = `b` and `c`, bit by bit |
| 20 | `and64` | `a` `b` `c` | `a` = `b` and `c`, bit by bit |
| 21 | `or32` | `a` `b` `c` | `a` = `b` or `c`, bit by bit |
| 22 | `or64` | `a` `b` `c` | `a` = `b` or `c`, bit by bit |
| 23 | `xor32` | `a` `b` `c` | `a` = `b` exclusive-or `c`, bit by bit |
| 24 | `xor64` | `a` `b` `c` | `a` = `b` exclusive-or `c`, bit by bit |
| 25 | `shl32` | `a` `b` `c` | `a` = `b` shifted left by `c` |
| 26 | `shl64` | `a` `b` `c` | `a` = `b` shifted left by `c` |
| 27 | `shrs32` | `a` `b` `c` | `a` = `b` shifted right by `c`, copying the sign bit |
| 28 | `shrs64` | `a` `b` `c` | `a` = `b` shifted right by `c`, copying the sign bit |
| 29 | `shru32` | `a` `b` `c` | `a` = `b` shifted right by `c`, filling with zero |
| 30 | `shru64` | `a` `b` `c` | `a` = `b` shifted right by `c`, filling with zero |
| 31 | `addi32` | `a` `k` | `a` = `a` + `k`, with `k` taken as a signed number |
| 32 | `addi64` | `a` `k` | `a` = `a` + `k`, with `k` taken as a signed number |
| 33 | `clz32` | `a` `b` | `a` = the number of zero bits above the highest one bit of `b`; the width if `b` is zero |
| 34 | `clz64` | `a` `b` | `a` = the number of zero bits above the highest one bit of `b`; the width if `b` is zero |
| 35 | `ctz32` | `a` `b` | `a` = the number of zero bits below the lowest one bit of `b`; the width if `b` is zero |
| 36 | `ctz64` | `a` `b` | `a` = the number of zero bits below the lowest one bit of `b`; the width if `b` is zero |
| 37 | `popcnt32` | `a` `b` | `a` = the number of one bits in `b` |
| 38 | `popcnt64` | `a` `b` | `a` = the number of one bits in `b` |
| 39 | `mulhs64` | `a` `b` `c` | `a` = the upper 64 bits of the 128-bit product `b` × `c`, signed |
| 40 | `mulhu64` | `a` `b` `c` | `a` = the upper 64 bits of the 128-bit product `b` × `c`, unsigned |

**Widening**

| No. | Name | Fields | What it does |
|---|---|---|---|
| 41 | `sext8to32` | `a` `b` | `a` = the low 8 bits of `b` as a signed number, in 32 bits |
| 42 | `sext16to32` | `a` `b` | `a` = the low 16 bits of `b` as a signed number, in 32 bits |
| 43 | `sext8to64` | `a` `b` | `a` = the low 8 bits of `b` as a signed number, in 64 bits |
| 44 | `sext16to64` | `a` `b` | `a` = the low 16 bits of `b` as a signed number, in 64 bits |
| 45 | `sext32to64` | `a` `b` | `a` = the low 32 bits of `b` as a signed number, in 64 bits |
| 46 | `zext8` | `a` `b` | `a` = the low 8 bits of `b`, the rest zero |
| 47 | `zext16` | `a` `b` | `a` = the low 16 bits of `b`, the rest zero |
| 48 | `zext32` | `a` `b` | `a` = the low 32 bits of `b`, the rest zero |

**Comparing**

There is no "greater than": the compiler swaps the two slots. When either number is not a number,
`fne` gives 1 and the other three give 0.

| No. | Name | Fields | What it does |
|---|---|---|---|
| 49 | `eq32` | `a` `b` `c` | `a` = 1 if `b` equals `c`, otherwise 0 |
| 50 | `eq64` | `a` `b` `c` | `a` = 1 if `b` equals `c`, otherwise 0 |
| 51 | `ne32` | `a` `b` `c` | `a` = 1 if `b` differs from `c`, otherwise 0 |
| 52 | `ne64` | `a` `b` `c` | `a` = 1 if `b` differs from `c`, otherwise 0 |
| 53 | `lts32` | `a` `b` `c` | `a` = 1 if `b` < `c`, signed, otherwise 0 |
| 54 | `lts64` | `a` `b` `c` | `a` = 1 if `b` < `c`, signed, otherwise 0 |
| 55 | `ltu32` | `a` `b` `c` | `a` = 1 if `b` < `c`, unsigned, otherwise 0 |
| 56 | `ltu64` | `a` `b` `c` | `a` = 1 if `b` < `c`, unsigned, otherwise 0 |
| 57 | `les32` | `a` `b` `c` | `a` = 1 if `b` ≤ `c`, signed, otherwise 0 |
| 58 | `les64` | `a` `b` `c` | `a` = 1 if `b` ≤ `c`, signed, otherwise 0 |
| 59 | `leu32` | `a` `b` `c` | `a` = 1 if `b` ≤ `c`, unsigned, otherwise 0 |
| 60 | `leu64` | `a` `b` `c` | `a` = 1 if `b` ≤ `c`, unsigned, otherwise 0 |
| 61 | `feq32` | `a` `b` `c` | `a` = 1 if `b` equals `c`, as floating-point numbers, otherwise 0 |
| 62 | `feq64` | `a` `b` `c` | `a` = 1 if `b` equals `c`, as floating-point numbers, otherwise 0 |
| 63 | `fne32` | `a` `b` `c` | `a` = 1 if `b` differs from `c`, as floating-point numbers, otherwise 0 |
| 64 | `fne64` | `a` `b` `c` | `a` = 1 if `b` differs from `c`, as floating-point numbers, otherwise 0 |
| 65 | `flt32` | `a` `b` `c` | `a` = 1 if `b` < `c`, as floating-point numbers, otherwise 0 |
| 66 | `flt64` | `a` `b` `c` | `a` = 1 if `b` < `c`, as floating-point numbers, otherwise 0 |
| 67 | `fle32` | `a` `b` `c` | `a` = 1 if `b` ≤ `c`, as floating-point numbers, otherwise 0 |
| 68 | `fle64` | `a` `b` `c` | `a` = 1 if `b` ≤ `c`, as floating-point numbers, otherwise 0 |

**Jumps, calls and stopping**

A jump's `k` is the index of an instruction in the same function, counted from the function's first.
Every instruction in this group charges the step counter.

| No. | Name | Fields | What it does |
|---|---|---|---|
| 69 | `jmp` | `k` | Go to instruction `k` |
| 70 | `jz` | `a` `k` | Go to instruction `k` if all 64 bits of `a` are zero |
| 71 | `jnz` | `a` `k` | Go to instruction `k` if any bit of `a` is one |
| 72 | `call` | `a` `b` `c` | Call function number `a`, with its parameters copied from the slots starting at `b`, and put its result in `c`. If it takes no parameters, `b` is zero and unused, and if it returns nothing, so is `c` |
| 73 | `callp` | `a` `b` `c` | Call the function whose number is in slot `a`, with `b` parameters copied from the slots after `a`, and put its result in `c`. Stops unless that function exists, takes `b` parameters and returns a value |
| 74 | `callpv` | `a` `b` | The same for a function that returns nothing. Stops unless that function exists, takes `b` parameters and returns nothing |
| 75 | `calli` | `a` `k` | Call across an interface: operation `k` modulo 65,536 of interface `k` ÷ 65,536, as the interface section numbers them, both from 0. The arguments are in the slots after `a`, and the outcome is put in `a` |
| 76 | `retryi` | `a` `k` | Make the same call again, under the intent of the write on that handle whose outcome is still unknown. The slots are as for `calli`. *Rejected* if there is no such write or the call differs from it |
| 77 | `ret` | `a` | Return `a` to the caller |
| 78 | `retv` | — | Return nothing |
| 79 | `stop` | `k` | Stop the instance as a fault, reporting `k` |
| 80 | `end` | `a` | End the instance in good order, reporting the low 32 bits of `a`, as C's `exit` does |

**Memory**

`n` is a number from 0 to 65,535 written in the instruction, not a slot. Numbers in memory are
little-endian and need no alignment. Every access is checked, and stops the instance if any byte of
it is outside the memory, or if it writes a byte that can't be written; one that is outside the
memory is that kind of fault, whatever else is true of it. A `copy`, `fill` or
`compare` of no bytes touches nothing and never stops, whatever its addresses are, and such a
`compare` gives 0.

| No. | Name | Fields | What it does |
|---|---|---|---|
| 81 | `ld8u` | `a` `b` `n` | `a` = the 8 bits, the rest zero, at address `b` + `n` |
| 82 | `ld8s` | `a` `b` `n` | `a` = the 8 bits as a signed number, in 64 bits, at address `b` + `n` |
| 83 | `ld16u` | `a` `b` `n` | `a` = the 16 bits, the rest zero, at address `b` + `n` |
| 84 | `ld16s` | `a` `b` `n` | `a` = the 16 bits as a signed number, in 64 bits, at address `b` + `n` |
| 85 | `ld32u` | `a` `b` `n` | `a` = the 32 bits, the rest zero, at address `b` + `n` |
| 86 | `ld32s` | `a` `b` `n` | `a` = the 32 bits as a signed number, in 64 bits, at address `b` + `n` |
| 87 | `ld64` | `a` `b` `n` | `a` = the 64 bits, at address `b` + `n` |
| 88 | `st8` | `a` `b` `n` | Write the low 8 bits of `a` at address `b` + `n` |
| 89 | `st16` | `a` `b` `n` | Write the low 16 bits of `a` at address `b` + `n` |
| 90 | `st32` | `a` `b` `n` | Write the low 32 bits of `a` at address `b` + `n` |
| 91 | `st64` | `a` `b` `n` | Write `a` at address `b` + `n` |
| 92 | `copy` | `a` `b` `c` | Copy `c` bytes from address `b` to address `a`. The two may overlap |
| 93 | `fill` | `a` `b` `c` | Write the low 8 bits of `b` into `c` bytes starting at address `a` |
| 94 | `compare` | `a` `b` `c` | Compare `c` bytes at the address in `b` with `c` bytes at the address in the slot after `b`, as unsigned bytes. `a` = 0 if they are equal; otherwise 1 if the first differing byte is larger in the first block, and the 32-bit number −1 if it is smaller |

**Floating-point arithmetic**

Each result is the exact one rounded to nearest, ties to even. A result that is not a number is the
one bit pattern. Dividing by zero does not stop the instance: it gives infinity, or not a number, as
IEEE 754 says. Changing or clearing the sign needs no instruction of its own: it is `xor` or `and`
on the bits.

| No. | Name | Fields | What it does |
|---|---|---|---|
| 95 | `fadd32` | `a` `b` `c` | `a` = `b` + `c` |
| 96 | `fadd64` | `a` `b` `c` | `a` = `b` + `c` |
| 97 | `fsub32` | `a` `b` `c` | `a` = `b` − `c` |
| 98 | `fsub64` | `a` `b` `c` | `a` = `b` − `c` |
| 99 | `fmul32` | `a` `b` `c` | `a` = `b` × `c` |
| 100 | `fmul64` | `a` `b` `c` | `a` = `b` × `c` |
| 101 | `fdiv32` | `a` `b` `c` | `a` = `b` ÷ `c` |
| 102 | `fdiv64` | `a` `b` `c` | `a` = `b` ÷ `c` |
| 103 | `fsqrt32` | `a` `b` | `a` = the square root of `b` |
| 104 | `fsqrt64` | `a` `b` | `a` = the square root of `b` |

**Converting**

| No. | Name | Fields | What it does |
|---|---|---|---|
| 105 | `f32to64` | `a` `b` | `a` = the binary32 number `b` as binary64 |
| 106 | `f64to32` | `a` `b` | `a` = the binary64 number `b` rounded to binary32 |
| 107 | `i32stof32` | `a` `b` | `a` = the signed 32-bit integer `b` as binary32, rounded |
| 108 | `i32utof32` | `a` `b` | `a` = the unsigned 32-bit integer `b` as binary32, rounded |
| 109 | `i64stof32` | `a` `b` | `a` = the signed 64-bit integer `b` as binary32, rounded |
| 110 | `i64utof32` | `a` `b` | `a` = the unsigned 64-bit integer `b` as binary32, rounded |
| 111 | `i32stof64` | `a` `b` | `a` = the signed 32-bit integer `b` as binary64, rounded |
| 112 | `i32utof64` | `a` `b` | `a` = the unsigned 32-bit integer `b` as binary64, rounded |
| 113 | `i64stof64` | `a` `b` | `a` = the signed 64-bit integer `b` as binary64, rounded |
| 114 | `i64utof64` | `a` `b` | `a` = the unsigned 64-bit integer `b` as binary64, rounded |
| 115 | `f32toi32s` | `a` `b` | `a` = the binary32 number `b` as a signed 32-bit integer, rounded towards zero and saturating |
| 116 | `f32toi32u` | `a` `b` | `a` = the binary32 number `b` as an unsigned 32-bit integer, rounded towards zero and saturating |
| 117 | `f32toi64s` | `a` `b` | `a` = the binary32 number `b` as a signed 64-bit integer, rounded towards zero and saturating |
| 118 | `f32toi64u` | `a` `b` | `a` = the binary32 number `b` as an unsigned 64-bit integer, rounded towards zero and saturating |
| 119 | `f64toi32s` | `a` `b` | `a` = the binary64 number `b` as a signed 32-bit integer, rounded towards zero and saturating |
| 120 | `f64toi32u` | `a` `b` | `a` = the binary64 number `b` as an unsigned 32-bit integer, rounded towards zero and saturating |
| 121 | `f64toi64s` | `a` `b` | `a` = the binary64 number `b` as a signed 64-bit integer, rounded towards zero and saturating |
| 122 | `f64toi64u` | `a` `b` | `a` = the binary64 number `b` as an unsigned 64-bit integer, rounded towards zero and saturating |

**Looking an outcome up**

It is last because its number is the newest. It charges the step counter as `calli` does.

| No. | Name | Fields | What it does |
|---|---|---|---|
| 123 | `lookupi` | `a` `k` | Ask what became of the write on that handle that *needs checking*, without asking for the work. The slots are as for `calli`, and hold the call the write was made with. *Rejected* if there is no such write, if the call differs from it, or if it may still be retried |

## The component file

This is what the compiler writes and what the runtime is given: one file for one component.

- **A component is one file, and its hash is the hash of the file.** Nothing in it is optional and
  nothing is left to choose, so one component has one spelling: the verifier refuses every other
  *(owner's decision, 2026-12-19)*. That includes the two parts a writer could otherwise vary —
  the constants section holds each number once, in the order the code first loads it, and the
  memory image does not end in a zero past its read-only part. Like every hash, it is taken with
  the kind in front — here the kind for a component
  ([Objects.md](Objects.md#what-an-object-is)) — and the kind is not part of the file.
- **Everything in it is little-endian, and every section starts at a multiple of 8 bytes.** After
  verification the interpreter runs the code from these bytes as they are. There is no decoded
  copy, and so no decoder to get wrong.
- **It has a fixed header and six sections, always all six and always in this order:**

  | Part | What it holds |
  |---|---|
  | **Header** | See below. |
  | **Interface** | What the component imports and exports, in the interface's canonical encoding ([Interfaces](#interfaces)). |
  | **Exports** | For each operation the component exports, in the interface's order, the number of the function that carries it out: 4 bytes each. |
  | **Functions** | One record of 16 bytes for each function: its first instruction (4 bytes), how many instructions it has (4), how many slots its frame has (4), how many parameters it takes (2), and whether it returns a value (2). |
  | **Code** | Every function's instructions, one 64-bit word each. |
  | **Constants** | The constants too wide for an instruction, 64 bits each, for the whole component: each number once, every one loaded, in the order the code first loads them. |
  | **Memory image** | The bytes the instance's memory starts with, placed at its first address. The rest of the memory is zero, so the image does not end in a zero past its read-only part. |

- **The header says how big each section is, and not where it is:**

  | Field | Bytes | What it is |
  |---|---|---|
  | Mark | 8 | The bytes `NCPCODE` and a zero byte |
  | P-code version | 4 | The one version this component was built for |
  | Zero | 4 | Must be zero |
  | Memory size | 8 | The instance's memory, in bytes. Every byte of it has an address, so it is no more than 2⁶⁴ − 1 − 65,536 |
  | Read-only size | 8 | How many bytes at the start of the memory can't be written; no more than the memory image size |
  | Call area size | 8 | How many bytes at the end of the memory the runtime uses for the values of a call that enters the component |
  | Frame slots | 8 | How many slots the instance's frames may take in all |
  | Interface size | 8 | In bytes |
  | Export count | 4 | |
  | Function count | 4 | At most 65,535 |
  | Instruction count | 8 | |
  | Constant count | 8 | |
  | Memory image size | 8 | In bytes, and no more than the memory size less the call area |

- **A section begins where the one before it ends** *(follows)*, rounded up to 8 bytes, and the file
  ends where the last one does. So sections can't overlap, can't leave a gap and can't run past
  the end of the file, and the verifier has one sum to check and not a table of positions.
- **Bytes that only fill up to a multiple of 8 are zero**, and the verifier checks that.
- **The functions' instructions lie one after another** *(follows)*, in the order of the function
  records, and together they are the whole code section. No instruction belongs to no function.
- **There is no signature in the file** *(follows)*. A manifest names the component by its hash and
  is what is signed ([Execution.md](Execution.md#components)).
- **Nothing runs before the first call** *(follows)*. C has no code that runs at start: what a
  variable begins as is in the memory image. An instance is its memory, its handles, and the
  functions the runtime calls for the operations it exports.

**What is not in the file**

- **Names and source lines are a separate object**, which the compiler writes beside the
  component and which names it by its hash. The component holds only what runs. A build with
  that object and one without are the same component, with the same hash and the same signature,
  and no device has to carry the source's details in order to run it.
- **That object holds each function's name, the source file and line each instruction came
  from, and the names of data labels.** It holds no variable and no type, so it can say where a
  fault happened and can't show a value. Its format is in
  [ADR-098](ADR/ADR-098-names-and-source-lines.md).
- **A fault is reported as its kind, a function's number and an instruction's index**
  ([The instructions](#the-instructions)), which that object turns back into a name and a line.
  It is one place and not a chain of calls, so a fault inside a library's function is traced to
  the library's line and not to the line that called it.
- **Links are in the app's manifest.** A component states only what it imports and exports. The
  manifest of an app lists its components by hash, with a build for each version of P-code it is
  published for, and each link between them with its kind. One component can then be replaced, or
  placed on another machine, without touching the bytes of the others.
- **Starting an app checks every link** *(follows)*: that the import and the export it joins are
  the same interface, by the hash of its canonical encoding, and that the kind in the manifest is
  the kind that interface declares. How the manifest lists them, and which object the far side of a
  splittable link is, are in [ADR-096](ADR/ADR-096-publishing-an-app.md) and
  [ADR-097](ADR/ADR-097-starting-an-app.md).

## The compiler

- **A compiler written here turns C into P-code.** It builds apps and nothing else. NeuronCore
  itself — the services, the port, the runtime, the compiler and the assembler — is C++23 built
  with MSVC (AGENTS.md §3).
- **The compiler is called ncc**, and how it is built is in [Compiler.md](Compiler.md).
- **It accepts ordinary C**, as C23, with pointers and casts. Apps are the only C in the tree.
  What makes an app safe to run is the flat memory and the runtime's checks, not a restriction on
  the language.
- **What NeuronCore adds to C is in headers** wherever it can be: types, and attributes the compiler
  understands ([Interfaces](#interfaces)). The compiler is dedicated to NeuronCore, so it may know
  more than a header can say, and each such addition is an ADR.
- **The compiler is a core that touches no platform, and a small front.** The core turns source
  text in memory into a component's bytes in memory, so it is unit-tested and fuzzed like the
  rest. The front reads and writes the files, with the part of the standard library that only a
  port, a test and a tool's front may use (AGENTS.md R13). The assembler is built the same way.
- **The compiler and the assembler write a component through one library.** It takes the parts of
  a component and returns the bytes: the file's header and sections, each interface's description
  in [its encoding](#the-interfaces-encoding) with the hash that names it, and the constants. So
  an interface has one encoding whichever of the two built the component, and the same hash. The
  library judges nothing: what a component may be is the verifier's to say
  ([ADR-010](ADR/ADR-010-one-writer-of-a-component.md)).
- **It runs as a development tool.** Its core is C++23 and is not compiled to P-code: a compiler
  that runs inside NeuronCore would be written in the C it accepts, and would be a different project
  ([ADR-012](ADR/ADR-012-ncc-stage-one.md#confirmed-by-the-owner), point 6).
- **A source that defines `main` gets it exported** through a small standard interface with one
  operation, which calls it. What the app's library prints goes to a console handle that the
  component imports. So the same source is a program for a reference compiler and a component for
  the interpreter, which is what the comparison between them needs, and an ordinary command-line
  program in C is an app.
- **It is given every source file of a component at once**, and writes the component. There is no
  intermediate file, no linker and nothing to fix up afterwards. Every build compiles everything,
  and a library reaches an app as source.
- **`setjmp` and `longjmp` are not offered.** An app's C library has no `<setjmp.h>`. Frames are not
  in an instance's memory, and no instruction leaves several of them at once. They are the one
  part of C that does not map onto P-code.
- **The routines a C library would provide to an app are written here** *(follows)*, in C, and
  compiled to P-code with the app (AGENTS.md R14). An app can't link the platform's.
- **It is tested against a reference compiler** *(follows)*. A test program is built twice — by
  the compiler into P-code and run on the interpreter, and by the reference into the machine's own
  instructions — and the two must print the same. That checks the compiler and the interpreter
  together, and is the nearest thing to an outside reference that P-code has. It only works for
  programs whose behavior C defines, which the tests must therefore be.
- **The reference is clang on Linux** *(owner)*, whose types have the sizes P-code gives an app.
  It runs in a CI job of its own, pinned with the format check
  ([ADR-015](ADR/ADR-015-the-reference-compiler.md)). The candidates on Windows, MSVC compiling
  the program as C and the clang that Visual Studio can install, both make `long` 32 bits.
- **P-code has a text form, and an assembler turns it into a component file.** A line is an
  instruction, by its name in [The instructions](#the-instructions), and there are directives
  for functions, data and interfaces. The same tool prints a component back as text. A file in
  this form ends in `.pasm` (AGENTS.md R7).
- **The assembler is written in C++**, like everything else native, and is a development tool
  that never ships. It includes the same headers as the interpreter and the verifier, so the list of
  instructions has one source.
- **It is therefore not an independent check** *(follows)*. A wrong number in a header they share
  is wrong in both. So one test holds every instruction's number, and a small whole component,
  written out as bytes and not assembled: without it, a number could change, which is a change
  of P-code's version, and every test would still pass.
- **What the text form is for** *(follows)*: tests of the interpreter and the verifier that can be
  read, a runtime that can be built and run before the compiler exists, and a way to look at
  what the compiler wrote.
- **The compiler is the largest single piece of work in the project.** That is known and accepted,
  and it stands in front of the prototype's first stage: the demonstrator's component is C, built by
  this compiler.
- **The interpreter and the verifier are tested on their own, below the compiler.** Every
  instruction has known-answer tests, including each case in which it stops the instance, and every
  rule of the verifier has a component that it refuses. They are written in P-code's text form, as
  text in the test's own source, and assembled when the test runs
  ([ADR-005](ADR/ADR-005-the-text-form-as-the-assembler-reads-it.md)); a rule that only a
  misshapen file breaks has its component written out as bytes. No program whose behavior C
  defines reaches an oversized shift or a division by zero, so the comparison with a reference
  never tests what the runtime's promise of one defined result rests on (AGENTS.md R27).

## Interfaces

- **An interface is a C header.** It declares the functions a component exports or imports, and the
  types they pass. There is no second interface language and no generated binding.
- **In the header, an interface is a handle type and plain functions.** The header declares an
  opaque type marked as an interface, and ordinary function declarations whose first parameter is
  a handle of that type. Each function is marked as a read or a write, with the protocol states
  it belongs to. The interface's name is the type's name.
- **Attributes say what C can't.** They mark a type as a [handle](#handles-and-protocol-state), give
  a handle its protocol, and say whether a [link](#components-and-links) is fused or splittable.
  Each is written through a macro from one NeuronCore header, which expands to nothing for a
  compiler that does not know the attribute. The same header then compiles under the reference
  compiler, where an unknown attribute would otherwise be an error.
- **What an app sees of NeuronCore has the module word `Nc`** (AGENTS.md §1, *C for apps*): its
  macros begin `NC_` and its types `Nc`. These headers are C, and NeuronCore's own C++ does not
  include them: the runtime reads an interface from its [encoding](#the-interfaces-encoding).
- **Its interface is a component's request for authority.** What it imports lists what it needs.
  Starting it means handing it a handle for each import, and it can reach nothing it wasn't handed
  (AGENTS.md R19).
- **Only two kinds of thing cross an interface: a value, which is copied, and a handle.** No pointer
  into one component's memory means anything in another, so components share nothing.
- **What may be a parameter or a result is a short list:**
  - a fixed-width integer, a `bool`, an enum that states its type, a `float` or a `double`;
  - a handle;
  - a struct or an array of fixed size made only of the above, or of such structs and arrays;
  - a pointer with a count, meaning that many of any of the above. Bytes passed this way are how
    text and blobs cross.
- **Nothing of varying size nests** *(follows)*. No struct holds a pointer other than a handle, and
  no counted array holds another, so the runtime's decoder is a loop over a flat table and never
  follows a pointer it found inside data. Data shaped like a tree is flattened by the app, or stored
  as an object and passed as a handle.
- **Text has a length and no closing zero byte** *(follows)*. A C string becomes a pointer and a
  count at the interface.
- **The compiler writes the interface into the component** *(follows)*, in one canonical encoding,
  because the runtime has to check calls against it and can't read C. That encoding, not the
  header's text, is what is hashed and signed.
- **That encoding holds the interface's name, each operation's name in order, and the types of
  its parameters and results**, with the handle's protocol and the link's kind. The names of
  parameters and of struct fields are not in it. So tidying a header changes nothing, renaming an
  operation or changing a type makes a different interface, and two interfaces of the same shape
  with different names can't be linked one for the other.
- **An operation that may leave the machine says so in its interface** (AGENTS.md R20): it takes a
  deadline and returns one of the fixed outcomes ([Failure.md](Failure.md#outcomes); AGENTS.md
  R22).

## What a call carries

- **A call is a message: bytes, and a separate list of handles.** The bytes are the call's values
  in the interface's canonical encoding, not C's layout of them in memory, so no padding, pointer
  or word size crosses an interface. Handles travel beside the bytes and never inside them, so no
  byte pattern can be mistaken for one.
- **A handle is lent for the call or given for good**, and the interface says which. One that is
  given changes hands when the call's effect is *done*. With *none* the giver still has it, and while
  the effect is unknown nobody can use it ([ADR-046](ADR/ADR-046-splittable-links-in-the-runtime.md)).
- **The caller provides the memory for the result.** Nothing is allocated in one component on
  behalf of another.
- **A result always fits, because the interface makes it so.** An operation that returns a counted
  array takes the room there is as a parameter, which the other side sees and must keep to. If
  it returns more, it has broken the interface, and nothing is delivered. Across a fused link
  that is a fault of the instance, of kind 8 *(owner's decision, 2026-12-19)*: the two components
  are one instance, the work was done, and telling the caller *rejected* would say that nothing
  happened. Across a splittable link the caller gets *rejected* with a detail *(follows)*, or
  *needs checking* with that detail when the call had sent a write of its own
  ([ADR-046](ADR/ADR-046-splittable-links-in-the-runtime.md)).
  Nothing is ever cut short, and no call exists only to ask for a size.
- **One decoder in the runtime turns a message into arguments, driven by the interface's table.**
  Packing is not left to code the compiler writes into each component: the runtime trusts no
  compiler (AGENTS.md R27), and one decoder is one thing to verify and to fuzz.
- **A call says the same on an IPC channel and in a datagram**, each in a record of its own
  ([ADR-111](ADR/ADR-111-the-calls-between-the-services.md),
  [ADR-043](ADR/ADR-043-the-canonical-encodings.md)). It carries the interface,
  named by the hash of its canonical encoding; the operation; the intent it belongs to, or the mark
  that it is a read; what is left of the deadline; the capability — a handle's number on a channel,
  the token and its chain in a datagram; and the values. An instance knows no intent, so it gives
  two numbers that the runtime derives one from. Its answer carries the effect, the
  outcome, a detail, and evidence where there is any
  ([Failure.md](Failure.md#outcomes)).

## The interface's encoding

This section was accepted by the owner on 2026-12-22. It follows from [Interfaces](#interfaces) and
[What a call carries](#what-a-call-carries). Every number is
little-endian, and nothing in a description or in a call's values is padded.

**The interface section of a component file**

| Field | Bytes | What it is |
|---|---|---|
| Interface count | 4 | How many entries follow |
| Zero | 4 | Must be zero |
| *for each interface:* | | |
| Role | 4 | 1 imported, 2 exported, 3 only named by another interface in this list |
| Description size | 4 | In bytes |
| Description | | See below; then zero bytes up to a multiple of 8 |

- **`calli` names an interface by its place in this list**, counted from 0. It has 16 bits for
  that, so a component lists at most 65,536 interfaces *(follows)*.
- **A component calls what it imports and what is only named, and never what it exports**
  *(follows)*. A handle of an interface it also offers to others is a handle of an import, and the
  interface is then in the list twice, once in each role.
- **Every interface that a listed one names is in the list too**, so the runtime has the
  description of every handle a call can carry. An entry of role 3 is there for that reason and
  no other: something in the list names it, and no other entry is the same interface. The same
  interface may be imported more than once, and each import is handed a handle of its own.
- **A component is handed one handle for each import when it starts**, and their numbers are 1, 2,
  3 and so on in the order the imports stand in this list. Handle number 0 is never a handle.
- **The description is read by a parser**, unlike the code, so it has a fuzz target (AGENTS.md §3).

**An interface's description** — these bytes are what is hashed to name the interface, with the
kind for an interface in front ([Objects.md](Objects.md#what-an-object-is)).

| Field | Bytes | What it is |
|---|---|---|
| Encoding version | 4 | The version of this encoding |
| Link kind | 1 | 1 fused, 2 splittable |
| State count | 1 | How many protocol states the handle has: 1 to 254. A handle starts in state 0 |
| Operation count | 2 | |
| Named interface count | 1 | How many other interfaces its values name |
| Name length | 1 | 1 to 255 |
| Name | | The interface's name: the bytes of a C identifier |
| Named interfaces | 32 each | The hash of each ([Objects.md](Objects.md#what-an-object-is)), in the order they are first named |
| Operations | | Each as below, in the header's order |

**An operation**

| Field | Bytes | What it is |
|---|---|---|
| Name length | 1 | 1 to 255 |
| Name | | The bytes of a C identifier |
| Kind | 1 | 1 a read, free of side effects (AGENTS.md R22); 2 a write |
| Parameter count | 1 | |
| Result count | 1 | |
| Protocol | 3 for each state | Whether the call is allowed in that state (0 or 1); the state after it when its effect is *done*; the state after it when its effect is *none*. 255 as a state means the handle is closed. For a call that is not allowed both states mean nothing, and are zero |
| Parameters | | Each a value, as below |
| Results | | Each a value, as below |

- **The protocol goes by the effect, not by each outcome.** Every outcome already states its effect
  ([Failure.md](Failure.md#outcomes)). *Done* and *none* each name the next state, and *unknown*
  always leaves only the calls that resolve the intent ([Handles and protocol
  state](#handles-and-protocol-state)). A call across a fused link is *done* unless the runtime
  refused it, and a refused call is *none*.
- **A deadline and an intent are not listed as parameters.** Every operation of a splittable
  interface takes a deadline, and every write on one belongs to an intent, so the link kind and
  the operation's kind already say so.
- **The runtime makes every intent, and an app never sees one.** It derives a write's intent from
  the call the instance is serving and from how many writes the instance has sent across splittable
  links while serving it, and stores it before anything is sent (AGENTS.md R22). An app can't make one up, use one
  twice or confuse two.
- **A call that the runtime itself makes gets a fresh intent**: starting an app, a key press, a
  timer. Everything an instance does happens inside a call that entered it, so every write has a
  parent to derive from. The runtime stores that intent before it delivers the call, and if the
  machine restarts before the call has finished, the same event is delivered again under the same
  intent. Its writes are then recognized and not repeated.
- **After *timed out*, the app asks for the same call again with `retryi`**, in C
  `NC_RETRY(call)` ([ADR-047](ADR/ADR-047-asking-for-a-retry-in-c.md)), and the runtime uses
  the intent it stored. `retryi` does not count as a new call, so the calls after it derive the
  same intents as they would have.
- **After *needs checking*, the app asks what became of the call with `lookupi`**, in C
  `NC_LOOK_UP(call)` ([ADR-116](ADR/ADR-116-looking-an-outcome-up.md)). It gets the reply that was
  given, or *not committed* with a detail that says it never happens, or *needs checking* with one
  that says it is still unknown. The first two resolve the write.
- **A handle has at most one write whose outcome is unknown** *(follows)*. Until it is resolved,
  the handle allows nothing else ([Handles and protocol state](#handles-and-protocol-state)). A
  read has no intent, so one that is not answered leaves nothing to resolve, and the app calls again
  ([ADR-046](ADR/ADR-046-splittable-links-in-the-runtime.md)).
- **The time an app asks for is shortened to what is left** of the deadline of the call it is
  serving. The app is never told how much that is. So nothing of the clock enters an instance,
  and running it again is not affected
  ([Execution.md](Execution.md#checking-results-by-re-running)).

**A value** — one parameter or one result.

| Field | Bytes | What it is |
|---|---|---|
| Shape | 1 | 1 one number or handle; 2 a block of fixed size; 3 a counted array |
| Element size | 4 | The bytes one element takes in a component's memory, as C lays it out. Zero for shape 1 |
| Run count | 2 | How many runs follow: exactly 1 for shape 1 |
| Runs | 12 each | As below, in order of their place |

**A run** — some number of the same kind of thing, side by side in memory.

| Field | Bytes | What it is |
|---|---|---|
| Kind | 1 | See the table below |
| Handle mode | 1 | For a handle: 1 lent for the call, 2 given for good. Otherwise zero |
| Handle's interface | 2 | For a handle: 0 this interface, otherwise the place of a named interface, from 1. Otherwise zero |
| Count | 4 | How many, at least 1 |
| Place | 4 | Where the first one lies in the element, in bytes |

| Kind | What | Bytes in memory | Bytes in a call |
|---|---|---|---|
| 1, 2, 3, 4 | Unsigned integer of 8, 16, 32, 64 bits | 1, 2, 4, 8 | the same |
| 5, 6, 7, 8 | Signed integer of 8, 16, 32, 64 bits | 1, 2, 4, 8 | the same |
| 9 | `bool` | 1 | 1; any byte but 0 or 1 makes the call *rejected* |
| 10, 11 | `float`, `double` | 4, 8 | the same bits |
| 12 | Handle | 8: a pointer whose value is the handle's number | none: it goes in the list of handles |

- **A struct is its runs.** The description holds where each run lies and not how the struct was
  nested, so the decoder walks one flat list. The runs lie in rising order, none overlaps another
  and none passes the element's size, and the verifier checks all three. Two runs of one kind that
  lie side by side are written as one run, so that a struct has one description and an interface
  one hash.
- **An enum is the integer it states**, and its names are not in the description.
- **The places come from the compiler and are part of the hash.** They are the same for every
  component, because the data model is one ([The P-code machine](#the-p-code-machine)). A wrong
  place can only make the runtime read the wrong bytes of the component that gave it.
- **An interface can't name itself through another** *(follows)*. It names others by their hashes,
  so two interfaces that each pass a handle to the other can't both be written down. An interface
  may pass handles to itself.

**A call's values** — the bytes of a message, and of its answer.

| For each parameter, or each result, in order | Bytes |
|---|---|
| Shape 1 or 2 | Each run in order, each thing in it at its size in a call |
| Shape 3 | The count, 4 bytes; then that many elements, each as its runs |
| A counted-array result, in the call | The room there is, 4 bytes, counted in elements |

Handles are left out of the bytes and listed beside them, in the order they are met.

**What `calli` reads from the slots after `a`**, in this order:

| Slots | What |
|---|---|
| 1 | The number of the handle the call is made on |
| 1, on a splittable interface | How long the app will wait, in nanoseconds |
| For each parameter | Shape 1: the number or the handle, 1 slot. Shape 2: its address, 1 slot. Shape 3: its address and its count, 2 slots |
| For each result | Shape 1 or 2: the address to write it to, 1 slot. Shape 3: the address, the room there is, and the address of a 32-bit count to write, 3 slots |

- **`a` receives the outcome and its detail.** The low half is the outcome as a number, 1 to 14 in
  the order of the table in [Failure.md](Failure.md#outcomes). The upper half is the detail: a
  32-bit number, zero when there is none. Across a fused link to another component the outcome
  is the one the called function returned, or *rejected* when the runtime refused the call. An
  interface the runtime itself provides answers with any of the outcomes whose effect is known,
  and with any detail, NeuronCore's own included *(owner's decisions, 2026-12-19)*: a console
  that is gone can say so, and so can a capability that has expired.
- **A detail is a number and nothing more.** Each interface defines its own as an enum, and
  NeuronCore keeps a range for the ones it gives itself, such as a call out of order, a number
  that names no handle, a result too large and a fault on the other side. No memory is written for
  a detail, and it can't carry text.
- **Results are written only when the effect is *done***. Otherwise the caller's memory is as it
  was, and an answer whose effect is *none* carries no results.
- **An exported function is called with the same slots**, less the time to wait, which the runtime
  keeps. Those slots are its parameters, it returns a value, and the verifier checks both against
  the operation it is exported for. The addresses it is given lie in the component's **call area**.
- **Its first slot, the handle, is zero for now** *(owner's decision, 2026-12-19)*. Handles as values
  did not change that ([ADR-046](ADR/ADR-046-splittable-links-in-the-runtime.md)).
- **An exported function returns what became of the call** *(owner's decision, 2026-12-19)*: an
  outcome in the low half and a detail in the upper, as `a` receives them. Any outcome whose
  effect is *none* or *done* is passed on, so a component in the middle can hand on a failure
  from below; with *none* no results go back, and the caller's handle moves as its protocol says
  for that. The component is trusted about its own effect. An outcome whose effect is unknown,
  or a number that is no outcome, stops the instance as a bad answer. Across a splittable link,
  where `retryi` can resolve it, an unknown one is passed on like the others
  ([ADR-046](ADR/ADR-046-splittable-links-in-the-runtime.md)). The detail reaches the caller if it is zero or one of
  the interface's own, 256 and up; a number NeuronCore keeps for itself, 1 to 255, becomes zero,
  since a component must not speak as the runtime.
- **A number that arrives in a slot is widened as the load instructions widen what they read**
  *(owner's decision, 2026-12-19)*: an unsigned one with zeros, a signed one with its sign, a bool
  as 0 or 1, and a 32-bit float as its bits with zeros above.
- **The addresses of a call's results are checked before the call is made** *(owner's decision,
  2026-12-19)*, with the addresses of its parameters. One that is outside the caller's memory, or
  where it can't write, stops the instance at the `calli` with nothing done, rather than after the
  other side has run.
- **A component declares a call area: the last bytes of its memory**, as many as its header says.
  For each call that enters it, the runtime puts the blocks and arrays that arrive there, and
  sets aside the room for what goes back. A component handles one call at a time, so one area is
  enough, and nothing is allocated in it on anyone's behalf. A call whose values don't fit is
  *rejected*.
- **The values lie in the call area in the order the operation lists them, each at the next address
  that is a multiple of 8** *(owner's decision, 2026-12-19)*: the parameters that are blocks and
  arrays, then the room for each result, and after the room for a counted array the 4 bytes its
  count is written to. A value that arrives has zeros between its runs. **The room for results is
  zero before the function runs**, so a function that writes nothing returns zeros and never what
  an earlier call left there ([ADR-009](ADR/ADR-009-calls-across-an-interface.md)).
- **Nothing else limits how large a call may be.** A component that is to receive large values
  declares a large call area, within what its device allows, and between machines the session
  splits a large message. Bulk data is meant to travel as an object passed by its handle.
- **What arrives in the call area is gone when the call returns** *(follows)*. A component copies
  what it means to keep. The largest call it can take is fixed when it is built.

## Writing an interface

This section was accepted by the owner on 2026-12-22. The example below was compiled as C23 by clang
23.1.7 with its warnings as errors, with every macro expanding to nothing, before NeuronCore's own
code moved to C++ and MSVC; MSVC has not read it. It passes the repository's clang-format.
It was written before ncc was.

**The macros**, all from one NeuronCore header. For NeuronCore's compiler each expands to an
attribute; for any other compiler, to nothing.

| Macro | Written | What it says |
|---|---|---|
| `NC_INTERFACE(kind)` | after `struct`, where the interface's type is declared | This type is an interface. `kind` is `NC_FUSED` or `NC_SPLITTABLE` |
| `NC_STATES(type)` | beside `NC_INTERFACE` | The handle has a protocol, and its states are the enumerators of this enum. The first is the state a handle starts in. Left out, there is one state |
| `NC_READ` | after a function's parameters | The operation is free of side effects |
| `NC_WRITE` | after a function's parameters | The operation is a write |
| `NC_PROTOCOL(from, done, none)` | after `NC_READ` or `NC_WRITE`, once for each state the call is allowed in | Allowed in state `from`; the state after it when its effect is *done*, and when it is *none*. Left out, the call is allowed in every state and changes none |
| `NC_COUNT(count)` | after a `const` pointer parameter | The pointer is a counted array, and `count` is the parameter that holds how many |
| `NC_ROOM(room, outCount)` | after a pointer parameter that is not `const` | The pointer is a counted-array result: `room` is the parameter that says how many fit, and `outCount` the one that points to where the count is written |
| `NC_LEND` | after a parameter that is a handle | The handle is lent for the call |
| `NC_GIVE` | after a parameter that is a handle | The handle is given for good |

**The types and constants**

| Name | What it is |
|---|---|
| `NcOutcome` | An enum of 32 bits: the fixed outcomes, `NcOutcomeDone` = 1 to `NcOutcomeNeedsChecking` = 14, in the order of [Failure.md](Failure.md#outcomes) |
| `NcResult` | A struct of an `NcOutcome` and a 32-bit `detail`: 8 bytes, the outcome in the low half. What every operation returns. The type is `[[nodiscard]]`, so our compiler, and a reference compiler, refuse a call whose result is dropped |
| `NcDetail` | An enum of 32 bits: the details NeuronCore gives itself, below |
| `NC_DETAIL_FIRST` | 256: where an interface's own details begin |
| `NC_STATE_CLOSED` | 255: as a next state, the handle is closed |

**How a function's parameters are read**

- **The first parameter is a pointer to the interface's type.** That is the handle the call is made
  on. The type is never defined, so the pointer can't be followed, and its value is the handle's
  number. A null pointer is handle 0, which is never a handle.
- **On a splittable interface the second parameter is `uint64_t _waitNanoseconds`** (AGENTS.md R20).
  A fused interface has none.
- **A number passed by value is a parameter. A `const` pointer is a parameter passed by address**:
  a block of fixed size, or with `NC_COUNT` a counted array.
- **A pointer that is not `const` is a result**, written only when the effect is *done*: one number,
  a block, or with `NC_ROOM` a counted array.
- **A pointer to an interface's type is a handle**, and says whether it is lent or given. A pointer
  to such a pointer is a handle that comes back.
- **A count is 32 bits, and is not a parameter of its own.** It crosses as part of its array.
- **Every operation returns `NcResult`.**

**The details NeuronCore gives itself**

| No. | Name | Outcome it comes with | What happened |
|---|---|---|---|
| 0 | `NcDetailNone` | any | There is no detail |
| 1 | `NcDetailNoSuchHandle` | rejected | The number names no handle of this instance |
| 2 | `NcDetailWrongInterface` | rejected | The handle is of another interface than the call |
| 3 | `NcDetailClosed` | rejected | The handle has been closed |
| 4 | `NcDetailOutOfOrder` | rejected | The handle's state does not allow the call |
| 5 | `NcDetailUnresolved` | rejected | The handle has a write whose outcome is unknown, and the call does not resolve it |
| 6 | `NcDetailNothingToRetry` | rejected | `retryi` on a handle with no such write |
| 7 | `NcDetailRetryDiffers` | rejected | `retryi` with a call that differs from the one it repeats |
| 8 | `NcDetailBadValue` | rejected | The call's values are not the operation's: a `bool` that is neither 0 nor 1, or bytes that are not its parameters, too few or too many |
| 9 | `NcDetailTooLarge` | rejected | The call's values do not fit the other side's call area |
| 10 | `NcDetailResultTooLarge` | rejected | Across a splittable link, the other side returned more than the room it was given. Across a fused link that is a fault |
| 11 | `NcDetailCapabilityInvalid` | rejected | The capability is not valid |
| 12 | `NcDetailCapabilityExpired` | rejected | The capability has expired |
| 13 | `NcDetailCapabilityRevoked` | rejected | The capability was revoked |
| 14 | `NcDetailFaulted` | not committed, needs checking | The other side faulted while serving the call |
| 15 | `NcDetailNotPublished` | rejected | No publication of the app that you signed holds the component ([ADR-096](ADR/ADR-096-publishing-an-app.md)) |
| 16 | `NcDetailLinkMismatch` | rejected | The app's links are not those its components declare ([ADR-097](ADR/ADR-097-starting-an-app.md)) |
| 17 | `NcDetailNeverHappened` | not committed | The write that was looked up did not happen, and never will |
| 18 | `NcDetailStillUnknown` | needs checking | What became of the write that was looked up is not known, or not to whoever was asked. It may be asked again |
| 19 | `NcDetailRetryAllowed` | rejected | `lookupi` on a write that may still be retried |
| 20 | `NcDetailRestsOnItsWord` | done | a result from a machine that is not yours, which it computed with answers of its own that nobody checked |

Numbers 21 to 255 are kept for NeuronCore.

**An example**

```c
// Journal.h — an illustration of the spelling, not an interface NeuronCore offers.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

constexpr uint32_t JOURNAL_ENTRY_MAX_BYTES = 4096;

// The protocol's states. The first is the one a handle starts in.
typedef enum JournalState : uint8_t
{
  JournalStateShut,
  JournalStateOpen
} JournalState;

// The interface's own details begin where NeuronCore's end.
typedef enum JournalDetail : uint32_t
{
  JournalDetailFull = NC_DETAIL_FIRST,
  JournalDetailNoSuchEntry
} JournalDetail;

/// A flat struct: it crosses the interface as its three numbers, without its layout.
typedef struct JournalStamp
{
  uint64_t entryNumber;
  uint32_t sizeBytes;
  uint32_t writerNumber;
} JournalStamp;

/// The interface. A handle is a pointer to this type, which is never defined.
struct NC_INTERFACE(NC_SPLITTABLE) NC_STATES(JournalState) Journal;
typedef struct Journal Journal;

// Allowed when shut. Done: open. None: still shut.
NcResult JournalOpen(Journal* _journal, uint64_t _waitNanoseconds) NC_WRITE
  NC_PROTOCOL(JournalStateShut, JournalStateOpen, JournalStateShut);

// A parameter that is a counted array: a const pointer and its count.
// A result of fixed size: a pointer that is not const.
NcResult JournalAppend(Journal* _journal, uint64_t _waitNanoseconds, const uint8_t* _bytes NC_COUNT(_byteCount), uint32_t _byteCount,
                       JournalStamp* _outStamp) NC_WRITE NC_PROTOCOL(JournalStateOpen, JournalStateOpen, JournalStateOpen);

// A result that is a counted array: where to put it, the room there is, and where to write its count.
NcResult JournalRead(Journal* _journal, uint64_t _waitNanoseconds, uint64_t _entryNumber,
                     uint8_t* _outBytes NC_ROOM(_roomBytes, _outByteCount), uint32_t _roomBytes, uint32_t* _outByteCount) NC_READ
  NC_PROTOCOL(JournalStateOpen, JournalStateOpen, JournalStateOpen);

// A handle as a parameter, lent for the call.
NcResult JournalCopyTo(Journal* _journal, uint64_t _waitNanoseconds, Journal* _target NC_LEND) NC_WRITE
  NC_PROTOCOL(JournalStateOpen, JournalStateOpen, JournalStateOpen);

// Done: the handle is closed. None: still open.
NcResult JournalClose(Journal* _journal, uint64_t _waitNanoseconds) NC_WRITE
  NC_PROTOCOL(JournalStateOpen, NC_STATE_CLOSED, JournalStateOpen);
```

- **An address the app passes that lies outside its memory is a fault, not a detail** *(follows)*:
  it is an access outside the memory like any other.
- **The markers come after the parameters and not before the function.** Both places are legal C23.
  This one is the one the repository's formatter lays out readably without being told about the
  macros.

**What a program with `main` uses** — two interfaces NeuronCore offers. It compiles and
is formatted like the example above.

```c
// What a program with main uses. Two interfaces NeuronCore offers.
#pragma once

#include <stdint.h>

#include "Nc/Nc.h"

typedef enum NcConsoleStream : uint32_t
{
  NcConsoleStreamOutput = 1,
  NcConsoleStreamError = 2
} NcConsoleStream;

/// Where a program's output goes. Fused: the console is on the machine the instance runs on.
struct NC_INTERFACE(NC_FUSED) NcConsole;
typedef struct NcConsole NcConsole;

NcResult NcConsoleWrite(NcConsole* _console, NcConsoleStream _stream, const uint8_t* _bytes NC_COUNT(_byteCount),
                        uint32_t _byteCount) NC_WRITE;

/// What the compiler exports for a source that defines main.
struct NC_INTERFACE(NC_FUSED) NcProgram;
typedef struct NcProgram NcProgram;

// The arguments are bytes, each argument ended by a zero byte. The status is what main returned.
NcResult NcProgramRun(NcProgram* _program, const uint8_t* _arguments NC_COUNT(_argumentBytes), uint32_t _argumentBytes,
                      int32_t* _outStatus) NC_WRITE;
```

- **The console takes output and gives no input.** Two streams, so that a test can compare what a
  program printed without its diagnostics. Reading from standard input reports its end at once.
- **Both are fused**, so neither call takes a deadline. A console is on the machine its instance
  runs on.
- **A program's arguments are one array of bytes**, from which the app's library builds `argc` and
  `argv`. There is no environment: `getenv` finds nothing.
- **Its status reaches whoever started it in one of two ways** *(follows)*: as the operation's
  result when `main` returns, or as the number `end` reports when the program calls `exit`
  further down.
- **A program has no files** *(follows)*. Its library has `printf` and its kind, and no `fopen`: an
  app reaches nothing on the platform (AGENTS.md R26).

## The text form

**The assembler in this tree reads this form as it is written here.** What writing it added to
the draft is in [ADR-005](ADR/ADR-005-the-text-form-as-the-assembler-reads-it.md), which the
owner has confirmed.

- **One line is one thing**: an instruction, a directive or a label. A label may also stand in
  front of the instruction or the directive it names, on the same line. A `;` begins a comment
  that runs to the end of the line. Blank lines and indentation mean nothing.
- **An instruction is its name from [The instructions](#the-instructions) and its fields in the
  table's order**, separated by commas.
- **The assembler works out everything that can be counted**: each section's size in the header,
  the numbers of functions, the places of data, the read-only size, the constants section and the
  hash of each interface. What it is told is only what can't be derived.
- **It can also be made to write a component that is wrong**, because the verifier's tests need
  one for every rule. Two directives exist only for that, and wherever a name stands for a number
  the number itself may be written, so that a test can name what is not there.
- **A name is letters, digits and underscores, and does not begin with a digit.** Functions and
  data labels share their names, since either may stand where a number does, and none is written
  like a slot. A label of a function belongs to that function. Two interfaces may have one name;
  such a name can't then be used to say which is meant. Two operations of an interface may not
  *(owner's decision, 2026-12-19)*: the assembler writes such an interface, and the verifier
  refuses it.
- **The assembler refuses a text of more than 16 MiB and a component of more than 64 MiB.** So a
  component is printed, and assembles again to the same bytes, when its text is within that
  ceiling; one whose text would be longer is not printed at all, and is never printed in part.

**What a field may be**

| Written | Means |
|---|---|
| `s0` to `s65535` | A slot |
| `42`, `-7`, `0x2A` | A number |
| `1.5f`, `1.5` | The bits of a binary32, or of a binary64, number |
| `'A'` | The number of one character, with the escapes of `.bytes` and `\'` |
| a label in the function, as a jump's `k` | The index of the instruction after that label |
| a function's name, in `call` or as a number | That function's number |
| a data label, as a number | The address of that data |
| `Interface.Operation`, as the `k` of `calli`, `retryi` or `lookupi` | That interface's place and that operation's number |
| `=` and a number or a name, as `constw`'s `k` | An entry of the constants section holding that number; equal numbers share one entry, and the entries are in the order they are first used |

A number must fit its field: a 16-bit field takes 0 to 65,535, and `k` takes −2,147,483,648 to
4,294,967,295, whichever way the instruction reads it. A floating-point number is only its bits,
so `1.5` fits no `k`. It is written only where bits are what is wanted: as `const32`'s `k`, after
`=`, in `.constant`, and in `.f32` and `.f64`. Anywhere else it is refused, though its bits would
fit.

**Directives for the component**

| Directive | What it does |
|---|---|
| `.version n` | The P-code version. Must come first |
| `.memory n` | The instance's memory, in bytes. Left out, zero |
| `.frames n` | The frame slots. Left out, zero |
| `.callarea n` | The call area, in bytes. Left out, zero |
| `.constant n` | One entry of the constants section as it is, ahead of the entries `=` makes. `constw` then names it by its index. `=` writes every constants section the verifier accepts, so this is for one it refuses |
| `.header field n` | Puts `n` in a field of the header, in place of what the assembler would have worked out. For tests of the verifier only. The fields are `mark`, `version`, `zero`, `memory`, `readonly`, `callarea`, `frames`, `interface`, `exports`, `functions`, `instructions`, `constants` and `image` |

**Directives for functions**

| Directive | What it does |
|---|---|
| `.function name params n slots m` | Begins a function with `n` parameters and `m` slots that returns nothing. With `returns` after the name it returns a value |
| `name:` | A label, for jumps in this function |
| `.word n` | One 64-bit word as it is, in place of an instruction. For tests of the verifier only |
| `.end` | Ends the function |

Functions are numbered from 1 in the order they are written.

**Directives for data**

| Directive | What it does |
|---|---|
| `.rodata` | What follows goes in the part of the memory that can't be written |
| `.data` | What follows goes after it, in the part that can |
| `name:` | A label, for the address of what follows |
| `.u8`, `.u16`, `.u32`, `.u64` | Numbers of that width, separated by commas |
| `.f32`, `.f64` | Floating-point numbers |
| `.bytes "text"` | The bytes of the text, with `\n`, `\0`, `\\`, `\"` and `\xNN`. No zero byte is added |
| `.zero n` | `n` zero bytes |
| `.align n` | Zero bytes up to an address that is a multiple of `n` |
| `.address name` | The 8-byte address of a data label, or the number of a function. A number may be written in place of the name, as everywhere |

The read-only data comes first, from address 65,536. The memory image ends with the last byte
written that is not zero, or with the read-only data if that is longer, and the rest of the
memory is zero.

**Directives for interfaces**

| Directive | What it does |
|---|---|
| `.interface name kind role` | Begins an interface. `kind` is `fused` or `splittable`; `role` is `import`, `export` or `named` |
| `.states n` | How many protocol states. Left out, one. It comes before the first operation |
| `.operation name kind` | Begins an operation. `kind` is `read` or `write` |
| `.protocol from done none` | The call is allowed in state `from`; the states after it. `closed` stands for 255. Left out, allowed in every state and changing none |
| `.protocol never` | The call is allowed in no state |
| `.param shape …` | A parameter. See below |
| `.result shape …` | A result, in the same way |
| `.export function` | In an exported interface, and refused in any other: the function that carries out this operation, by its name or its number. The exports section is these lines in the order they are written |
| `.end` | Ends the interface |

A parameter or result is written as one of:

| Written | Means |
|---|---|
| `value kind` | One number: `u8`, `u16`, `u32`, `u64`, `i8`, `i16`, `i32`, `i64`, `bool`, `f32` or `f64` |
| `value handle mode name` | One handle. `mode` is `lend` or `give`; `name` is an interface in this file, `self`, or an interface's place in this file counted from 0, for when two have one name. The interface's own name or place means `self`, and is written as it |
| `block size { kind*count @place, … }` | A block of `size` bytes, as its runs. A run of handles is `handle mode name*count @place` |
| `array size { kind*count @place, … }` | A counted array whose element is `size` bytes |

**An example**

```
; A component that exports one fused interface and keeps a count of its calls.
.version 1
.memory 4096
.frames 64
.callarea 256

.interface Adder fused export
  .operation Add write           ; it counts its calls, so it is not a read
    .param value u64
    .param value u64
    .result value u64
    .export AdderAdd
  .operation SumBytes write
    .param array 1 { u8*1 @0 }
    .result value u64
    .export AdderSumBytes
.end

.rodata
banner:  .bytes "adder"
.data
         .align 8
calls:   .u64 0

; s0 the handle, s1 and s2 the numbers, s3 where the result goes
.function AdderAdd returns params 4 slots 6
    call    CountCall, s0, s0   ; no parameters and no result: both fields are zero
    add64   s4, s1, s2
    st64    s4, s3, 0
    const32 s5, 1               ; NcOutcomeDone, no detail
    ret     s5
.end

; s0 the handle, s1 the bytes' address, s2 their count, s3 where the result goes
.function AdderSumBytes returns params 4 slots 7
    call    CountCall, s0, s0
    const32 s4, 0
    jz      s2, done
next:
    ld8u    s5, s1, 0
    add64   s4, s4, s5
    addi64  s1, 1
    addi64  s2, -1
    jnz     s2, next
done:
    st64    s4, s3, 0
    const32 s6, 1
    ret     s6
.end

.function CountCall params 0 slots 2
    const32 s0, calls
    ld64    s1, s0, 0
    addi64  s1, 1
    st64    s1, s0, 0
    retv
.end
```

- **An interface that names another holds the other's hash**, so the assembler writes the other's
  description first, wherever it stands in the text. Interfaces that pass handles of each other in
  a circle have no hashes, and the text is refused.
- **The assembler prints a component back in this form.** A component holds no names, so without
  its object of names and source lines a function is printed as `f1`, a label as `L` and its
  instruction's index, and a data label not at all: the memory image is printed as its bytes. An
  interface and an operation have their names, and are printed by them where the name says which
  is meant, and by number where it does not.
- **A word that no instruction's line gives back is printed as `.word`**, and a constants section
  that `=` would not have written — which the verifier refuses — is printed as `.constant` lines,
  with each `constw` naming its entry by index.
- **Assembling what was printed gives the same bytes** *(follows)* for every component the
  verifier accepts, since a component has one spelling. That is a test the tool runs on itself:
  it says so when the bytes differ, which only happens for a component no verifier accepts.
- **The printer refuses bytes that have no text form**: a file whose sections are not where its
  header says, an interface section that can't be read, exports that are not one for each
  operation of each exported interface, and functions that do not follow one another through the
  whole of the code.

## Handles and protocol state

A handle already has a lifetime: once it is closed, using it fails. A protocol adds the order of
the calls in between.

- **A handle type may declare states**, and for each state the calls that are allowed in it. A
  session that must be opened before it is read, and can't be read after it is closed, says so in
  its header.
- **The state after a call depends on the call and on its effect**: *done* or *none*
  ([Failure.md](Failure.md#outcomes)). A failed *open* leaves the handle in the state it was in. So
  a protocol is a table of state, call and effect. It does not tell one outcome from another with
  the same effect, and a new outcome changes no protocol.
- **The runtime keeps the state and enforces it.** A call that the handle's state does not allow is
  refused before it reaches whatever is behind the handle.
- **A refused call returns *rejected***, with nothing done ([Failure.md](Failure.md#outcomes)), and
  a detail that says why: the call was out of order, or the number names no handle. It is the same
  whether this runtime refused it or a receiver on another machine did, so a mistake does not
  behave differently depending on where the other side runs. It does not stop the instance, so an
  app that does not look at its outcomes carries on past its own mistake.
- **The compiler checks what it can see** *(follows)*, and reports a call that can never be in
  order. That helps whoever writes the app. It is not the enforcement, because the runtime trusts
  no compiler.
- **After *timed out*, the state is unknown** ([Failure.md](Failure.md#outcomes)). The call may or
  may not have taken effect, so the protocol can't say which state the handle is in. Until the
  intent is resolved, the only calls allowed are the ones that resolve it: retrying under the same
  intent, or, once it *needs checking*, looking the outcome up
  ([Failure.md](Failure.md#looking-an-outcome-up)).
- **The answer to a retry says what became of the write, not of the attempt** *(follows)*. A retry
  that could not be sent, or was turned away before the receiver looked for the intent, has shown
  nothing about the first attempt, so the app is told *timed out* and never *unreachable* or *busy*
  ([ADR-046](ADR/ADR-046-splittable-links-in-the-runtime.md)).
- **Across machines, the receiver's check is the one that counts.** The caller's runtime checks too,
  so that a mistake is caught early, but the two can disagree after a lost reply, and then the
  receiver is right.
- **A handle does not survive a restart** ([Identity.md](Identity.md#capabilities)). When an
  instance starts again it is handed its handles afresh, and each starts in its protocol's first
  state *(follows)*. A protocol whose progress has to survive a restart keeps that progress in an
  object, like any other state ([Execution.md](Execution.md#instances)).

## Components and links

- **An app is a set of components that share nothing.** Each has its own memory and its own
  handles.
- **A component handles one call at a time, from start to finish.** While it is in a call, or
  waiting on one it made, no other call enters it. So an app's code is never entered twice and
  needs no guard against that ([ActiveObjects.md](ActiveObjects.md#calls)).
- **A call that can't be started in time is answered *busy*** *(follows)*, as an activation answers
  it ([Failure.md](Failure.md#outcomes)). A call back into a component that is itself waiting can
  never start. Across a splittable link it gets *busy*. Across a fused link, where nothing is waited
  for and nothing will change, it is a fault, and the instance stops.
- **A component that faults while serving a call across a splittable link is answered for by its
  runtime, at once.** If the call had sent no write of its own, nothing happened anywhere and the
  caller gets *not committed*. If it had, the caller gets *needs checking*
  ([Failure.md](Failure.md#outcomes)). Both carry a detail that says the other side faulted. The
  caller is not left to wait out its deadline, and does not retry code that would fault again.
- **Across a fused link a fault stops both** *(follows)*, because the two components are one
  instance.
- **Every link between two components is declared as one of two kinds:**

  | Kind | What it means |
  |---|---|
  | **Fused** | The two components always run together, in one instance. A call across the link takes no deadline and waits on nothing. Its values are still copied, and its outcome is *done* unless the runtime refused it. |
  | **Splittable** | The two components may run on different machines. Every operation across the link takes a deadline and returns one of the fixed outcomes, whether or not the two are together right now. |

- **An interface the runtime itself provides on the machine an instance runs on is fused in the
  same sense**: the console is one. Nothing is on its far side but the runtime.
- **A call never changes kind when a component moves.** This is the point of declaring it. If a
  plain call could silently become a network call, the network would be hidden again, which the
  failure model forbids (AGENTS.md R20). A splittable link is written for the worst case from the
  start.
- **Components joined by fused links are placed and moved as one** *(follows)*, and run in one
  instance. Each group that is joined to the rest only by splittable links is placed on its own
  ([Execution.md](Execution.md#placement)).
- **The component on the far side of a splittable link is an active object** *(follows)*: it is
  bound to an object, called under intents, and placed on hosts
  ([ActiveObjects.md](ActiveObjects.md)). Nothing new is needed to call it.
- **Moving a component still means restarting it elsewhere**
  ([Execution.md](Execution.md#instances)). Its state is already wherever its objects are, its
  values were copies, and its handles are handed to it afresh. So a game's logic can move to the
  laptop while the component that streams its assets stays on a node.
- **There is no live migration.** A running instance's memory is not moved.

## Deferred

Decided later, as design documents or ADRs. Not to be read as decided by omission.

- **What is done at a change of P-code's version with results that were waiting to be checked.**
- **The evidence that comes with an outcome**: how it is laid out and where `calli` puts it.
- **More interfaces for NeuronCore to offer** to components. The first are the headers in `Apps/Nc`: the
  console, a program's start, an active object's own state and kept calls, watching an object, and a view
  ([ADR-061](ADR/ADR-061-what-an-instance-is-provided.md), [ADR-068](ADR/ADR-068-what-an-active-object-is-handed.md),
  [ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md)). Creating an object and passing a handle have none.
- **Optimization** in the compiler, and translating P-code to the machine's own instructions.
- **Debugging** an app, beyond the names and source lines that stand beside a component
  ([ADR-098](ADR/ADR-098-names-and-source-lines.md)).
- **Upgrades**: a new version of one component of an app while the others stay.

Decided since: the verifier's rules ([ADR-004](ADR/ADR-004-what-the-verifier-refuses.md)), the library's
floating point ([ADR-021](ADR/ADR-021-stage-2b-library.md), [ADR-024](ADR/ADR-024-stage-3b-library.md)),
and in [Compiler.md](Compiler.md) the attributes the macros expand to and what the compiler does with C that
the standard leaves undefined.
