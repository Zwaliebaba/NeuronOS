# ADR-128 — The view of an app you publish

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-24
(package P37, second part).

## Context

A view was a program in the installation's record of programs, with a list of what it may reach
([ADR-107](ADR-107-how-neuroncore-asks-you.md)). Only the fixture tool writes that record. So an app that a person brought
in ([ADR-142](ADR-142-bringing-in-an-app.md)) could show nothing.

An app can't name the objects its view needs, since they are made later and differ from task to task. Its manifest does
say which interfaces each component asks for, and which component of the app each is linked with
([ADR-096](ADR-096-publishing-an-app.md)).

## Decision

### Which component is the view

**The view is the one component that asks for `NcView` and can be run** (it exports `NcProgram`). The manifest gets no
field for it: a field could contradict the shape, and the shape is what an instance is held to. Where two components are
like that, the app has no view, since nobody could say which is meant.

### Which version of the app is opened

**The one whose needs the page showed, and no other.** The page names it by the change that published it, and the runtime
starts no view where another version counts by then: it answers that the app is busy, and opening it again shows the newer
one.

**The page shows none that is not known to be by the maker of the app** ([ADR-142](ADR-142-bringing-in-an-app.md)). Any home
device can publish a version of any app, also one that was taken over, and nobody was asked whether such a version may run
here. Its view would draw and call as this device. So the app isn't opened while that version is the one that counts, and
the page says why. Going back to an earlier version by its maker opens it again.

**An unsigned app has no such protection.** Its maker is known by the mark in its manifest alone, and anybody can copy a mark.

### What it is handed

**All of it is worked out when the app is opened, from the manifest and from the active objects that the task owns.**
Nothing is written beforehand. The runtime and the screen use one function for it (`RuntimeServiceCore/ViewHanding`), so
what is shown is what is done.

- **An import that is linked** with a component of the same app leads to an object of that app, which runs that component
  and is called by that interface: the rule of [ADR-097](ADR-097-starting-an-app.md) for every import. Where the task has
  exactly one, it is taken. Where it has several, you choose. Only objects whose creation counts here are offered.
- **An import that is not linked** asks for another app's object. **It is never handed one unless you chose it**, also
  where only one fits. The page names the app that the object is of, and says whether the view could change things there or only read.
- **The nth watch** is on the object of the nth interface that it asks for.
- **A view that asks for what only an object has**, such as a counter, can't be opened, and the page says so. A view runs
  on no object.
- An object that a task's list names, but that was created for another task, is not offered. The broker refuses a call to
  one in any case ([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md)).

It calls as this device. On a node the runtime asks the broker for the token it holds for the object, and hands it over. A
home device hands over none: it has the right by itself, and a token could only narrow it.

What you chose is kept until NeuronCore stops, on this device alone.

### Making the object it needs

**Where the task has no object of the app's own that fits, the page offers to make one.** It is a counter that merges, or a
value that this device decides, by what its component asks for. A component that calls other objects itself can't be made
this way, because nobody would have handed them to it.

**The device that decides the task offers it**, since it is the one that can say where an object runs. An object that
merges may run on each of your home devices from then on. Those hold what is in it anyway. No node is among them: that stays
a decision with its own question.

**So the broker creates active objects for the runtime, which it refused before.** Such an object belongs to a task, is
bound to an app's object that is known here, and is of one of the two types above. NeuronCore's own objects, such as a task
or a workspace, can't be bound to an app. That the component is one the app published is judged whenever it is run.

## Consequences

- An app that was brought in opens from its task. `ScreenTests` does it by pressing on two installations, and a press in
  one view shows in the other.
- The record of programs holds no view, and its fourth kind of import is gone.

## What it does not do

- **A new version of the component leaves the object behind.** An object is bound to one build. A version of the app whose
  counting component differs doesn't fit the object that the old one had, and the page offers to make a new, empty one.
  Moving an object to a new build is not designed ([ADR-097](ADR-097-starting-an-app.md)).
- **A home device that you add later** doesn't run the objects made before. You let it, on the object's card.
- What you chose is asked again after a restart.
- An interface that a view asks for twice gets one object.

## Alternatives

| Alternative | Why not |
|---|---|
| A field in the manifest that names the view | Says what the shape says, and can contradict it |
| The app lists the objects it wants by type | An object's type says how it reconciles, not what it is for |
| Hand over another app's object where only one fits | An app that was just brought in would reach the work of another without a word |
| Make the object when the app comes in | An app without a view, or one brought in to look at, would leave objects behind |
| Any home device makes the object | It couldn't let it run anywhere, and the view would open to nothing |
