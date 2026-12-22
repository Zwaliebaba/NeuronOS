# ADR-119 — How sync with a node was built and tested, and what is left

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.

## Context

[ADR-118](ADR-118-what-a-node-is-sent-by-sync.md) says what a node is sent. This record says where that is in the
code, what stands in for the identity broker in the tests, and what was not checked.

## Decision

### Where it is

- `Encoding/BrokerStoreCalls.h` has the scope, *read the sync scope*, and the second list of names in a sync answer.
- `ObjectStoreCore/ChainShape` has `SharedObjects`: whether a change counts, and whether it may be sent. Every digest
  and every statement is made with one, and **there is no way to make either without saying what is shared**.
- `SyncAnswers` marks a change that may not be sent as a link, and gives nothing it leads to. `SyncRound` asks the
  broker for the scope before its first statement. `StoreSync` keeps the scope a device's statement came with, and
  reads the statement by it when the runtime asks which devices hold a change.

The messages between stores did not change ([ADR-062](ADR-062-what-object-stores-say-to-each-other.md)).

### What stands in for the broker

The tests run on the simulated platform with one process in place of the launcher, the broker and the runtime
([ADR-063](ADR-063-how-a-sync-round-runs.md#what-was-tested-and-how)). That process now says what two machines
share, and **makes the egress check on the objects named beside every sync message, as the broker does**. A test
fails if the check ever had to refuse one: a store that keeps the rules offers a node nothing it may not have.

### What was tested

- A home device and a node that share one object of three end with the same versions of it, written at both ends
  with the link cut in between, and each shows it as synced with the other. The node holds every link of the home
  device's chain and no change of the other objects.
- Once they hold all they share, neither is offered a stretch again in ten minutes of rounds.
- An object placed on the node later arrives with its three earlier changes.
- After a node's hosting ended, the home device takes the write the node made before, and the node is sent nothing.
- Of an object that is only described, the creation arrives and no write.
- While the two brokers disagree, in either direction, nothing counts as held that was not sent, and the egress check
  refuses nothing.
- A new node whose own broker shares nothing yet still takes the object the home device offers it, and counts as
  holding it once its broker has caught up.
- A scope that nobody filled in gives no change, and every item of a stretch as a link.
- Two home devices and a node through loss, repeats, cuts and power cuts, over eight seeds: they settle, and the node
  never holds an object that was not placed on it.

Five faults were planted one at a time, and each made a test fail: sending everything, counting everything, sending
what is withheld, sending the writes of a described object, and taking an unfilled scope for everything.

## What is left

- **The identity broker's side is not in this change.** `BrokerCore` fills the scope and answers the new call on its
  own branch, and that thread reviews it. Until both are on `main`, only the stand-in has run against this code.
- **The other direction of the demonstrator**, a write at the center that reaches the edge between two real
  installations, is a system test to add once both are merged.
- Built with g++ and run under AddressSanitizer in a Linux container. MSVC runs in CI only.
- Nothing here was measured. A statement costs a pass over each chain for each device it is made for
  ([ADR-063](ADR-063-how-a-sync-round-runs.md#limits)), and now also a look-up of each change's object.
