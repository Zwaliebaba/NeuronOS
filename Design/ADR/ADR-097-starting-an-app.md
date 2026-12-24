# ADR-097 — Starting an app: its links and its instances

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

## Context

[Components.md](../Components.md#components-and-links) has two kinds of link. Components joined by a
*fused* link share an instance, and a *splittable* link is a call to an active object that may be on
another machine. The links are in the app's manifest, and starting an app checks every one. Until now
the runtime started one component to an instance and gave each import across a splittable link the
next capability the object happened to hold ([ADR-061](ADR-061-what-an-instance-is-provided.md)).

## Decision

**A link joins one import of one component to the component that exports it.** It is the importer, the
hash of the interface, the exporter and the kind. An import has at most one link.

**All links of the app are checked before any component of it starts**, and not only those of the
component that is called. So an app that is put together wrongly never half works. That a link holds
means that:

- the importer imports the interface and the exporter exports it, by the hash of its description;
- both declare the kind the link gives;
- every import across a fused link has a link, or is an interface NeuronCore stands behind;
- whatever is said of one interface, its kind and that of each operation, is said the same everywhere in
  the app, and is what NeuronCore knows of it where it stands behind it.

**All of this is read in the manifest, and the runtime takes no component apart**
([ADR-142](ADR-142-bringing-in-an-app.md), changed on 2026-12-24). Until then it read and verified every component of the app
at every start, beside the content keys. Now it reads those that run, holds each against its hash, and
passes it on with what the manifest says of it. **The instance verifies each component and holds it against
that**, before any memory is laid out, and starts nothing where the two differ. The publisher's side
checks the links too (`RuntimeServiceCore::CheckLinks`), so a mistake shows there.

**An import across a splittable link may have no link. It then leads out of the app**, to an object
the app was handed. That is how an app uses something that is not its own.

**Components joined by fused links run in one instance.** It holds the component that is called and
all that fused links lead to from it, at most 16. The called one is first and the others follow in the
manifest's order. Each keeps a memory of its own, and the instance's ceiling is the sum of them. What
the runtime stands behind is handed to each member for itself, all of it for the one object the
activation is of. So two members that count add to the same counter, and they commit in one step.

**A splittable import is bound to an object that fits its link.** The runtime goes through the
capabilities the object was delegated in the broker's order, past its own, and takes the first it may
invoke that also leads where it should:

- **with a link**, to an active object of the same app, bound to the component the link names and to
  the interface;
- **without one**, to any active object bound to that interface.

What an object is bound to is in its creation, which nobody can change. A second member that imports
the same interface gets the next capability that fits. This replaces the rule of ADR-061, by which an
import took the next capability whatever it led to.

**A program that an installation starts** is handed what its record names, in the order of the
imports of its instance's members. Each is held to the same test, so a record can't hand it an object
that its link does not lead to.

| What the caller is told | When |
|---|---|
| *Rejected*, `LinkMismatch` | A link does not hold, a linked import leads to no object that fits, or a component is not what the manifest says of it |
| *Rejected*, `WrongInterface` | An import without a link leads to nothing that fits |
| *Rejected*, `TooLarge` | More than 16 components are fused to the one that is called |
| *Not committed*, `Faulted` | A component does not verify |

None of these runs anything of the app, and nothing is written or sent. What only the instance can tell is
found once its process has started and before it is entered.

## What it does not do

- **The runtime does not make the active objects an app needs.** Whoever installs it creates them and
  hands out the capabilities. In the tests that is the fixture tool.
- **An object bound to a build that the manifest no longer lists fits no link.** Whoever publishes the
  next version lists every build that an object is still bound to, or publishes no link to it.
- **A fused group is not cut in two to be placed.** That is what makes it fused.
- **A component that is not in the instance is not looked at**, so an app of which one component doesn't verify
  runs until that one is called. All of its builds were verified when it was brought in (ADR-142).

## How it is tested

`RuntimeServiceCoreTests` publishes apps with a link to the wrong component, for an import that is
not there, of the other kind, and with a fused import that nothing stands behind; an object that
exports the right interface and is not of the app; and a pair whose second member holds the counter
and the way to the ledger. `SystemTests` compiles such a pair with ncc and runs it between two
installations with the real services: the caller gets its answer, and the ledger posts once. With one
link changed, nothing of the app starts on either.

## Alternatives

- **Checking only the links of the component that is called.** Cheaper, and an app would fail at the
  one call that reaches the bad link, perhaps much later.
- **Putting the target object in the link.** The manifest would then be of one installation, and the
  publisher can't know the objects.

## What this forecloses

- Two imports of one component that need two different objects behind the same interface can't say
  which is which. One component lists an interface once, so this needs two components.
