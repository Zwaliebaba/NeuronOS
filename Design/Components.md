# Components, P-code and the compiler

**Status:** first design, agreed with the owner; last changed 2026-12-19. It covers the scope set
in [Vision.md](Vision.md#scope-of-the-first-design), and builds on [Execution.md](Execution.md),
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
- **Each instance has one flat memory.** A pointer in the app's C is an offset into it, and the
  runtime checks every access against its bounds. A fault in an app's own code can corrupt that
  instance's memory and nothing else.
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

## The compiler

- **A compiler written here turns C into P-code.** It builds apps and nothing else. NeuronCore
  itself — the services, the ports, the runtime and the compiler — is C built with LLVM.
- **It accepts ordinary C**, the same C23 the rest of the tree is written in, with pointers and
  casts. What makes an app safe to run is the flat memory and the runtime's checks, not a
  restriction on the language.
- **What NeuronCore adds to C is in headers** wherever it can be: types, and attributes the compiler
  understands ([Interfaces](#interfaces)). The compiler is dedicated to NeuronCore, so it may know
  more than a header can say, and each such addition is an ADR.
- **The routines a C library would provide to an app are written here** *(follows)*, as they are
  for NeuronCore itself (AGENTS.md R14).
- **clang is the reference it is tested against** *(follows)*. A test program is built twice — by
  the compiler into P-code and run on the interpreter, and by clang into the machine's own
  instructions — and the two must print the same. That checks the compiler and the interpreter
  together, and is the nearest thing to an outside reference that P-code has. It only works for
  programs whose behavior C defines, which the tests must therefore be.
- **It is the largest single piece of work in the project.** That is known and accepted, and it
  stands in front of the prototype's first stage: the demonstrator's component is C, built by this
  compiler.
- **The interpreter and the verifier are tested on their own, below the compiler.** Every
  instruction has known-answer tests, including each case in which it stops the instance, and
  every rule of the verifier has a component that it refuses. They are written out as encoded
  instructions in the unit tests. No program whose behavior C defines reaches an oversized shift
  or a division by zero, so the comparison with clang never tests what the runtime's promise of
  one defined result rests on (AGENTS.md R27).

## Interfaces

- **An interface is a C header.** It declares the functions a component exports or imports, and the
  types they pass. There is no second interface language and no generated binding.
- **Attributes say what C can't.** They mark a type as a [handle](#handles-and-protocol-state), give
  a handle its protocol, and say whether a [link](#components-and-links) is fused or splittable.
  Each is written through a macro from one NeuronCore header, which expands to nothing for a
  compiler that does not know the attribute. The same header then compiles under clang for the
  reference run, where an unknown attribute would otherwise be an error.
- **Its interface is a component's request for authority.** What it imports lists what it needs.
  Starting it means handing it a handle for each import, and it can reach nothing it wasn't handed
  (AGENTS.md R19).
- **Only two kinds of thing cross an interface: a value, which is copied, and a handle.** No pointer
  into one component's memory means anything in another, so components share nothing.
- **The compiler writes the interface into the component** *(follows)*, in one canonical encoding,
  because the runtime has to check calls against it and can't read C. That encoding, not the
  header's text, is what is hashed and signed.
- **An operation that may leave the machine says so in its interface** (AGENTS.md R20): it takes a
  deadline and returns one of the fixed outcomes ([Failure.md](Failure.md#outcomes); AGENTS.md
  R22).

## What a call carries

- **A call is a message: bytes, and a separate list of handles.** The bytes are the call's values
  in the interface's canonical encoding, not C's layout of them in memory, so no padding, pointer
  or word size crosses an interface. Handles travel beside the bytes and never inside them, so no
  byte pattern can be mistaken for one.
- **A handle is lent for the call or given for good**, and the interface says which.
- **The caller provides the memory for the result.** Nothing is allocated in one component on
  behalf of another.
- **One decoder in the runtime turns a message into arguments, driven by the interface's table.**
  Packing is not left to code the compiler writes into each component: the runtime trusts no
  compiler (AGENTS.md R27), and one decoder is one thing to verify and to fuzz.
- **The record is the same on an IPC channel and in a datagram.** A call carries the interface,
  named by the hash of its canonical encoding; the operation; the intent it belongs to, or the mark
  that it is a read; what is left of the deadline; the capability — a handle's number on a channel,
  the token and its chain in a datagram; and the values. Its answer carries the effect, the
  outcome, a typed detail, and evidence where there is any
  ([Failure.md](Failure.md#outcomes)).

## Handles and protocol state

A handle already has a lifetime: once it is closed, using it fails. A protocol adds the order of
the calls in between.

- **A handle type may declare states**, and for each state the calls that are allowed in it. A
  session that must be opened before it is read, and can't be read after it is closed, says so in
  its header.
- **The state after a call depends on the call and on how it ended.** A failed *open* leaves the
  handle closed. So a protocol is a table of state, call and outcome.
- **The runtime keeps the state and enforces it.** A call that the handle's state does not allow is
  refused before it reaches whatever is behind the handle.
- **The compiler checks what it can see** *(follows)*, and reports a call that can never be in
  order. That helps whoever writes the app. It is not the enforcement, because the runtime trusts
  no compiler.
- **After *timed out*, the state is unknown** ([Failure.md](Failure.md#outcomes)). The call may or
  may not have taken effect, so the protocol can't say which state the handle is in. Until the
  intent is resolved, the only calls allowed are the ones that resolve it: retrying under the same
  intent, or looking the outcome up.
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
- **Every link between two components is declared as one of two kinds:**

  | Kind | What it means |
  |---|---|
  | **Fused** | The two components always run together, on one machine. A call across the link is a plain call. |
  | **Splittable** | The two components may run on different machines. Every operation across the link takes a deadline and returns one of the fixed outcomes, whether or not the two are together right now. |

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

- **The instruction set**: stack or register, its instructions, and how it is versioned.
- **The component format**: how P-code, the interface and the links are laid out, and how the
  manifest signs them ([Execution.md](Execution.md#deferred)).
- **The verifier's rules**, written so that each can be tested.
- **Floating point**: the exact results, including which bit pattern a result that is not a number
  has.
- **The attributes**: how each is spelled, and what else the compiler knows beyond a header.
- **The call record's exact encoding**, on a channel and on the wire.
- **The interfaces NeuronCore offers** to components.
- **How a refused call reaches the app**: stopping the instance, or an outcome it can handle.
- **What the compiler does with C the standard leaves undefined.**
- **Optimization** in the compiler, and translating P-code to the machine's own instructions.
- **Where the compiler runs**: as a development tool only, or also inside NeuronCore as a component.
- **Debugging** an app.
- **Upgrades**: a new version of one component of an app while the others stay.
