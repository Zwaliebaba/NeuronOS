# ADR-142 — Bringing in an app

**Status:** not yet reviewed by the owner, and nothing of it is built. Taken while carrying out the build plan the
owner asked for, 2026-12-24 (package P57). What is said here of Windows was read in Microsoft's documentation and in
our port, and has not been tried.

## Context

[ADR-096](ADR-096-publishing-an-app.md) says what it is to publish an app and to countersign somebody else's. It left
the tool for a person to the workspace. Today only the fixture tool publishes, into an installation that is stopped.
The app itself is made on Windows, by `Ncc.exe` or by a stranger, and NeuronCore is [sealed from Windows's
files](../Platform.md#sealed-from-the-platform).

The build plan proposed a small program that hands one package to the running installation at any time, after which
the package waits for you. Four things are wrong with it:

- **A door that is always open is there for every program of your account**, day and night. It could fill the waiting
  place or put questions before you until you press yes to be rid of them.
- **A package that turns up by itself can be taken for yours.** You hand in your own, and approve the one that another
  program slipped in a second earlier.
- **It doesn't say who reads the bytes.** The runtime holds the content keys of what is open. It is the last process
  that should read a stranger's component.
- **A channel goes both ways.** One that joins the runtime to a program outside NeuronCore is a way out that the
  egress check never sees.

## Decision

### You open the door

**The door is shut until you press *Bring in an app*, in a task.** It is open for five minutes or for one connection,
whichever ends first. Then it is gone, and for another package you press again. So no program can bring anything in by
itself, and no question comes that you didn't begin. Pairing by a code works the same way
([ADR-076](ADR-076-the-owners-door.md)).

**The screen says how the door closed**, since the two mean different things: *nobody came* in five minutes, or *a
program used the door and brought no whole package*. The second adds that, if `HandIn` told you that it found no door,
another program of your account was there first. What was wrong with a package that did arrive is said too.

The button is there only on a home device you sit at, since no other may publish. The launcher opens no door in an
installation without a screen, whoever asks.

### A small program hands one package over

**`HandIn --installation "C:\NeuronCore\home" "C:\Apps\Board.package"`** reads one file, sends it through the door,
prints the package's number and what became of it, and ends. It is not part of the installation. It holds no key and
the installation believes nothing it says. No path, file name or handle of Windows's crosses: only the package's bytes
do. If no door is open it says that you have to open one first.

**So NeuronCore still opens no file of Windows's and saves none.** What is new is one way in, for an app's package and
nothing else, one for each press, and nothing of yours goes out by it.

### A process of its own reads it

**`Intake` is a confined program that the launcher starts when you open the door, and that ends with it.** It has two
channels, the door and the runtime, and is granted nothing: no key, no socket, no store, no window. It has an
AppContainer of its own and not the instances', which share theirs.

1. The runtime asks the launcher for it, with a request of the fixed shape that starts an instance. The launcher makes
   the door and hands `Intake` its end unread. One `Intake` runs at a time.
2. `Intake` reads the size first and refuses what is too large before it takes any more.
3. When it has the whole package it reads it as the runtime will at every start: the manifest, the publisher's
   signature, each component, each link. Its program doesn't contain the interpreter, so it can't run any of it.
4. If all of it holds, it passes the package on to the runtime. It answers `HandIn` with one of a fixed list of words.

**A new process for each package**, so one that takes `Intake` over has nothing to wait for: the next package gets
another.

**The runtime doesn't believe `Intake`.** A package made to take it over could have it say that all is well. So:

- **Before your yes the runtime reads the manifest and the publisher's keys and signature, and no component.** It
  checks the signature itself and holds every build against its hash in the manifest. To it, a build is bytes to be
  hashed. The readers of these records are small, bounded and fuzzed.
- **After your yes, and before it publishes, it checks the components and links itself**, as it does before every
  start. If `Intake` let something bad through, nothing is published, and the version you have goes on running.

What `Intake` is for is that a component from a stranger is taken apart where there is nothing to take, before you
have said anything about it.

### Where a package waits

**In the runtime's memory, one at a time, for at most an hour.** It is never written down before your yes. It goes
when you say no, when you open the door again, when the hour is over and when the installation stops. After a power
cut you hand it in again. So a refusal has nothing to clean up, and nothing that was not approved is stored, synced or
backed up.

**A package is at most 64 MiB**, and holds what a publication holds ([ADR-096](ADR-096-publishing-an-app.md)): the
manifest, the publisher's keys and signature where there is one, the sizes and the builds. Today's components are some
73 KB. So the most that anybody can make an installation hold is one package in `Intake` and one in the runtime, and
only after you pressed.

### What the manifest has to say besides

A question can be asked only about what can be read before a component is. So the manifest gets four things, in place,
as long as nothing real is stored:

| Field | For |
|---|---|
| The app's name | The question. It has none today |
| **Its mark**: 32 random bytes that the maker draws once and keeps in every version | To tell which app of yours this is a version of. An app's number is made in your installation, so no maker can know it |
| The publisher's name for itself, where there is a publisher | The question |
| **What it asks for**: every import that leads out of the app, by interface | The question. P31 adds hardware and ADR-128 the view |

**What it asks for has to be what its components import, exactly.** The check of the links holds one against the
other, in `Intake`, before publishing and at every start. A manifest that keeps something quiet is one whose app
doesn't start.

### What the question says

It follows [ADR-107](ADR-107-how-neuroncore-asks-you.md) and [ADR-133](ADR-133-names-that-look-alike.md). When a
package has arrived, the task says so, and the question opens when you press on it. Every word is from the bytes that
will be published:

- **The app's name, and the package's number**, which is the manifest's hash. `HandIn` printed the same one. If they
  differ, it isn't the package you handed in.
- **Whether it is new or a version of an app you have**, by mark and publisher, which version it follows, and whether
  the maker's number for it is lower than the one you have. If you have several that fit, you choose. If you have this
  very version already, it says so and asks nothing.
- **Who made it.** A publisher you know is one whose key signed a version that counts on this device. For any other it
  says that you have approved nothing by them before, and compares the name with those you know. The name is the
  publisher's own word. The key's number stands beside it.
- **If nobody signed it, that comes first**: nobody says who made this, and with your yes it counts as your own.
  Leaving the publisher out is the easiest thing for a forger to do.
- **If the version before had another publisher, or had one and this has none, that is a page of its own**, before the
  others. Anybody can copy a mark.
- **What it asks for that the version before did not**, and then all of it. An interface that this build doesn't know
  is shown as its number and as unknown.
- **What your yes hands it.** A new app gets nothing: what it may reach is decided when an object is made for it or
  its view is opened. A new version is another matter, and the question says so: **its code runs in the objects you
  have already made for the app, with everything they may reach.** An object keeps its own component, but the
  components fused to it are the new version's ([ADR-097](ADR-097-starting-an-app.md)). The question names those
  objects.
- That no security key was touched, until P36.

### What your yes does

1. The runtime checks the components, as above.
2. For a new app it creates the app's object, in the task you opened the door in.
3. It asks again what the version has to follow, by `WhatToFollow`. If that is no longer what the question said,
   because another device published meanwhile, nothing is published and the question is asked anew.
4. It writes the version. The broker holds it to what it holds every publication to: a home device you sit at, and no
   token.

**Two versions published apart** are shown side by side, with their numbers and what differs in what they ask for.
Choosing one publishes its content again as a version that follows both, with the same question. The bytes are in the
store, so no door is needed.

**P36's touch comes after step 2**, because the key signs the app's number, and a new app has none before
([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)). If the touch never comes, an app without a version is left.
It is shown nowhere and nothing can run from it. Desk 6 of the broker, which the plan set aside, is not needed until
then.

## Another program of your account

[Platform.md](../Platform.md#what-is-trusted) doesn't defend against one. This is what the door adds to what it can
do:

| It can | What comes of it |
|---|---|
| Connect while you have the door open, before `HandIn` does | `HandIn` finds no door. If a question appears, it has a number that `HandIn` didn't print |
| Take the door again and again | You can't bring in an app while that program runs. Nothing else is affected |
| Change the file before you hand it in, or replace `HandIn` | A number that agrees with the wrong package. A signature by a publisher you know still shows it. For an app that nobody signed, nothing does |
| Make a pipe of the same name first | The door doesn't open, and the screen says so. `HandIn` checks that the pipe belongs to your own account before it sends |
| Send without end, or nothing | At most 64 MiB is read, and the door closes after five minutes |

**Programs of other accounts, of other machines, and confined programs such as a browser's can't open the door.** The
pipe admits your account alone, refuses remote clients, and names no AppContainer, which Windows requires before a
confined one may open it. A process of low integrity can't write to it. Administrators can do as they like, as
everywhere.

**A runtime that was taken over** can open a door, and it can publish without asking you, as it could before: the
broker sees a home device's change and no press. Only P36's touch changes that. It can't send anything out by the
door, since `Intake` passes nothing on from the runtime. If a package has taken `Intake` over as well, the two
together are a way out that the broker doesn't see. That takes a fault in each, and a program of the attacker's in
your account, which could read the runtime's memory directly.

**A `Screen` that was taken over** can press the button and the yes, but it has no package unless a program outside
hands one in. P36's touch is for this too.

## What the platform contract gains

**A door:** one channel whose other end a program outside the installation can open by the installation's name, once.
The launcher makes it and hands it over when a process starts. On Windows it is a named pipe like every channel
([ADR-025](ADR-025-the-platform-contract.md)), with a name that follows from the installation in place of a random
one. A platform that can't say which account is at the other end has no door.

What passes through it is not our IPC. It is the size, the bytes in pieces, and one word back, so that there is as
little as possible to read wrongly.

## What has to be shown

- By pressing and typing, on two simulated installations: a package made by the tree's ncc is handed in, approved on
  one and runs on both. Refused, it leaves the store as it was, byte for byte.
- Nothing is started from a package before the yes: the launcher starts `Intake` and no instance.
- An `Intake` that lies in every way it can, about the signature, a build, a link and what is asked for, publishes
  nothing that the runtime's own check refuses.
- Packages that are damaged, cut off, too large, endless and silent each cost what is stated above.
- A version published on the other device while the question is open brings a new question.
- On real Windows: a process of low integrity, one in an AppContainer and one of another account are refused the door.
  A confined process can wait on a pipe that was made for it and that nobody has opened yet. **If that last one fails,
  the door has to be made otherwise, and this decision is looked at again.**

## Alternatives

- **A file dialog, or dropping a file on the window.** `Screen` would have to be able to open files, and it reads
  every key you type and every list an app draws.
- **A folder that NeuronCore watches.** Every program that can write a file could hand something in, at any time, and
  a process of ours would read a directory of Windows's.
- **The launcher reads the package.** It is the one process that isn't confined.
- **An instance reads it.** That needs no new program. But instances share an AppContainer because apps are trusted
  for now, and a package that nobody has approved is not.
- **The runtime reads everything.** One process fewer, and a fault in the verifier would be a fault beside the content
  keys.
- **Showing on the screen what `Intake` found**, without the four new fields. The question would then be as honest as
  a process that has just read a stranger's bytes.
- **Keeping packages in the store until you decide.** They would survive a power cut, and would need room, a limit, an
  end and a rule that keeps them from syncing.

## What it does not do

- **Nothing but an app comes in this way.** A component can hold constant data, so an app can bring a picture along.
  Your files are another decision, and the owner's.
- **How a publisher makes and keeps its key** is not said. A tool of ours packs components and a manifest into a
  package. It signs with a key that it is given.
- **A publisher that changes its key is another publisher** to the question.
- Withdrawing a version, and a floor below which none runs, are P38's.

## What this forecloses

- An app can't be handed to a device that nobody sits at, nor while you are away.
- A manifest from before this change can't be read.
