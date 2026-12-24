# ADR-026 — Stage 3c: the compiler checks a call against its protocol

**Status:** accepted by the owner, 2026-12-20, as written. The owner chose the scope, the report and the handles
followed. A compile has since reported more than one error ([ADR-028](ADR-028-several-errors-from-one-compile.md)) and
warns ([ADR-029](ADR-029-what-ncc-warns-of.md)); this check still reports its first and no more.

## Context

A handle may declare states, and each operation the states it is allowed in and the state it leaves the handle in
when its effect is *done* and when it is *none* ([Components.md](../Components.md#handles-and-protocol-state)). The
runtime keeps the state and refuses a call the state does not allow, with *rejected*; that is the enforcement, and the
only one, since the runtime trusts no compiler (AGENTS.md R27). Components.md also has the compiler check what it can
see and report a call that can never be in order, as a help to whoever writes the app. [Compiler.md](../Compiler.md)
deferred that to a later stage, and the owner made it stage 3c, the last piece of stage 3.

What ncc can see is limited. A handle's state lives across calls into the component, so a function can be entered
with its handles in any state they can reach. Ncc stops at the first error, and warnings are deferred. A component
imports each interface once, so `NC_IMPORT(Type)` names one handle.

## Decision

- **The check reports only what is refused on every path** *(owner)*. A call is reported when no state its handle can
  be in where the call stands allows it. Anything the check can't see makes the set of states larger, never smaller,
  so it never reports a call that could be allowed. It is a help and not the enforcement: the runtime's check is
  unchanged.
- **It is an error** *(owner)*: `CallOutOfOrder`, at the call, and the compile stops as at any other error. Such a call
  can only ever be answered *rejected*, so refusing to build it costs a correct app nothing, and the model of one
  error per compile stays.
- **It follows the handles of imports, and nothing else** *(owner)*. A call whose handle argument is
  `NC_IMPORT(Type)`, through conversions only, is followed. A handle held in a variable, a parameter or memory is
  not.
- **It looks within one function** *(owner)*, by data flow over the function's paths, with the sets of states as the
  values:
  - **At entry, each import's handle may be in any state its protocol can reach** from its first state, by any
    operation and either effect. The closed state is one of them when an operation can close the handle.
  - **A followed call** on an import's handle, with the set S before it: if no state of S allows the operation, the
    call is reported. Otherwise the set after it is the *done* and *none* states of each state of S that allows it,
    together with each state of S that does not, since a refused call changes nothing.
  - **After *timed out*, the runtime's state is unknown** until the intent is resolved. The retry that resolves it has a
    rule of its own ([ADR-047](ADR-047-asking-for-a-retry-in-c.md)). The check takes the call's *done* and
    *none* states, which allow at least what the unknown state does, so it reports nothing the runtime could allow.
  - **A call of an operation whose handle is not followed**, or that is given another interface's handle, leaves every
    interface it could reach in any state its protocol can reach.
  - **A call of a function of the program** leaves each interface that function may call, itself or through the
    functions it calls, in any state its protocol can reach. Which interfaces those are is worked out once over the
    functions reached. A call through a pointer may call anything, and leaves every interface so.
  - **Branches and loops** join the sets of their paths: `if`, `switch` with its `case` and `default`, the loops,
    `break`, `continue`, `goto` and labels, `return`, and in an expression `&&`, `||`, `?:` and the comma. Calls in
    an expression are taken in the order ncc evaluates them. The sets are finite and only grow, so the data flow
    ends.
  - **Code no path reaches** has no states, and nothing in it is reported.
- **It runs after joining and laying out, before generating**, over the functions reached, in the order of their
  numbers. The first call reported in that order, and in the order ncc evaluates within a function, is the error.

## What this forecloses

- A call out of order that depends on what happened in another function, or on a handle in a variable, is not
  reported; the runtime still refuses it, and the app sees *rejected*.
- A program that makes a call it knows will be refused, to see *rejected*, does not compile. It has to reach the
  call through a handle in a variable.
- Following state across functions, or through a handle held in a variable, is a later decision, not a change to this
  one's rules: whatever is added must keep the rule that nothing is reported that could be allowed.
