# ADR-096 — Publishing an app

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged. The owner chose on 2026-12-22 that only a home device you sit at may
publish or countersign.

## Context

[Execution.md](../Execution.md#components) says an app comes with a manifest that its publisher
signs, that you are the only publisher accepted, and that somebody else's app runs once you
countersign it. It leaves open what the manifest looks like, what your signature is a signature on,
where the two are kept, and which one counts when there are several. Until now an object was bound to
a component by hash, and any component the store held would run.

## Decision

**An app is an object, and to publish it is to write a version of it.** Its object type is 4, it
merges, it belongs to a task, and it is bound to no component. So an app is stored, synced, hosted on
a node and decided on by the same rules as everything else, and nothing new decides who may hold it.

**Your signature is the one on the change.** A version counts when the broker admits its change
([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)). There is no second signature by you to
make, to check or to get out of step with the log.

**The runtime follows that signature to every byte.** The store is one process among others, and may be
taken over. So the runtime holds the app's creation against the app's name, each change against the app
it writes, the version's manifest against the hash in the change, each chunk against its address, and
each component against its hash in the app's manifest. The creation of the object that is called is
held against the object's name too, since that is what says which app and which component.

**Only a home device you sit at may publish** *(owner's decision, 2026-12-22)*. The broker refuses a write to an app that is not by a
device your log added as a home device and as interactive, and refuses every write to one that cites
a token. This only takes away: it is on top of all that a change is held to already. A node runs what
it is given, so a node that could write an app could choose what your other devices run. A server in
your home that nobody sits at is refused for the same reason. A certificate that was signed above the
device's cut is held, as for any object. The rule goes by how the log added the device and by nothing
else, and it is applied first. So devices that hold the same log refuse the same versions, and a long
chain of refused ones is cheap to refuse.

**What runs is the newest version that stands in one line with every other.** For each two versions
that count, one has to follow the other, perhaps through versions that count for nothing. Two that
were published apart, on two devices, say nothing about which you meant: neither runs until you
publish one that follows both, and what both of them follow goes on running. The rule goes by what
follows what, never by the order of arrival, the time or the manifest's number, so every device
chooses the same one.

- **A newest version that can't be read stops the app.** Going back to the one before without a word
  would hide it.
- **A newest version that lacks the component is passed over.** An object is bound to its component
  for good ([ActiveObjects.md](../ActiveObjects.md#what-an-active-object-is)), so it goes on with the
  last version that has it.
- **A version that is refused or held changes nothing**, wherever it stands. One that can't be judged
  yet makes the app *not available offline*, but only where no other version may run.

**A new version follows your versions, and never the store's heads.** It follows every admitted version
that no other admitted one follows, by name, or the app's creation where there is none
(`RuntimeServiceCore::WhatToFollow`). A device that hosts the app can forge any number of heads, and a
change names at most 256 of them. Whoever took those could miss the version before, and then neither
the old one nor the new one would run. Every tool that publishes has to use that function.

**The manifest** (hash kind 23, at most 256 KiB) says the app's name and its mark, the publisher's key group and
what it calls itself where it is somebody else, the publisher's number for the version, the components, each
with a build for each version of P-code, and the links ([ADR-097](ADR-097-starting-an-app.md)). There are at
most 64 components, 4 builds of each and 1024 links. The number is for people to read. Nothing is decided by it.
The names and the mark are what [ADR-142](ADR-142-bringing-in-an-app.md) asks for, and are in the first version
of the format since 2026-12-24.

**Each component says what it imports and exports**, in the order in which it lists them: for each interface its
role, its hash, the kind of its link and the kind of each operation. There are at most 256 interfaces, and 256
operations in each. It is said once for all builds, so an app asks for the same on every machine. The runtime goes by
this and reads no component, and the instance refuses a component that is not what is said here (ADR-097).

**Each build says what a machine must have to run it**: kinds of hardware (1 GPU, at most 16, in order), and the
memory and the frame slots of an instance. So whoever chooses a machine reads the manifest and no component. The
last two are in the component too, and its instance does not start where they differ. The hardware is in the manifest alone, because no component can use any
yet, so nothing can be held against it. Added on 2026-12-24 with P31 in the first version of the format,
since no app was published to anybody; not yet reviewed by the owner.

**The version's content is the publication and the builds.** The first chunk is the publication: the
manifest, the publisher's keys and signature where there is one, and the size of each build. The
builds follow in the manifest's order, in pieces of 1 MiB, each build at most 15 MiB. A device that has
the version and the key it is sealed under ([ADR-073](ADR-073-what-the-runtime-service-seals.md)) has
everything it needs to start the app, and a component needs no place in the store of its own.

**To countersign is to publish somebody else's app.** The manifest names the publisher, and the
publication holds the publisher's signature over the manifest's hash, by every key of the group. Your
own signature is again the one on the change. Both are checked before every start, and the one who
makes the publication checks the publisher's first (`RuntimeServiceCore::ComposePublication`), so
that nobody countersigns what was never signed.

**An object names its app.** The binding in a creation is the app, the component and the interface,
and a program that an installation starts names its app as well. The component alone would not do: two
apps may use the same one, with other links.

**Nothing is remembered between two starts.** Each activation reads the app and asks the broker again,
so a version that stops counting stops the next activation and needs no message to say so.

| What the caller is told | When |
|---|---|
| *Rejected*, `NotPublished` | No version counts, none holds the component, or the one that counts is not what it says it is |
| *Not available offline* | The app, or a piece of it, is not on this device, or its signer can't be judged yet |
| *Unsupported version* | It was made for a later build, or holds no build for this version of P-code |
| *Busy* | The broker or the store did not answer |

None of these starts a component, and nothing is written or sent.

## What it does not do

- **A device that is cut off goes on with the version it has.** So does a node that was taken over
  and hides the newer one. Your signature shows that you published what it runs, and not that it is
  the newest. Your own devices don't take a node's word for the order: a version it leaves out reaches
  them from another device, and an old one sent again is the same change as before. Withdrawing a
  version, with a floor below which none runs, is package P38.
- **An app with more than 4096 versions is refused**, those that count for nothing among them. A node
  that hosts the app could fill it up with changes that are refused. So could it with any object that
  merges, and the answer is to suspend the node.
- **There was no tool that publishes** into an installation that runs. Since [ADR-142](ADR-142-bringing-in-an-app.md) an
  app comes in by a door that a person opens, and is published after a yes; the button and the question are not on the
  screen yet. The fixture tool publishes the demonstrator.
- **A stolen device at which you sat can publish until it is suspended.** It can also stop an app, with
  a version that follows only the creation: nothing stands in one line with it until the device is
  suspended with a cut below that version, or until you publish one that follows both.
- **Reading the app again for each activation costs a read of the components that run.** Nothing has
  been measured. What may be kept is the bytes of a component, by their hash, and never the judgment.

## How it is tested

`EncodingTests` holds both records to one spelling, and `EncodingFuzz` reads them. `BrokerCoreTests`
publishes as each kind of device, with a token, above a cut and without the certificate at hand, and shows that a node that hosts an
app can read it and not write it. `RuntimeServiceCoreTests` gives the runtime versions that are
refused, held, not yet judged, published apart, unreadable, incomplete and from a later build, builds
that are not the ones named, a store that hands over parts of another version, more forged versions than a
change can follow, and a publisher's signature that is missing, somebody else's, or over
another manifest. `SystemTests` starts two installations whose app only the node signed: nothing of
it runs on either.

## Alternatives

- **An object that one device decides.** Whoever forges changes to it can then leave no doubt about
  the newest, but only that one device can publish, and hosting such an object means answering for it.
  That would have needed an exception for nodes, and an exception to hosting is one to a check that
  everything rests on.
- **A signature by you inside the publication**, over the manifest. It would have to be checked
  against the log, the certificates and the cuts all over again, by something that is not the broker.
- **The highest number wins.** Two devices that publish apart both write the same next number, and
  whoever forges one writes the highest.
- **Each component an item of its own in the store**, named by its hash. That is what was there. A
  device would then have to know what to ask for before it can read the manifest, and the store
  would tell a node the hash of a component in the open.

## What this forecloses

- A component can't be run that is in no app. A test tool has to publish one too.
- An object can't move to another app or another component. That is *Upgrades* in
  [ActiveObjects.md](../ActiveObjects.md#deferred).
