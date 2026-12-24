# ADR-118 — What a node is sent by sync

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.

## Context

A node is cleared only for what is placed on it ([ActiveObjects.md](../ActiveObjects.md#nodes)), and the identity
broker's egress check lets a sync message to a node leave only if the node hosts every object the message names
([Execution.md](../Execution.md#egress)). [ADR-062](ADR-062-what-object-stores-say-to-each-other.md) had every store
take everything. So the first answer to a node that carried an item of another object was refused, the round ended,
and the node got nothing more from that device's chain, the objects it hosts included. The demonstrator's edge is a
node.

A signing chain is one line through all of a device's changes, whatever objects they are of. A node can't be sent
part of a chain, and it can't check a change without the links before it.

## Decision

### Two stores limit everything to what they share

**The identity broker says what two devices share, and the object store goes by it.** Between two home devices that
is everything. Otherwise it is a list of objects, each with how far it is shared with the other device:

| | The other device | Counted by both |
|---|---|---|
| **Content** | may be sent its changes and what they lead to | every change |
| **Withheld** | was given it once and is not now: what it holds is taken from it, and nothing is sent to it | every change |
| **Described** | may be sent its creation and nothing else | its creation |

- **A node gets every link, and only the items it may have.** A link holds hashes and no content. In a stretch, a
  change that may not be sent is marked as not given, and the node keeps the link alone. The node is told that the
  link is a change, since the kind is in the link: what that shows it is in
  [ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md). Its changes, manifests,
  chunks and components are not given, also when the node asks for them by name.
- **The two count only what they share.** The digest a store states of a chain
  ([ADR-062](ADR-062-what-object-stores-say-to-each-other.md#what-a-store-states-of-a-chain)) folds in the changes in
  the third column, and no key events. So a node that holds all it may have states what the home device states, is
  offered nothing more, and counts as holding those changes. Without this the two would differ for ever.
- **An object that is placed on a node later arrives with its earlier changes.** Its changes begin to count at the
  home device and not yet at the node. The two stop agreeing above the first of them, the stretch is sent again with
  those changes marked as changes, and the node fetches them behind the links it already has.
- **What a node wrote before its hosting ended still comes home.** *Withheld* keeps the object among what the two
  count, so the home device is offered the node's last changes and takes them. Nothing of the object goes to the node
  any more. The two then differ above the home device's next change to it for as long as the node keeps the object,
  which costs a pass over the links in each round.
- **Described** is for the creations a node's broker has to read: of the task of an object it hosts, which says
  which device decides, and of the target of a handle. A creation holds a mode, a type, a task and a binding, and no
  content. The component a creation names is not sent.

### The broker says it, each round and with each message

*Serve sync* carries the scope for the device that asks, and the store asks for it with *read the sync scope* once
in each round, after that round's credentials and before it states anything
([ADR-111](ADR-111-the-calls-between-the-services.md)). **A scope is kept for nothing but the statement it came
with**: a hosting decision can end at any time. A scope that nobody filled in names no object, so a fault there gives
nothing away. If the broker does not answer, the round ends before anything is stated.

**The scope replaces no check.** The store names beside each answer the objects it carries content of, and those it
carries the creation of, and the broker's egress check goes by those names as before. A store that was taken over can
ignore the scope, and is stopped there or not at all
([ADR-111](ADR-111-the-calls-between-the-services.md#what-is-worth-a-second-look)).

### When the two brokers disagree

Each broker works the scope out from its own credentials, log and clock, so the two can differ for a while.
**Digests that were counted over different objects differ, and then nothing counts as held and the stretch is offered
again.** Equal digests mean the same items at both ends, whatever each end took the scope to be. The answering store
gives what its own broker allows, and the asking store keeps what it is given.

## What this asks of the identity broker

- Fill the scope: for a node, *content* where a hosting decision is in force, *withheld* where one was valid once,
  *described* for the tasks of those objects and the targets of their tokens. On a node, for a home device: *content*
  for all of the first two, since nothing that goes to a home device needs a limit, and both ends have to count the
  same objects.
- Refuse a device that shares more than 4096 objects, and never cut the list.
- Let an answer to a node carry content of *content* objects and creations of *described* ones. Let a question to a
  node name a *withheld* object: a question carries hashes, and without it the home device can't fetch what the
  node's last changes lead to.

## Not decided here

- **The lists of credentials name no objects**, so a node is still sent every token and hosting decision of the
  installation: names and holders, no content and no key. Limiting that needs the broker to say which credentials a
  device needs.
- **Two nodes** share what both hosted at some time: as content where the receiving one hosts it now, and withheld
  where it does not. So a node whose hosting ended can still pass its last changes to another node. This is the
  broker's rule and has no test here.
- **A new node's own broker shares nothing until it holds the creations** it checks a hosting decision by, while the
  home device already offers the node its objects. The node keeps what it is given, and the two count the same once
  its broker has caught up.
- **Ciphertext of objects a node does not host** may go to it once content is encrypted
  ([ActiveObjects.md](../ActiveObjects.md#nodes)). That would be a fourth reach. Content is encrypted since P20, and
  the reach is not built.
- A scope of more than 4096 objects needs to be read in parts.
