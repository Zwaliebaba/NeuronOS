# ADR-068 — What an active object and its caller are handed

**Status:** in force in the code. The runtime service serves these interfaces ([ADR-061](ADR-061-what-an-instance-is-provided.md)). The
owner asked on 2026-12-22 for the whole design to be built without stopping for each choice, so what
is settled here beyond the design was decided while building and can be challenged.

## Context

[ActiveObjects.md](../ActiveObjects.md#calls) says that an activation's state is the object, that
the runtime and not the component writes a kept intent, and that the outcome of a kept intent is
handed to the object as a call. The demonstrator's caller prints each change of an object's state.
None of this had a header, and an app reaches nothing but the interfaces it is handed
([Components.md](../Components.md#writing-an-interface)).

## Decision

**Five interfaces in `Apps/Nc`.** An operation's name and place are part of an interface's hash, so
each header is the definition.

| Interface | Link | Provided by | What it is |
|---|---|---|---|
| `NcCounter`: `Add`, `Read` | fused | the runtime, to an activation of a merge object | the object's counter |
| `NcValue`: `Read`, `Write` | fused | the runtime, to an activation of an object one device decides | the object's value, as bytes |
| `NcKeeper`: `Keep` | fused | the runtime, to any activation | keeps a write that could not be finished |
| `NcKept`: `Resolved` | fused | the component | told how a kept write ended |
| `NcWatch`: `Next` | splittable | the runtime, to a caller, one object to a handle | waits for the object's state to change |

- **None of them names the object or says where it is.** The handle does (AGENTS.md R19).
- **`NcKeeperKeep` names no call.** It keeps the last write across a splittable link that the
  activation made and that ended *unreachable*, *timed out*, *busy* or *not committed*. Any other
  outcome is the receiver's word on the intent. A provided interface takes handles of
  one stated interface only, so it can't be handed the handle of whichever interface the app called.
  An app keeps a write straight after it failed, before it makes another.
- **The app gives each kept write a number of its own**, which `NcKeptResolved` is handed back. An
  object that owes two writes can then tell which one ended.
- **A kept write lives or dies with the call that kept it.** A call that then answers anything but
  *done* drops it with its other changes.
- **A write that timed out may be kept too.** It has its intent already, and the runtime sends it
  under that one, so it still happens at most once. The design speaks of an intent that was never
  sent; this adds the one whose outcome is unknown.
- **The time for each attempt is the app's to state** (AGENTS.md R20), since the call it came from
  is over by then.
- **`NcWatchNext` waits by having a deadline.** An app has no clock and nothing to sleep with. *Timed
  out* from it means that nothing changed, and a read leaves nothing to resolve
  ([ADR-046](ADR-046-splittable-links-in-the-runtime.md)).
- **That the work is owed is a result of the app's own operation.** An `NcResult` has no detail for
  it, and an answer between services says it beside the result
  ([ADR-111](ADR-111-the-calls-between-the-services.md)), where a component's caller does not see it.

## What this forecloses

- A component that keeps two failed writes after making both. It keeps each as it fails.
- Keeping a write on behalf of a component that does not ask.

## What is left open

- **How the runtime learns which object an `NcWatch` handle and a splittable import lead to** is in
  the record of started programs ([ADR-111](ADR-111-the-calls-between-the-services.md)) and, for an
  app, in [ADR-097](ADR-097-starting-an-app.md).
- **`isNotYetSynced` had no source at first.** It is now the object store's word on which other hosts
  lack an object's changes ([ADR-111](ADR-111-the-calls-between-the-services.md)), and the
  demonstrator's third step shows it.
- **The other merge types** have no interface here. The first stage has the counter.
- **A kept write's results** are not handed to `NcKeptResolved`: a shared interface can't carry each
  interface's own.
