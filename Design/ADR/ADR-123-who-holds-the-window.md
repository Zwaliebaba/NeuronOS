# ADR-123 — Who holds the window

**Status:** taken by the session that built it, 2026-12-22, for package P45 of the
[build plan](../BuildPlan.md). It is for the owner to confirm. The window itself is
[ADR-122](ADR-122-a-window-keys-and-the-pointer.md).

## Context

Whoever has the window reads every key typed in it, sees all that is shown, and can show anything. On
Windows any process of the person's session can open a window, and a process with one can ask for the
state of keys. Until now nothing in the port kept a confined process from either.

## Decision

### A process of its own: the screen

**The window belongs to a confined program that does nothing else, `Screen`.** It holds the window and one
channel, to the runtime. It holds no key of the device, no content key, no socket and no store. The
launcher starts one for an installation that a person sits at, and none on a node. It is built as
[ADR-106](ADR-106-the-screens-process.md) says.

It turns what is to be drawn into pixels, with `Drawing`, and passes what the person did to the runtime.

Why no other process has it:

| Process | Why not |
|---|---|
| **An app's instance** | One app could read another's keys, and draw what passes for NeuronCore's own request for approval |
| **The runtime** | It holds the content keys and every handle. A window brings the largest part of Windows's kernel into reach, and code of Windows's own that reads what other programs send it |
| **The identity broker** | The same, with the device's keys |
| **The launcher** | It is not confined, as only the process for a security key is beside it ([ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md), proposed) |

**What that leaves is stated, and is a lot.** A `Screen` that has been taken over sees all that is shown and
typed, and can press an approval in the person's place. It can't send, and can't read an
object that isn't on the screen. It signs one thing only: a switch, with a fallback key that a person typed into it,
which counts only together with a root security key
([ADR-158](ADR-158-the-fallback-key-on-paper-and-at-the-screen.md)). And it reads lists of what to draw that apps have made. So the reader of
those lists has to be as sound as any that reads from strangers, and P44 fuzzes it. Whether an approval
needs something that `Screen` can't do alone, such as a touch of a security key, is in
[ADR-107](ADR-107-how-neuroncore-asks-you.md), and the key itself is P36.

### The grant

**`ProcessGrants::display`**, which is false like the others unless the launcher says otherwise. Without it
`OpenWindow` is `Denied`.

### How Windows holds to it

- **Without the grant, the process can make no call into the part of Windows's kernel that windows, keys, the
  pointer and drawing are in.** It is started with
  `PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON`, which can't be changed
  afterwards. It is the whole of it and not a list of functions, and it takes the same large piece of
  the kernel away from an attacker inside any NeuronCore process.
- **So `user32.dll` can't be loaded there**, and a program that links it may not start. The port finds its
  functions when it opens a window. No NeuronCore program may link `user32.dll` or `gdi32.dll`.
- **With the grant, the job forbids what a window doesn't need:** reading and writing the clipboard, which
  would be a way around the egress check, changing the person's settings or the display's, making or
  switching desktops, ending the session, and sharing names with other programs. These hold for every
  process.
- **With the grant, Windows loads no code of other programs into the process**, such as legacy input methods
  and global hooks.
- **The job does not keep the process from handles to other programs' windows.** The flag for that is
  `JOB_OBJECT_UILIMIT_HANDLES`. It was left out because it may also keep out the system's own cursors, which
  was not tried.

## What it does not stop

- **Other programs of the person's account** can read the screen and the keyboard, as
  [Platform.md](../Platform.md#sealed-from-the-platform) says.
- **`Screen` asking Windows about keys typed elsewhere.** What a confined process with a window learns about
  the keys of other programs is Windows's to say, and was not tested.

## How it was checked

`Tests/PortProbe` is started with and without the grant. Without it, it asks the port, and then Windows
itself, for a window and for a key, and gets neither. With it, it opens a window, shows a frame, and reads from
its job that the limits above are there. It needs no capability of its AppContainer for that. Both pass on a CI
runner's Windows Server 2025, and so does every test of a process without the display, the network gate's kind
included. Windows 11, and a person at a real display, were not tried. The simulated port checks the grant by code.
