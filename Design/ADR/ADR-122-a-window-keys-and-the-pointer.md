# ADR-122 — A window, keys and the pointer in the platform contract

**Status:** taken by the session that built it, 2026-12-22, for package P45 of the
[build plan](../BuildPlan.md). That NeuronCore draws everything itself is the owner's decision of the same
day ([Platform.md](../Platform.md#deferred)). Everything else here is for the owner to confirm. Which
process has the window, and how every other is kept from one, is
[ADR-123](ADR-123-who-holds-the-window.md).

## Context

The contract had no display ([ADR-025](ADR-025-the-platform-contract.md)). NeuronCore draws everything
itself, so what it needs of a platform is a surface that takes pixels, and what the person does there:
keys, text and the pointer. `Drawing` ([P44](../BuildPlan.md)) turns a list of what to draw into those
pixels.

## Decision

### The window

- **`OpenWindow(title)` gives a window, and one process has one at a time.** The platform chooses its place
  and size and draws its frame and title. NeuronCore draws all that is inside.
- **`WindowChanged` says how it is, and is the first thing said of it:** the pixels there are to draw on,
  the dots per inch, whether it can be seen, and whether it has the focus. It is said again whenever any
  of that changes, always whole.
- **Pixels are the display's own.** The platform scales nothing. The dots per inch, 96 for a size of one,
  say how large the person wants things to be, and drawing to that is `Drawing`'s.
- **Closing is asked.** `WindowCloseAsked` says that the person wants it, and the window stays until
  `CloseWindow`. `WindowFailed` says that there is none, or no longer.

### Frames

- **The caller draws a whole frame in memory of its own, and `ShowFrame` copies the part that changed.** The
  caller may draw on as soon as the call returns. The port keeps the frame, because Windows asks for it
  again when something that covered the window goes away.
- **A pixel is four bytes: blue, green, red, and one that is not read**, in sRGB, rows from the top down.
  It is what `Drawing` makes and what Windows takes, so nobody converts.
- **One frame at a time.** The next is `Full` until `FrameShown`. That says that the window has the frame,
  and not that the display has shown it.
- **A frame may have another size than the window**, because the person can size it while a frame is being
  drawn. The frame goes at the top left, and what it doesn't cover is black. A frame of another size than
  the last is read whole, whatever part was named.

### What the person does

- **Keys and text are two things.** `KeyChanged` is for commands and names the key by what the person's
  layout has on it, so Control and Z are the same command on every layout. `TextEntered` is for writing,
  and gives one character at a time, whichever keys it took. A key the contract has no name for is not
  reported, and what it writes is.
- **`PointerChanged` and `WheelTurned`** give places in pixels from the window's top left. While a button is
  held, the pointer is followed outside the window too, so that the button is heard to come up.
- **What is held can be lost, and `InputLost` says so.** When the window loses the focus, no key or button is
  said to come up. A made-up release would look like the end of a click, on a button that may be an
  approval.
- **AltGr is no modifier.** Windows says it as Control and Alt, and the port takes both away. The cost is
  that the left Control with the right Alt is no command on any keyboard.

### Bounds

| Bound | Value | Why |
|---|---|---|
| `WINDOW_SIDE_PIXELS_MAX`, `WINDOW_PIXELS_MAX` | 16,384 and 2²⁵ | `Drawing`'s own. It holds 7680 by 4320, at 128 MiB. A larger window is reported as cut to it, and the rest is black |
| `WINDOW_TITLE_BYTES_MAX` | 256 | Chosen |
| `WINDOW_INPUT_COUNT_MAX` | 256 events | Chosen. More than a person does while a frame is drawn |

- **Movements that nobody has taken yet become one**, and so do turns of the wheel and changes of the
  window. None is moved past a click, because a click is where the pointer was.
- **Beyond the bound, all that waits is dropped, and `InputLost` says so.** Dropping only the newest would
  leave the process working through what the person did a while ago, on a screen that has changed since.

### One queue for every port

`Platform/InputQueue` holds what a window has to tell, and keeps the promises about order, bounds and
what is held. `Platform/FrameCopy` checks and copies frames. Neither touches a platform. The Windows port
and the simulated one both use them, so the two can't differ there.

`Tests/PlatformTests/WindowContract.h` holds the contract's tests once, as `StoreContract.h` does for stores
([ADR-113](ADR-113-reading-back-and-removing.md)). In the simulation the test is the person at the window.

### On Windows

- **The window has a thread of its own.** Windows sends a window's messages to the thread that made it, and
  keeps that thread for as long as the person drags an edge. The process's own thread never notices.
- **Frames are drawn with GDI's `SetDIBitsToDevice`.** It takes memory as it is, and works without a graphics
  card. Direct3D would be a second kind of memory to own and a driver in the process, for a picture that
  the processor has already made.
- **`user32.dll` and `gdi32.dll` are loaded when a window is opened, and never linked**, for ADR-123's reason.

## What it does not do

- **Composed text.** What a Japanese, Chinese or Korean input method writes should arrive as text, but the
  port doesn't say where on the screen the text is being written, so its window may appear elsewhere. The older
  kind of input method does not load (ADR-123).
- **Accessibility.** The platform's screen readers see a window with nothing in it.
- **Touch and pens**, but for what Windows turns into a pointer by itself.
- **The pointer's shape**, which is always an arrow; the clipboard; dropping a file on the window; a
  second window.
- **A modifier held since before the window got the focus** is not known, until it is pressed again.
- **When a frame reaches the display.** An animation is paced by the clock.

## How it was checked

- **The shared tests pass on both ports**: on the simulated one in 20 simulated orders each, and on the
  Windows one on a CI runner's Windows Server 2025, in Debug. There the test sends the window the messages that Windows would. That
  Windows does send them for a real keyboard was not tested.
- **`InputQueueTests`** say 3,000 random things to a queue in each of 200 runs, and hold what comes out to the
  promises above.
