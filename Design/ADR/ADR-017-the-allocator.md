# ADR-017 — The allocator

**Status:** accepted by the owner, 2026-12-19, in four points:
- the allocator is written in C, in `Apps/Libc`, over a free list in the component's heap;
- `malloc` gives a null pointer when the heap can't hold what is asked for;
- a component that reaches the allocator has a heap of 1 MiB unless its build states another size;
- a pointer that `free` or `realloc` can't have given out stops the instance.

The rest was chosen while building, and was confirmed by the owner, as written, on 2026-12-22.

## Context

Stage 2a of [Compiler.md](../Compiler.md#the-stages) brings `malloc` and its kin. R16 asks that every allocation have
an owner and a bound. Stage 1 left the heap at zero bytes: `CompileOptions::heapBytes` existed, nothing used it, and
the layout put an empty heap between the data and the call area
([Compiler.md](../Compiler.md#the-memory)). The draft said the library learns where the heap begins and ends from
"two addresses the compiler knows", without spelling them.

## Decision

- **The heap's bounds are two built-ins, `__nc_heap_begin()` and `__nc_heap_end()`.**
  - Each returns a `void*` and becomes a `const64` of the address. Both are declared in `Apps/Libc/NcLibc.h`, which
    no app includes.
  - Like `__nc_end`, the names are the implementation's to give.
- **Reaching either built-in is what gives a component a heap.**
  - The reach from what a component exports notes a call of either one.
  - With no `heapBytes` in the build, a component that reaches one gets `HEAP_BYTES_DEFAULT`, which is 1 MiB, and one
    that doesn't gets none.
  - So a program that never allocates pays nothing in its memory.
  - A build that states `heapBytes` gets that size, rounded up to 16, whether the allocator is reached or not.
  - The heap is checked against `MEMORY_BYTES_MAX` like everything else in the layout.
- **The allocator is `Apps/Libc/Heap.c`: `malloc`, `calloc`, `realloc` and `free`.**
  - Every block has a header of 16 bytes: its size, then a tag. A block's size includes its header and is a multiple
    of 16. The heap begins on a multiple of 16, so what is given out is aligned to 16, as `max_align_t` is on 64-bit
    Linux.
  - The free blocks form a list in address order, linked through their tags, and `malloc` takes the first one that is
    large enough.
  - A block is split when what is left would be at least 32 bytes, and what is left stays free in the same place in
    the list.
  - `free` puts a block back in address order and joins it with a free neighbor on either side, so the heap doesn't
    fragment into pieces that sit side by side.
  - Nothing depends on anything but the calls made, so one program allocates the same way on every run and every
    machine.
- **The tag says a block is in use.**
  - A block given out has the tag `0xA110C0DE00000000` XOR its own address.
  - An address in the memory never has those high bits set, so a tag in use is never a free block's link, nor 0.
- **A pointer that fails the allocator's check stops the instance** with `stop 7`, `NC_LIBC_HEAP_MISUSE_CODE`,
  after flushing standard output, as `abort` does with 6.
  - The check: the pointer is in the heap, at a multiple of 16 from its start and past the first header, and the
    header before it is a block in use whose size fits the heap.
  - That catches a pointer `malloc` never gave out, a pointer into the middle of a block, and a second `free`.
  - It is not proof against a program that writes over a header. The interpreter's checks still keep the instance
    inside its own memory whatever the heap holds (R27), so the worst such a program can do is to its own data.
- **What C leaves to the implementation:**
  - `malloc(0)` gives a block of its own, as glibc does;
  - `realloc(p, 0)` frees `p` and gives a null pointer;
  - `realloc` keeps the block when it is already large enough, and otherwise moves it;
  - `calloc` gives a null pointer when the product would overflow.

## Confirmed by the owner

1. The spellings `__nc_heap_begin` and `__nc_heap_end`.
2. The heap given only to a component that reaches one of them, and a stated `heapBytes` given whether or not.
3. First fit over a list in address order, splitting above 32 bytes, and joining on both sides. This is simple, and
   its cost grows with the number of free blocks. A faster scheme is an optimization for later, and the tests here
   hold it to the same results.
4. Stop number 7 for misuse, kept apart from `abort`'s 6 so that the two can be told apart. glibc would report both
   as 6.
5. The answers for `malloc(0)` and `realloc(p, 0)`. A compiler test must not depend on them: C23 makes the second
   undefined.

## What this forecloses

- **An allocator in the runtime, behind an interface.** The heap is the instance's own memory. The runtime bounds it
  when it starts the instance, and accounts for nothing inside it.
- **A heap that grows.** Its size is fixed when the component is built. A program that needs more says so in its
  build. There is no `sbrk`.
- **Compiler tests that print addresses, or that run the heap out.** The reference's allocator is glibc's, with a
  heap of another size, and under AddressSanitizer an allocation that is too large stops the program instead of
  giving null. What depends on the heap's size, and on misuse, is tested in the suite with a written expectation.
