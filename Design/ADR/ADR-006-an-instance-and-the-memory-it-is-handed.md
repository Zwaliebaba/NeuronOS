# ADR-006 — An instance, and the memory it is handed

**Status:** in force in the code. That the memory is handed in was decided by the owner on
2026-12-19. The rest was settled while writing the interpreter and is for the owner to confirm.

## Context

[Components.md](../Components.md#the-p-code-machine) says what an instance is: a memory of the
size its component declares, frame slots set aside at the start, and the functions the runtime
calls. It does not say who provides the memory, what a machine's ceilings are held against, or
what the program that embeds the runtime calls to make an instance run. `Runtime::Instance` had to
answer all three, and the port, confinement and IPC that will sit on top of it are not built.

## Decision

- **Whoever starts an instance hands in its memory** *(owner)*: one region of exactly the size the
  component declares, every byte zero, kept by the caller for as long as the instance lives. The
  runtime allocates none of it and writes the memory image at its start. AGENTS.md R16 already
  says an instance's memory reaches its process from the port as one region; this is the same
  edge, with a test's `std::vector` standing where the port's pages will. A region of any other
  size is refused, and the runtime does not check that the bytes are zero: that is the caller's
  side of the contract, and checking it would touch every page of a memory that is meant to cost
  only what the instance uses.
- **The frame slots are the runtime's, and are held against a ceiling the caller states.**
  `InstanceLimits::frameSlotCountMax` is the machine's ceiling
  ([Components.md](../Components.md#the-p-code-machine), Limits). A component that declares more is
  not started, and the number is compared before anything is sized by it (AGENTS.md R16). All of
  them are set aside when the instance starts, as the design says.
- **The record of each call that has not returned is kept beside the frame slots**, never in the
  instance's memory. Every function has at least one slot (ADR-004), so there are never more such
  records than frame slots, and the same ceiling bounds both.
- **An instance points to its component and to its memory, and owns neither.** Both must outlive
  it. Two instances of one component share the component's bytes and nothing else.
- **Three calls make an instance run.** `Start` makes one. `Enter` begins a call of a function, by
  its number, with its parameters as slots. `Run` runs that call for a budget of steps and says
  how it stopped: *paused*, *returned*, *ended* or *faulted*. Nothing runs before the first
  `Enter`, and after a return the instance is idle and its memory is as the call left it.
- **Entering a function by its number is the runtime's own edge, not something an app sees.** A
  call that arrives across an interface will end in the same entry, after the one decoder has
  laid its values out; until that is built, the tests of the instructions use the entry directly.
- **An instance that ended or faulted stays so.** It can't be entered again, and `Run` gives the
  same answer each time it is asked.
- **Entering a function whose frame does not fit is a fault of kind 4**, reported at that
  function's first instruction, since no instruction made the call.
- **An instance keeps no state outside itself** (AGENTS.md R19): no global, no static, nothing
  looked up by name. Until calls across an interface are built it is handed nothing, so `calli`
  and `retryi` answer *rejected* with the detail *no such handle* for whatever number they are
  given, which is what the design says of a number that names no handle.

## What this forecloses

- **A memory that grows, or that the runtime allocates.** The design already rules out the first.
  The second would put a number from a component's header into an allocation inside the runtime.
- **Frame slots handed in by the caller.** They could be, like the memory. Nothing needs it yet,
  and a region the interpreter indexes on every instruction is simpler to keep sound when the
  interpreter made it.
- **Running a function without entering it first**, and entering a second call while one is in
  progress. A component handles one call at a time
  ([Components.md](../Components.md#components-and-links)).
