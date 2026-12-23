# ADR-107 — The workspace on the screen, and how NeuronCore asks you

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P37).

## Context

The workspace and what you decide about it exist as records ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md),
[ADR-087](ADR-087-the-workspace-as-merge-objects.md), [ADR-076](ADR-076-the-owners-door.md)), and nothing showed them. An
approval is the one place where a person's eyes are part of a check. An app that can draw something that passes for one
has got around everything else.

## Decision

### What marks a question of NeuronCore's

**`Screen` draws the mark itself, where no list reaches.** While there is a question:

- the band along the top of the window turns amber and says *NeuronCore asks you*;
- an edge of the same color closes around the whole window;
- everything under the question is shaded, and takes no press.

The band is always there and never an app's. An app is cut off at its frame, the workspace starts below the band, and the
question itself is held inside the edge. The band and the edge are drawn last. **So an app can draw the very list of a
question, and what it shows is inside a frame, under a band that says whose picture it is.** Amber is used for nothing
else in NeuronCore's own views.

The mark is not a secret picture that you choose and an app can't know. That is stronger against a program outside
NeuronCore that opens a window of its own, which this doesn't stop. It asks you to notice that something is missing,
and few people do.

### What the question says

**Every word comes from the bytes that get signed**, read back by the same reader every device uses, and none from whoever
asked. A record that this build can't say in full is not asked about. **A name of yours stands beside the thing's own
number, never in its place**: a name is a word that any device of yours can change.

What takes a press and no signature is worded from the request that is then sent.

### What counts as an answer

- `Screen` says whether **every word of the question is in the window, none is cut off or runs out of its place, and all
  of it has been there for 700 ms**. Before that, only *no* is taken.
- A question that doesn't fit has pages. **The yes is on the last.** Each page is a question of its own to `Screen`, so
  each has its 700 ms.
- **A yes is a press and its release on the same button of the same page**, or a key that was pressed anew. A key held
  down is none. The keys begin on the no.
- **A press that ended in *InputLost* does nothing** ([ADR-122](ADR-122-a-window-keys-and-the-pointer.md)).
- What was done at a picture from before the page, or from before the question was gone, goes nowhere.

### What takes a root key

| You ask for | It takes |
|---|---|
| End a suspension, remove a device, mark a task not sensitive, let a node work on a sensitive task | A signature by a root key ([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)) |
| Suspend a device, stop an object on a device, mark a task sensitive | A question and a press. They only take something away |
| Let a home device run an object, or a node one of a task that isn't sensitive | A press on the object |

**In the product nothing signs with a root key yet**, so the first row can't be done there and the view says so. P36 brings
the security key. `RuntimeServiceCore/RootKeySigner` is its place. The tests hand in the fixture's keys, which are in
software, and then the question says that a key in software stands in and that whoever runs the program could sign.

*Remove a device* always makes this device the heir ([ADR-077](ADR-077-who-decides-after-a-removal.md)).

### Who holds the workspace

**The runtime does, in `WorkspaceHost`, and `Views` draws it.** `Views` is a library that knows neither store nor broker.
It gets a plain description of what there is, and what the person wants comes out of it as a wish. So everything on the
screen is tested without a store. It guesses from above how wide a letter is, since the fonts are `Screen`'s. A test
holds the guess to the letters there are, and `Screen` checks the question itself.

- **The runtime reads the workspace as it reads an app's object**, with the broker's verdict on every change. Nothing that
  isn't admitted is shown as if it were.
- **It creates objects through a new call to the broker**, `CommitCreation`, which makes the change, signs and commits it.
  The broker creates nothing this device could not write: a merge object, or one this device decides. It creates no active
  object this way, since a binding comes with an app.
- **The first workspace is made at the first thing that has to be put in one**, and not at start. A device that has just
  been added would otherwise make a second before it has heard of the first.
- **There can still be two, made apart.** All are shown as one. What is new goes to one that every device picks alike: one
  made by a device that someone sits at and that is neither suspended nor removed, and among those the one with the lowest
  name. One that a node made is not read. The order of names alone is not enough, since who makes an object can try until
  its name is low.
- **A task that no workspace lists is shown too.** Making one can be cut off before it is listed.
- **Goals and names written apart are all shown, side by side**, until you choose. The choice is written to every
  workspace and every body that has the others.

### Where a state is shown

Each state of [Failure.md](../Failure.md#showing-it-to-you) is a mark on the card of its object, task or device, or on
your identity. A task says in the list how many it has. There is no page that lists them all.

| State | Shown on | Said today by |
|---|---|---|
| Not yet synced, with the device that lacks it | Object, task, workspace | The store's sync state |
| Not available offline | Object, task | The store, which lacks its creation or a part of it |
| Held for review | Object, task, workspace | The broker's verdict on each change |
| Suspended, removed | Device | The broker's log |
| Contested | Identity | The broker's log |
| Can't be opened on this device | Object, task | Reading it. The design's list doesn't have this one |
| Pending, with the host that owns the call | The object that kept the call | The runtime's records of kept calls, on the device that runs the object |
| Needs checking | The object the call was made for | The same, until the object that made it was told. After that nothing keeps it, so what is said later is up to that object. Tests hold how it is drawn, not that record on its way |
| Not confirmed; waiting for approval | Object, task | A test, until the effects journal is built (P28) |
| Ready offline; not ready offline | Object, task | A test, until pinning is built (P24) |
| Forked; wrong clock | Device | A test. The broker's answer about devices holds neither |
| The backup's age; what a restore is | Identity, workspace | A test, until backups are built |

What only a test says is drawn like the rest and never said wrongly: nothing in the tree claims it.

## What it leaves

- **The view of a device is of what that device has heard.** An approval that counts here can have been withdrawn
  elsewhere already. The view follows the broker, and shows nothing as decided because it was just asked for.
- **Another program of your account** can open a window that looks like this one. NeuronCore can't stop that on Windows.
- Lifting asks whether all of the work or none of it counts. Choosing up to where is not in the view.
- **An app's view can't be opened yet.** Its frame, its layer and what it can't reach are built and tested. The interface
  through which an app hands over its list is not, so a task names its apps and offers no way to open one.
- The state of your own screen, what is open and where, is not kept yet (`DeviceScreen` of ADR-087).

## Tests

`Tests/ViewsTests` shows each state on its thing and on no other, holds that a changed byte is a changed question, and
that nothing but the press above is a yes. `Tests/ScreenCoreTests` holds that no list reaches the mark, whatever it
draws. `Tests/SystemTests/ScreenTests.cpp` has two installations show the same workspace, a name given apart, and each
request of the table carried out by pressing.
