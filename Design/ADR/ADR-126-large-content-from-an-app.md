# ADR-126 — Large content from an app

**Status:** in force in the code, not yet reviewed by the owner. Taken while carrying out package P47 of the build
plan, 2026-12-25.

## Context

Large content could be cut, sealed and synced ([ADR-081](ADR-081-how-large-content-is-cut.md)), and no app could make
any: `NcValue` hands over the whole value in one call, of at most 512 KiB. This record says how an app reads and changes
content that does not fit in its memory. How the runtime turns a change into chunks is
[ADR-127](ADR-127-an-edit-names-what-it-did-not-touch.md).

## Decision

### One interface with three operations

`Apps/Nc/NcContent.h`, fused, with the hash `a259d8a1…08e8`, for an object that one device decides:

| Operation | What it does |
|---|---|
| `Size(out count)`, read | How many bytes there are. An object nobody has written has none |
| `Read(offset, room, out bytes)`, read | As many as there is room for, up to 512 KiB, and fewer only where the content ends. None at the end and behind it |
| `Replace(offset, removed, bytes)`, write | Takes bytes away at an offset and puts up to 512 KiB in their place |

**`Replace` is the only way to change anything.** Overwriting, inserting, taking out and appending are the same operation
with other numbers. With a write at an offset and a way to set the size, an app that inserts ten bytes would have to write
everything behind them again, which is what cutting by content is there to avoid.

- **The removed bytes have to be there**, and the offset is at most the size. Anything else is *rejected* as a *bad value*,
  so there are no holes that nobody wrote.
- **The content has at most 4 GiB.** More is *rejected* as *too large*. The manifest would hold about 80 GB; the limit
  is on what one object asks of a device, and raising it changes no format.

### All of it or nothing

**What an activation changed is one version, committed with the intent being served.** Until then only that activation
reads it, also where parts of it are already in the store. If the power, the runtime or the component goes before the
commit, the content is as it was. There is no operation to save in between, since half an edit would then be a version.

A `Replace` that fails has changed nothing: whatever has to be read or stored for it is done before it is applied.

### Beside `NcValue`

- **An object has one content.** `NcContent` reads what `NcValue` wrote, so an app can move from one to the other.
  `NcValue` *rejects* reading what `NcContent` wrote, as *wrong interface*, also when it is short: its form is another one.
- **An activation writes with one of the two.** The other one is *out of order* after that.
- **`NcValue` stays the one for small state.** It costs one chunk and one step; `NcContent` costs at least two.

## What was not done

- **An object per file or a file interface.** Names, folders and opening are the app's or the workspace's matter. Files
  of the platform stay out ([Platform.md](../Platform.md#sealed-from-the-platform)).
- **Objects that merge.** Two devices that edit the middle of the same bytes have no result that is right for every app.
- **Writing outside an activation**, by a handle that stays open. It would need an owner, a lifetime and a rule for what
  a crash leaves, which the activation already has.

## What this leaves open

- **An app that takes in 4 GiB does so in one activation**, so within the deadline of one call and with none of it kept
  if it is cut off. Whoever needs more builds it in several calls, each a version.
- **Nothing says how far a long commit is.** The caller waits, or its call is *timed out* and is looked up
  ([ADR-116](ADR-116-looking-an-outcome-up.md)).

## How it was tested

On Linux with g++ 13. MSVC runs in CI.

- `Tests/RuntimeServiceCoreTests/ContentCallTests.cpp`: the three operations and what they refuse, moving on from a
  value, a runtime that ends at every step of a write, a removed device and a cache device.
- `Tests/SystemTests/LargeContentTests.cpp`: an app that ncc compiled writes 64 MiB on one simulated installation and then
  changes ten bytes in the middle and ten near the beginning. The other home device gets at most five new chunks for it, and all of the second version. In another
  test the power goes at ten moments around the two commits of a smaller content, and what is left is always
  the version before or the one after.
