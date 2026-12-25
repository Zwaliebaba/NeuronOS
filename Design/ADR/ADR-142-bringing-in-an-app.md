# ADR-142 — Bringing in an app

**Status:** the owner decided on 2026-12-24 that an app may come in at all, and that it comes in one at a time, each
time you press a button (D16 in the [build plan](../BuildPlan.md)). The rest is not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for (package P57).
Everything here is built. How the question and the button look on the screen is in
[ADR-107](ADR-107-how-neuroncore-asks-you.md). What is said here of Windows was read in Microsoft's documentation and in our port, and
[below](#what-has-to-be-shown) is what was tried there. An attack review of the first draft changed much of it, which
is at the end, and so did building it.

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
nothing else, one for each press.

### A process of its own reads it

**`Intake` is a confined program that the launcher starts when you open the door, and that ends with it.** It has two
channels, the door and the runtime, and is granted nothing: no key, no socket, no store, no window. It has an
AppContainer of its own.

1. The runtime asks the launcher for it, with a request of the fixed shape that starts an instance. The launcher makes
   the door and hands `Intake` its end unread. One `Intake` runs at a time.
2. `Intake` reads the size first and refuses what is too large before it takes any more.
3. When it has the whole package it reads all of it: the manifest, the publisher's signature and each component. It
   holds each component against what the manifest says of it. The links are in the manifest, so the runtime judges them
   itself. Nothing in `Intake` calls the interpreter.
4. If all of it holds, it passes the package on to the runtime. It answers `HandIn` with one of a fixed list of words,
   which say what `Intake` found and nothing of the runtime.

**A new process for each package**, so one that takes `Intake` over has nothing to wait for: the next package gets
another.

### The runtime takes no component apart, before your yes or after

**A component that breaks the reader of components takes over `Intake`, which then says that all is well.** If the
runtime read the same component after your yes, the same fault would open it too, beside the content keys. Today it
does so at every start ([ADR-097](ADR-097-starting-an-app.md)). That was bearable while every component was made by
us.

**So the manifest says what the runtime needs to know of each build, its shape**: the interfaces in their order, their
kinds and operations, and the memory it takes. From then on:

- **The runtime goes by the manifest and by hashes alone.** It holds a build against its hash, checks the links
  between the shapes, and hands out what the shapes ask for. A component is to it bytes that it passes on.
- **The instance holds each component that it is given against its shape**, beside verifying it as it does already,
  and starts nothing where they differ. An instance is confined, and the runtime takes it for taken over anyway. So a
  component that breaks the reader has got what an instance has, and no more than you approved.
- **What a shape says of an interface that NeuronCore provides has to be what NeuronCore knows of it**, and the two
  ends of a link have to say the same. Otherwise a manifest could call a write a read.
- **The runtime checks the publisher's signature itself**, before the question, with at most four keys. The manifest
  and the signature are the only records of a stranger's that it reads. They are bounded and fuzzed, and it reads the
  same ones at every start.
- **Nobody's code runs before its own instance has held its component against its shape, and each side of a call
  judges by its own shape.** An interface's hash covers the kind of its link and of every operation, so two true
  shapes that name the same hash can't differ, also where they come from two apps. Where one of them lies, its app
  never starts. A caller that was broken into and calls a write a read brings no intent, and the runtime that serves
  it refuses that, as it does today.

**After your yes and before it writes, the runtime has a new instance hold each build against its shape and end.**
Starting an instance verifies its component and lays out its memory. Only a call into it runs anything, and none is
made. So a shape that `Intake` was made to lie about publishes nothing. Each build gets an instance of its own, so that
none can answer for another. A build for a version of P-code that this device doesn't have can't be held against
anything here: it is published on the word of the manifest, and the instance that is one day given it is the first to
look.

**What is left:** a component that breaks the instance's reader as well gets past, and it gets past at every start
too. It then has what an instance has. If a version is published and doesn't start all the same, the app stands still
on every device. The screen says why, and offers to publish the version before it again.

This changes ADR-097 for every app: a start reads the components that run and no longer all of them.

### Each running instance has a container of its own

**Instances of one installation share one AppContainer today, because apps are trusted for now**
([ADR-025](ADR-025-the-platform-contract.md)). An app of a stranger's ends that. The section above even sends a
component that may break its reader into an instance. In a shared container it could reach the named objects of an
honest instance beside it.

**The launcher has 256 places for instances, as many as may run at once, and each place is an AppContainer.** An
instance gets the lowest place that is free, so no two that run share one, whether of one app or two. The launcher
goes on knowing nothing of apps, and its request keeps its shape.

- A profile is made the first time that a place is used and kept, so a start costs no write to the registry after
  that. Few places are ever used where few instances run at once.
- A place is given again only after its process and its job have ended. Named objects end with the last process that
  holds them, and the port already closes the profile's folder to the program at each start. **The profile's key in
  the registry was open to the program that asked for it by its path**, to read and to write. The test that was
  written for this decision found that on the CI runner, and the port closes the key too since then
  ([ADR-025](ADR-025-the-platform-contract.md)). Without that, `Intake`, which uses one container for one stranger
  after another, would have had a place to leave something.
- **What Windows itself leaves open is left**: keys of the whole machine that every AppContainer may write to
  ([ADR-025](ADR-025-the-platform-contract.md)). Two broken processes of ours can pass each other something there, at
  once or one after the other. A broken one can also leave content there for a program of the PC that works with it and
  sends it on, past the gate, and it stays there in the clear. An honest process never reads it.
- The instance's executable has to admit each container. One entry on the file for each place would fill the list, which
  ends at some 1,300, after five installations with every place used. So a process in a place holds one capability of our
  own, named after its program, and the program's executable admits that. It is one entry for all places of all
  installations, and it opens nothing else.
- **The port knows places, and not what they are for**: a start may say one of 256, and is refused while another process
  of that program is in it. The launcher picks it. A program that is started without one has its one container, as before.

**What an instance that was broken into can then do**: compute, and use its one channel, on which the runtime takes it
for taken over. **Two that were both broken into may still find each other**, because whoever makes a named object
says who may open it. They can also signal by how busy they keep the machine. An honest instance is out of their
reach. An app that wasn't broken into has no name for anything.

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

A question can be asked only about what can be read before a component is. So the manifest gets these, in place, as
long as nothing real is stored:

| Field | For |
|---|---|
| The app's name, at most 128 bytes without control characters | The question. It has none today |
| **Its mark**: 32 random bytes that the maker draws once and keeps in every version | To tell, with the publisher's key, which app of yours this is a version of. An app's number is made in your installation, so no maker can know it |
| The publisher's name for itself, by the same rule, where there is a publisher | The question |
| **The shape of each build** | The runtime, and what the app asks for: every import that leads out of the app. P31 adds hardware and ADR-128 the view |

**What an app asks for is worked out from the shapes and never stated beside them**, so the two can't differ. An app
that asks for more than 32 different interfaces is refused, because the page that matters would be lost among the
others. A shape has at most 256 interfaces, and 256 operations in each.

### Which app it is a version of

**A package is a version of an app you have only if it has the same mark and is signed by the same publisher.**
Anybody can copy a mark, and a yes to a version gives its code what the app's objects may reach.

- **The same mark by another publisher, or by nobody where there was one, comes in as a new app**, which gets nothing.
  The question's first page says that it bears the mark of an app you have and is not by its maker.
- **An app that nobody signed is offered as new.** If you have unsigned apps with its mark you can pick the one that
  it is a version of. It is never picked for you.
- **A signed app that you have twice**, because it came in at two devices that didn't know of each other, is taken for
  the first of them that doesn't have this version as its newest, and you can pick the other. So bring the package in
  once more for the second one. Of unsigned apps with the same mark, one
  that has the version already ends it for all.
- **Whose an app is follows from its first version**, the one that every later one follows. Where versions were
  published apart from the start and there is no such one, they all have to be by the same hand and with the same mark.
  Otherwise nothing becomes a version of that app any more.
- **An app that can't be read here now is counted**, and the question says that this may be a version of it. One with
  a version that this device can't judge yet counts as unread only where a version that counts comes after it, or none
  counts at all. A device that was taken over can write one that nobody can ever judge, and that must not keep the
  maker's next version out.
- **A publisher with a new key is another publisher**, until the old key can sign for the new one. That is not built.

The function that publishes holds to this, and not only the question.

### What the question says

It follows [ADR-107](ADR-107-how-neuroncore-asks-you.md) and [ADR-133](ADR-133-names-that-look-alike.md). When a
package has arrived, the task says so, and the question opens when you press on it. Every word is from the bytes that
will be published:

- **The app's name, and the package's number**, which is the manifest's hash, written as every number in a question.
  `HandIn` printed the same one. Few will compare them, so nothing rests on it.
- **Whether it is new or a version of an app you have**, which version it follows, and whether the maker's number for
  it is lower than the one you have. If a package brings the newest version that you have already, the screen says so
  and asks nothing, unless you have the app twice and the other one lacks it.
- **Who made it.** A publisher you know is one whose key signed a version that counts on this device. For any other it
  says that you have approved nothing by them before, and compares the name with those you know. The name is the
  publisher's own word. The key's number stands beside it.
- **If nobody signed it, that comes first**: nobody says who made this, and with your yes it counts as your own.
  Leaving the publisher out is the easiest thing for a forger to do.
- **What it asks for that the version before did not**, and then all of it. An import that leads to another app is
  said to need an object that you choose later.
- **What your yes hands it.** A new app gets nothing: what it may reach is decided when an object is made for it or
  its view is opened. A new version is another matter, and the question says so: **its code runs in the objects you
  have already made for the app, with everything they may reach.** An object keeps its own component, but the
  components fused to it are the new version's ([ADR-097](ADR-097-starting-an-app.md)). That holds on every device
  that runs them, and for objects made later. The question names those that this device knows of, first the ones in
  sensitive tasks and the ones that a node may run.
- That no security key was touched, until P36.

**Not everything is asked about.** An import that NeuronCore has to provide and that this build doesn't know refuses
the package, as *made for a later version*. ADR-107 asks about nothing that it can't say in full. A package that
`Intake` passed and that the runtime refuses is a fault of ours or an attack, and the screen says so.

### What your yes does

1. The runtime has an instance hold each build against its shape, as above. Then it works out anew what the version
   has to follow, by `WhatToFollow`, and which objects its code will run in. If either is no longer what the question
   said, nothing is published and the question is asked again.
2. For a new app it creates the app's object, in the task you opened the door in.
3. It writes the version. The broker holds it to what it holds every publication to: a home device you sit at, and no
   token.

**Two versions published apart** are shown side by side, the publisher first, then their numbers and what differs in
what they ask for. Choosing one publishes its content again as a version that follows both, with the same question.
**Only one by the app's own publisher is offered**: the other may be from a device that was stolen. The bytes are in
the store, so no door is needed. Publishing the version before again works in the same way.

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
| Change the file before you hand it in, or replace `HandIn` | A number that agrees with the wrong package. It can become a version of a signed app only with the publisher's signature. For an app that nobody signed, nothing shows it |
| Make a pipe of the same name first | The door doesn't open, and the screen says so. `HandIn` checks that the pipe belongs to your own account before it sends |
| Send without end, or nothing | At most 64 MiB is read, and the door closes after five minutes |

**What the pipe has to be, on Windows:**

- It admits your account alone, with the single rights to read and write and not the one to make another instance. It
  refuses remote clients and names no AppContainer, which Windows requires before a confined program may open it.
- **Its label is medium, in so many words, and bars programs of low integrity from reading as well as writing.**
  Windows bars only writing by default, and one that opens the pipe to read has used up the one connection. An
  installation that was started as administrator would otherwise make a pipe that `HandIn` can't open.
- It is the first and only instance of its name, and your account is named as its owner, also where the installation
  was started as administrator.
- **`HandIn` lets nobody act in its name**: it opens the pipe with `SECURITY_SQOS_PRESENT` and `SECURITY_ANONYMOUS`.
  By default a pipe's server may act as whoever opened it, and here the server is the process that reads a stranger's
  bytes.
- `HandIn` sends only if the pipe is your account's and its label isn't low.

Another session of your account can reach it. Administrators can do as they like, as everywhere.

**A runtime that was taken over** can open a door, and it can publish without asking you, as it could before: the
broker sees a home device's change and no press. Only P36's touch changes that. **It has a slow way out by the door**:
any program of your account sees whether the pipe is there. The launcher therefore leaves at least ten seconds between
the end of one `Intake` and the next, which makes it a few bits a minute. It doesn't keep the door shut: a door can be
open for most of the time, about five minutes with ten seconds between. With `Intake` taken over as well the way out is
a fast one. Either takes a program of the attacker's in your account, which could read the runtime's memory directly.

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
- An `Intake` that lies in every way it can, about the signature, a build's hash, a link or a shape: nothing is
  published. With an instance that lies about the shape as well, nothing is reached that an instance can't reach.
- Two apps, one of which calls a write a read: the runtime that serves the call refuses it.
- The runtime's program contains no reader of components, which the build can check.
- On real Windows, two processes in one place, one after the other: the first tries to leave something in every spot,
  the registry by its path included, and the second finds nothing. The same for `Intake`.
- On real Windows, two instances at once that help each other: the first makes an event, a section and a pipe that are
  open to the other, and the second opens them by their full names. What works is written down here as a limit.
- A mark that was copied, with another publisher and with none, never becomes a version of the app.
- Packages that are damaged, cut off, too large, endless and silent each cost what is stated above.
- A version published on the other device while the question is open brings a new question, and so does a new object.
- **On real Windows, before anything else is built**: the pipe does what this decision takes for granted. `DoorTests`
  holds it, in CI on x64 and on ARM64 since 2026-12-24:
  - A confined process waits on a pipe that was made for it and that nobody has opened yet, and reads what is sent.
  - It can't read a file as the client that opened it. Windows lets it take the client's place, and then refuses the
    file with "bad impersonation level". **It answered the same to a client that opened the pipe without the flags**,
    most likely because the server doesn't hold the privilege to impersonate. So the flags of `HandIn` are a second
    wall there, and the only one if a server ever held that privilege.
  - A process of low integrity, for reading alone too, and one in another AppContainer are refused. Of other accounts
    only the anonymous one was tried, because a test can't sign in as somebody.
  - An attempt that was refused doesn't use up the one connection, and nobody else can make a second instance.

## Alternatives

- **A file dialog, or dropping a file on the window.** `Screen` would have to be able to open files, and it reads
  every key you type and every list an app draws.
- **A folder that NeuronCore watches.** Every program that can write a file could hand something in, at any time, and
  a process of ours would read a directory of Windows's.
- **The launcher reads the package.** It is the one process that isn't confined.
- **An instance reads it.** An instance has one channel and holds the interpreter. A program that has neither the
  second nor a way to be told to run is easier to hold to *nothing runs before your yes*.
- **One container for each app**, in place of one for each running instance. The launcher would have to be told which
  app it starts, the profiles would grow with every app you ever had, and one app in two tasks would share.
- **The runtime reads everything.** One process fewer, and a fault in the verifier would be a fault beside the content
  keys.
- **Showing on the screen what `Intake` found**, without the new fields. The question would then be as honest as a
  process that has just read a stranger's bytes.
- **The runtime checks the components itself after the yes.** That was the first draft. It stops a component that
  breaks a rule and helps against none that breaks the reader.
- **Keeping packages in the store until you decide.** They would survive a power cut, and would need room, a limit, an
  end and a rule that keeps them from syncing.

## What it does not do

- **Your yes is still a matter of trust.** A stranger's app is kept from what it wasn't handed. It isn't kept from
  using up the processor, and what it is handed it may misuse. Ceilings on what an app uses come later
  ([Execution.md](../Execution.md#instances)).
- **Nothing but an app comes in this way.** A component can hold constant data, so an app can bring a picture along.
  Your files are another decision, and the owner's.
- **How a publisher makes and keeps its key** is not said. A tool of ours packs components and a manifest into a
  package. It signs with a key that it is given.
- Withdrawing a version, and a floor below which none runs, are P38's.

## What this forecloses

- An app can't be handed to a device that nobody sits at, nor while you are away.
- A manifest from before this change can't be read.

## What the review changed

The findings are in `/review/p57-findings.md` in the project's files, 2026-12-24. The first draft had the runtime
check components after the yes, let a yes make a stranger's package a version of your app, and said nothing of whom a
pipe's server may act as. It showed unknown interfaces as numbers, named the objects once, and relied on Windows's
default label. What was kept against the review: your account is admitted and not only your session, because a program
started as administrator has another.

The second look, at the next draft, passed the design. From it came the check by an instance before publishing, the
order in which shapes are believed, and the limits of a container for each instance. Neither look ran anything on
Windows.
