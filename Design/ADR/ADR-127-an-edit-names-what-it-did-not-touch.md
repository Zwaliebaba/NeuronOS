# ADR-127 — An edit names what it did not touch

**Status:** in force in the code, not yet reviewed by the owner. Taken while carrying out package P47 of the build
plan, 2026-12-25. Like all cryptography here it has had no independent review.

## Context

A version of a large content is a layout and its pieces ([ADR-081](ADR-081-how-large-content-is-cut.md)). For `NcContent`
([ADR-126](ADR-126-large-content-from-an-app.md)) a change of ten bytes in 64 MiB has to send only a few chunks. Reading,
cutting and sealing everything again would give that too, since the same bytes seal to the same chunk, at 10 MiB a
second and with the whole content read.

## Decision

### Only what an edit touched is cut again

**A piece's end depends only on the bytes from its start on.** So the runtime cuts from the start of the first piece that
changed, and stops as soon as a cut falls where a piece of the old version began. Everything behind it stays as it is:
the new version names the same chunks. The result is the one that cutting everything again would give, and a test holds the
two against each other on random edits.

- **The last piece of content and the padding are done again when the size changes**, since the padding follows from
  the size and the last piece holds the first of it.
- **`BlobSealer` is gone.** It took content from the beginning to the end, and nothing used it. `BlobSeal` seals and opens
  one layout or piece, and `LargeContent` says which.

### Content version 2

**A manifest of large content has content version 2**, with the layout as its first chunk and the pieces after it. Version 1
is one chunk that holds the whole value, as before ([ADR-061](ADR-061-what-an-instance-is-provided.md)). A large content
with one piece, or with none, has version 2 as well. A merge object with version 2 is refused.

### What it takes in memory

- **Changed bytes are held open up to 8 MiB for an activation.** Beyond that, pieces that are certain are sealed and
  stored before the next change is taken. Chunks that no version comes to name are left over in the store like those of
  any commit that did not happen.
- **At most 12 MiB of opened pieces are held** for reading, which is enough for any one read.
- **One turn of the service cuts and seals at most one piece**, so other objects wait for at most 4 MiB of work.

### A new epoch seals every piece again

The broker lets a version name only chunks of this device under an epoch it may write in now, so after a removal the first
edit reads, seals and sends the whole content. The cuts stay where they are. ADR-081 left this open, and **it stays so**:
naming chunks of an earlier epoch would leave the removed device's key able to open what is current, and the broker has no
way yet to tell that an earlier version named them. A map of at most 32,768 entries keeps what was already sealed
again, so an attempt that is cut off by a deadline goes on at the next one. It is in memory and gone after a restart.

### A device that dropped the pieces

A cache device lets content go that was not used of late ([ADR-117](ADR-117-what-a-cache-device-keeps.md)), and the store
refuses a version of its own device whose chunks it does not have. Then the runtime reads all the pieces of the new version
once, which fetches them, and commits again. If one can't be had, the write is *not available offline* and nothing changed.

### The last version is looked for from the end

For an object that one device decides, the runtime read every change to find the last admitted one. It now begins with
the last change, and looks at twice as many each time that none counts. This holds for `NcValue` too.

## What it costs

- **A small edit stores two to four chunks**: its piece, the layout, now and then the piece after it, and the last piece if the size
  changed. That is about 1.2 MiB for each piece, and 4 MiB at most.
- **Its manifest names every piece**, about 96 bytes each: 5 KiB for 64 MiB, and 330 KiB for 4 GiB. It is written for each version.
- **Writing 4 GiB takes about seven minutes of cutting** on one core.

## What this leaves open

- **Old versions stay.** Each edit keeps the piece it replaced until P49 drops old versions.
- **A slow link.** One answer of the sync has up to 4 MiB and 30 seconds. Below about 1.1 Mbit/s a piece of that size does not
  arrive in time and is asked for again from its beginning, so large content does not get across such a link. The same
  happened in the simulation on its default link, which delays each datagram by up to 30 ms at random and so puts
  them out of order: the session takes that for loss. The system tests use a near link. This was so
  before, and no content was large enough to show it. The remedy belongs to the sync: a chunk in parts, or a deadline
  that moves with what arrives.
- **Sealing again after a removal shows a storage node** that the content is the same one, by the sizes of its pieces.

## How it was tested

On Linux with g++ 13, AddressSanitizer and UndefinedBehaviorSanitizer. MSVC runs in CI.

- `Tests/RuntimeServiceCoreTests/LargeContentTests.cpp`: random edits, each held against the content cut anew as a whole. An
  edit reuses the pieces it did not touch, and layouts and pieces that were changed or moved are refused. The bounds of the
  cuts are 256 times smaller there.
- `ContentCallTests.cpp` and the system tests, as in ADR-126.
