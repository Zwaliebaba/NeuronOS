# ADR-106 — The screen's process

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P37).

## Context

[ADR-123](ADR-123-who-holds-the-window.md) gives the window to a confined program that does nothing else, `Screen`, with
one channel, to the runtime. It left open when it runs, what it is told, what it tells, and what happens when it or its
window ends. [ADR-120](ADR-120-what-a-view-hands-over-to-be-drawn.md) says what a view hands over to be drawn.

## Decision

### When it runs

**The launcher starts a screen only with `--screen on`.** It is off otherwise: nobody sits at a node or a server, and a
process that is never started can't be attacked. The launcher knows no key and no role, so it can't find this out itself.
Whoever installs a device that a person sits at writes it down.

It is started like the other services, after the runtime, with the grant of the display and no other. **When its process
ends unexpectedly it is started again**, and the runtime shows it everything anew. The rest of the installation doesn't
notice: the workspace is the runtime's, and `Screen` keeps nothing.

**Closing the window stops the installation**, as closing the launcher's own console does. `Screen` ends with status 102
for it. *This is for the owner to confirm.* The other choice is that the installation goes on without a window. Then a
device keeps answering calls after its owner thinks it is off, and there has to be a second way to stop it and a way to
get the window back.

### What the two say

| Call | From | Holds |
|---|---|---|
| `ShowPicture` | Runtime | Everything there is to see from now on: a list for the workspace, one app's list with the item of the workspace that is its frame, and a question of NeuronCore's own. Its number rises |
| `TakeInput` | Screen | One thing the person did, the number of the picture they had before them, and whether the question in it can be read |

- **Input names an item, not a pixel.** `Screen` alone knows where a list's items came to be drawn. It says the layer, the
  item and the place in its text.
- **Input names the picture it was done at.** A press that was meant for what was there before can be told from one that
  is meant for what is there now ([ADR-107](ADR-107-how-neuroncore-asks-you.md)).
- **One picture is on its way at a time.** What changes meanwhile goes into the next. A slow screen gets fewer pictures
  and never old ones.
- **A list of NeuronCore's own that breaks a rule is refused**, with detail 240, and what was there stays. An app's list
  that does is left out, and the rest is shown.
- **What a person does while the runtime doesn't take it waits, at most 256 of it.** Beyond that all of it is dropped, and
  the runtime is told that presses were lost.

The records' readers are in `Encoding` and fuzzed with the others.

### Letters until there is a font

The owner has not chosen a font. `ScreenCore/StandInFont` draws its own letters, stroke by stroke, and comes from none.
It has the letters of ASCII and of the languages of western Europe. It has no kerning and no hinting, and looks like it.
A font replaces one function.

### What it ends with

| Status | Why |
|---|---|
| 0 | It was asked to stop |
| 1 | It was started wrongly |
| 2 | The runtime broke the channel's contract |
| 3 | A channel failed |
| 4 | There is no window, or the platform took it away |
| 102 | The person closed the window |

## What it leaves

- **`Screen` that was taken over can press for you.** [ADR-123](ADR-123-who-holds-the-window.md) says so. What takes a
  root key it can't give, once that key is a security key you touch (P36). What takes a press alone, it can: suspending a
  device, stopping an object, marking a task sensitive, and letting a home device run something.
- Touch, composed text, tools that read a screen aloud, and the clipboard are not in it. Each item already says what it is
  and what it is called.
- One window for one installation.
- It has run on the simulated platform. A person at a real display has not seen it.

## Tests

`Tests/ScreenCoreTests` holds the program against a stand-in for the runtime and its pictures pixel by pixel.
`Tests/LauncherCoreTests` holds when it is started and what its end does. `Tests/SystemTests/ScreenTests.cpp` starts two
whole installations with a screen each and does with pointer and keys what a person does.
