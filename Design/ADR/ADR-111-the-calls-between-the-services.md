# ADR-111 — The calls between the services

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.
Nothing here is stored or leaves the machine, so any of it can change with the next build, apart from what is named
under [What this forecloses](#what-this-forecloses).

## Context

[ADR-044](ADR-044-the-ipc-between-the-processes.md) settled how one process calls another, and
[ADR-043](ADR-043-the-canonical-encodings.md) what is signed and stored. Neither says which calls there are.
[Platform.md](../Platform.md) and [Execution.md](../Execution.md) say what each service is for, and six packages of the
build plan need the same list before any of them can be written.

## Decision

### Who calls whom

**Seven pairs share a channel, and no others.** The launcher's own channels are apart, and its records are its own.

| Pair | Header in `Encoding` | Asked by the first | Asked by the second |
|---|---|---|---|
| Runtime, instance | `RuntimeInstanceCalls.h` | start, enter an operation | call out |
| Runtime, identity broker | `RuntimeBrokerCalls.h` | find hosts, find and check capabilities, send a call, commit a version or a creation, judge changes, await a device, find an epoch and the keeping key, carry what the owner asks | serve a call, the view changed |
| Runtime, object store | `RuntimeStoreCalls.h` | read an object, its changes, an item, a served intent, kept values, the sync state; list the objects of a type; keep a chunk; commit kept values | an object changed, its sync state changed |
| Runtime, placement | `RuntimePlacementCalls.h` | rank hosts | nothing |
| Runtime, screen | `RuntimeScreenCalls.h` | show a picture | take what the person did |
| Identity broker, object store | `BrokerStoreCalls.h` | commit entries; read key events, credentials, a chain, a creation, kept values; serve sync | take key events, credentials, a chain; carry sync; read the sync scope |
| Identity broker, network gate | `BrokerGateCalls.h` | send datagrams; wait at a place, ask for one, leave both ([ADR-152](ADR-152-finding-a-device-without-an-address.md)) | a message arrived; an address answered for the place |

Placement asks nothing. The gate reaches the broker alone, and so does everything that leaves the machine. An instance
reaches the runtime alone.

### How a call is written

- **Each direction is one choice of requests, and one choice of results in the same order.** `AnswersRequest` says
  whether an answer's results are of the call that was made.
- **An answer is an outcome, a detail and optionally the results.** The results have to be there when the effect is done.
  With any other outcome they are there only to say why, as the present heads do with *conflict*.
- **The outcome is about what was asked for.** Entering an instance is *done* whenever the operation was entered, and what
  the app returned, its own outcome included, is in the results.
- **Details between services are 64 to 255**, apart from the ones an app may see (`PCode::Detail`), for which 20 to 63
  stay free. None is 256 or more: those numbers are an interface's own (ADR-009), so an app or a machine that isn't
  yours could say one, and a person would read NeuronCore's words for it. The runtime tells an app none of them.
- **Neither the deadline nor the room for the answer is here.** The IPC's frame carries both.
- **A signed or stored record travels as its bytes**, and is read by its own reader.

### Who does what in a write

- **The broker makes the change and the manifest, and commits them.** Both hold the number that only the broker gives.
  It numbers, signs, and has the store commit in one durable step, before it answers or sends anything. A number and the item
  that has it become durable together, and a refused commit has used no number.
- **What must be durable in the same step goes with the request**: the intent that was served and its reply
  (AGENTS.md R22), and values of the runtime's own.
- **Chunks go from the runtime to the store before that**, so a commit names chunks that are there or is refused.
- **A first send goes the same way.** Its link on the chain and the runtime's note of it are durable before the first datagram.

### Calls to active objects

**They all pass the broker, also when the host is this device.** The broker checks caller, capability and hosting
decision in one place, and the call comes back to the runtime as *serve a call*. The gate has no part in that.

### What reaches other devices

- **The store speaks to other stores through the broker**, in messages the broker can't read, with the objects they
  concern named beside them. The broker's egress check goes by those names.
- **Key events, credentials and chains that arrive are judged by the broker before the store keeps them.** An answer
  tells for each one whether it is taken, refused, or cites something that is not here yet.
- **The gate hands over what arrived and nothing more.** That is one datagram, or the pieces of one handshake message, which
  can be put together without a key. The address is a claim until the session has shown who is there.

### An instance is taken for taken over

It names a handle by number alone, and the runtime looks up what the number leads to. A call out has no intent, only the
two numbers the runtime derives it from.

### What is not yet synced

**The store says how many of an object's changes each named device lacks.** It knows that from what the other stores have told
it that they hold, and not from what it sent. So a count can be too high, never too low, and an app is not told that work is
safe elsewhere when it may not be. The creation counts too, or an object that was never written would pass for synced. The store doesn't know who hosts an object. The runtime takes the hosts from the broker
and names them, so a host that was removed no longer holds an object at *not yet synced*. When a device is heard to hold
more, the store says that the state changed, and the runtime reads it again. A device the store has not heard from lacks
everything, so the count of one that is never reached stays where it is.

### No record is shared with the wire

ADR-043's first form had one call record for a channel and for a datagram. An instance can't fill it, because it knows no
intent, and between services it says too little. So a channel has the calls listed here, and `CallRecord` and
`AnswerRecord` are only what passes between machines. Their choice between the two, a byte each, is gone.

### Ceilings

A record has at most 16 MiB, which is the IPC's own. A list has at most 1,024 elements unless the table says otherwise,
and a longer one is asked for in parts.

| What | Ceiling |
|---|---|
| Values of a call to another machine, and of its answer | 896 KiB; larger data is an object |
| A kept value, and the reply kept with an intent | 1 MiB; 16 values in one commit of the runtime's |
| Entries in one commit | 64, and 4 MiB together without their manifests |
| A sync message | 8 MiB |
| The objects in a sync scope | 4096 |
| A stored item in one answer | 16 MiB less 1 KiB |
| Members of an instance | 16 |
| Hosts found | 256 |
| Handles passed one way | as in ADR-043 |
| Datagrams in one call | 64, of at most 65,507 bytes |

## The records

The words are ADR-043's: *name*, *link*, *delegation*, *time*. Beside them: a *principal* is a kind, one byte, and a name. A
*capability* is an object's name and optionally a delegation. *Bytes* are a length of four bytes and the bytes. An address
is 16 bytes of IPv6 and a port that is not zero, and an IPv4 address is held IPv4-mapped.

A **request** is the version, two bytes; the call's number, one byte; and its fields. An **answer** is the version; the
outcome, one byte; the detail, four bytes; and optionally the call's number and the results.

**Shared parts**

- *Granted*: capability; rights, four bytes; optionally when it expires, time.
- *Entry of a chain*: number, eight bytes; the item, name; the link before it, a hash that is zero for number 1 alone.
- *Stretch of a chain*: the link it starts after; a list of the items' names, in order. The links in between are worked
  out from these and not stated, so that nobody believes one that was only stated.
- *Kept value*: name; bytes. *Set* values are in the order of their names.
- *Served intent*: intent, name; caller, principal; fingerprint, name; its end, time; the reply, bytes.
- *Host*: device, name; role, as in a key event; for a node its place; this device, flag; reachable, flag;
  optionally the latency there and back that its session measures, eight bytes, in microseconds.
- *Refusal*: heads, a list of names; optionally the served intent that was known; optionally the chain's end, link.
- *Handle in*: the provision's index, four bytes; the handle, eight bytes, never zero; the protocol's state, one byte.
- *Shape*: what the app's manifest says of the component ([ADR-096](ADR-096-publishing-an-app.md)): interfaces, a list
  of at most 256 of role (1 imported, 2 exported, 3 named), one byte, name, kind of link (1 fused, 2 splittable), one
  byte, and the kind of each operation (1 read, 2 write), a list of at most 256 bytes; then memory and frame slots,
  eight bytes each. The instance refuses to start with detail 69 where the component differs from it
  ([ADR-142](ADR-142-bringing-in-an-app.md)).

**Runtime to instance**

| Call | Request | Results |
|---|---|---|
| 1 Start | members, a list of: component, bytes, shape, and imports, a list of 1 a member's index and an interface's, or 2 a provision's index and a handle; provisions, a list of: interface, name, and largest message, eight bytes; memory and frame slots, eight bytes each; received handles, four bytes | none |
| 2 Enter | member, interface and operation, four bytes each; a list of handles in; values | 1 returned: outcome, detail, handles, values; 2 ended: a number, eight bytes; or 3 faulted: kind, member, function, instruction and stop number, four bytes each |

**Instance to runtime**

| Call | Request | Results |
|---|---|---|
| 1 Call out | handle; operation, four bytes; attempt: 1 first, 2 retry, 3 lookup; entry and write number, eight bytes each; passed handles; values | a list of handles in; values |

**Runtime to broker**

| Call | Request | Results |
|---|---|---|
| 1 Find hosts | object, name | hosts; the sensitivity of the object's task: 1 unknown, 2 not sensitive, 3 sensitive ([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md)) |
| 2 Find capabilities | holder, principal | view, eight bytes; a list of granted |
| 3 Check a capability | holder, principal; capability | view; granted |
| 4 Send a call | caller, principal; receiver, name; capability; interface, name; operation; purpose and evidence as in a call; passed capabilities; values; kept values, with a first send only; optionally the task the caller was started in, name, never zero (ADR-088) | work owed, flag; a list of granted; values |
| 5 Commit a version | object, name; what it follows, names; optionally a delegation; optionally an intent; object type and content version, four bytes each; chunks as in a manifest; optionally a served intent; kept values | optionally the change's link; refusal |
| 6 Judge changes | a list of changes | view; for each: 1 admitted, 2 held, 3 refused, 4 not yet |
| 7 Await a device | device, name | none |
| 8 Find an epoch | object, name; optionally the epoch's name | its record, name; this device, name; the key, 32 bytes |
| 9 Find the keeping key | nothing | the key, 32 bytes; the broker's time, nanoseconds, never zero ([ADR-115](ADR-115-forgetting-served-intents.md)) |
| 10 The owner asks | a request, bytes that the runtime doesn't read, at most 4 MiB and 16 | the answer, as unread and as large |
| 11 Commit a creation | the creation, as in a change; kept values | optionally the change's link, whose hash is the object's name; refusal ([ADR-107](ADR-107-how-neuroncore-asks-you.md)) |

**Broker to runtime**

| Call | Request | Results |
|---|---|---|
| 1 Serve a call | the caller's device, name; caller, principal; granted; interface, name; operation; purpose; evidence; fingerprint, name; whether the intent is bound to this device, flag, unset with a retry or a lookup only; a list of granted; values; the broker's time, nanoseconds, never zero | work owed, flag; passed capabilities; values |
| 2 The view changed | view, eight bytes | none |

**Runtime to store**

| Call | Request | Results |
|---|---|---|
| 1 Read an object | object, name | its creation, bytes; heads, names; how many changes, eight bytes |
| 2 Read changes | object, name; how many to pass over, eight bytes | a list of: change and manifest, bytes; last, flag |
| 3 Read an item | 1 chunk, 2 manifest or 3 component; its name; the object it is for, name | bytes |
| 4 Keep a chunk | object, name; bytes | the chunk's name |
| 5 Commit kept values | values to set; names to forget | none |
| 6 Read a served intent | intent, name | optionally the served intent |
| 7 Read a kept value | name | optionally bytes |
| 8 List kept values | the name to start after, or zeros | names; last, flag |
| 9 Read the sync state | object, name; a list of devices, at least one | how many changes, its creation among them, eight bytes; for each device how many of them it lacks, eight bytes |
| 10 List objects | object type, four bytes; optionally the name to start after | names, in ascending order; last, flag |
| 11 State what is pinned | a list of tasks, the one that matters most first: task, name; its objects, names; how much they may take, eight bytes; how much everything else may, eight bytes | nothing. It takes the place of what was stated before ([ADR-117](ADR-117-what-a-cache-device-keeps.md)) |
| 12 Read whether a task is ready offline | task, name | 1 ready, 2 arriving, 3 key missing, 4 over budget or 5 unknown; how many items it needs and how many are ready, eight bytes each; a list of at most 64 missing keys: object, name; epoch, name |
| 13 List served intents that have ended | ended by, seconds; after, optional name | the mark, seconds; a list of intents: name; end, nanoseconds; last, flag. With zero seconds none is listed and the answer is the mark ([ADR-115](ADR-115-forgetting-served-intents.md)) |
| 14 Forget intents | the mark, seconds; intents, names in ascending order; kept values, names in ascending order; at most 4096 of each | the mark as it is afterwards, seconds |

**Store to runtime**

| Call | Request | Results |
|---|---|---|
| 1 An object changed | object, name; how many changes | none |
| 2 The sync state changed | object, name | none |
| 3 A pinned task became ready offline, or stopped being it | task, name | none |

**Runtime to placement**

| Call | Request | Results |
|---|---|---|
| 1 Rank hosts | object, name; needs; a list of candidates, at least one; optionally weights; optionally the energy state of this device; optionally the chosen machine, name | a list of: device, name, why, and penalties; a list of left out: device, name, and constraints, at least one; weights |

What these say is in [ADR-094](ADR-094-how-placement-chooses-and-says-why.md). A *fact* is a byte: 1 unknown, 2 no, 3 yes.

- *Needs*: sensitive, fact; limited to regions, fact; regions, a list of bytes in ascending order, there exactly when
  limited is yes; hardware, a list of kinds, one byte each in ascending order: 1 GPU; memory, eight bytes.
- *Candidate*: host; hardware, as in needs; optionally memory, eight bytes; optionally region, bytes; optionally latency
  and optionally cost, eight bytes each; optionally energy: 1 mains, 2 battery, 3 battery low; and four facts: reaches the
  objects, is cleared, has the capabilities, holds the data.
- *Weights* and *penalties*: data, latency, cost, energy, two bytes each, at most 1000.
- *Why*: 1 nothing after it, 2 chosen, 3 reachable, 4 data, 5 latency, 6 cost, 7 energy, 8 this device, 9 hosting order.
- *Constraints*, in ascending order: 1 sensitivity, 2 region, 3 reach, 4 clearance, 5 hardware, 6 capabilities.

**Runtime to screen**, and back ([ADR-106](ADR-106-the-screens-process.md))

| Call | Request | Results |
|---|---|---|
| 1 Show a picture | its number, eight bytes, rising; the workspace's list, bytes; optionally an app's: its list, the item that is its frame, four bytes, and its name in UTF-8; optionally a question: its list, and its number, eight bytes. A list has at most 1 MiB | whether the app's list was left out, flag |
| 1 Take input, of the screen's | the picture the person had before them; whether its question can be read, flag; 1 the room changed, 2 a key, 3 text, 4 a button pressed, 5 released, 6 the pointer moved, 7 scrolled, or 8 presses were lost | none |

**Broker to store**

| Call | Request | Results |
|---|---|---|
| 1 Commit entries | a list of: 1 a change and its manifest, and optionally the head an heir follows (ADR-077), 2 a key event, 3 credentials, 4 a signature record, all as bytes; 5 the device and an entry of its chain; 6 a served intent; 7 a kept value of 1 the broker's or 2 the runtime's; 8 a name to forget; 9 a drop of key events, alone in its commit: the names that have to be here first, and the names to drop, each at most 1,024 in ascending order; 10 an epoch's record or a key grant ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)) | refusal |
| 2 Read key events | how many to pass over | a list of: event and signatures, bytes; last, flag |
| 3 Read credentials | where to start, eight bytes | credentials, bytes; where to go on, eight bytes; last, flag |
| 4 Read a chain | device, name; the number to start after | a stretch; signature records; last, flag |
| 5, 6 Kept values | as the runtime's 7 and 8 | the same |
| 7 Serve sync | device, name; message, bytes; the sync scope | the objects it carries changes or items of, names; the objects it carries the creation of and nothing else, names; message, bytes |
| 8 Read a creation | object, name | the change that created it, bytes |
| 9, 10, 11 Keep a key grant, list an object's epochs, read an epoch | as in ADR-072 and `Encoding/BrokerStoreCalls.h` | the same |
| 12 Read writes | object, name; how many to pass over | a list of changes, bytes, in the order the store took them; how many it holds, eight bytes; last, flag ([ADR-077](ADR-077-who-decides-after-a-removal.md)) |
| 13 Read how far a chain is held | device, name; a number | the last link at or below the number up to which every change is held ([ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md)) |
| 14 State where an order ends | object, name; a write of it or the object, name | nothing. The store gives this as the object's one head to whoever reads it, and keeps no record of it ([ADR-077](ADR-077-who-decides-after-a-removal.md)) |
| 15 State the heirs | optionally this device, name ([ADR-117](ADR-117-what-a-cache-device-keeps.md)); every removed device that has an heir: device, name; heir, name; start, 8 bytes, the last number on the removed device's chain whose writes count | nothing. It takes the place of what was stated before, and the store keeps no record of it. In an object that one device decides or writes, only the writes of the line from that device to its last heir move the heads ([ADR-077](ADR-077-who-decides-after-a-removal.md)) |
| 16 Serve as a node | in [ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md) | the same |
| 17 Read for a backup | in [ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md) | the same |

**Store to broker**

| Call | Request | Results |
|---|---|---|
| 1 Take key events | a list of: event and signatures, bytes | for each: 1 taken, 2 refused, 3 not yet, 4 spent: the log has no use for it as it stands ([ADR-033](ADR-033-frontiers-in-layers.md)) |
| 2 Take credentials | credentials, bytes | the same for each item |
| 3 Take a chain | device, name; a stretch; signature records | the last number a signature covers |
| 4 Carry sync | device, name; objects, names; message, bytes | message, bytes |
| 5 Read the sync scope | device, name; whether the round read that device's key events to the end and holds them, flag | the sync scope |

**The sync scope** is what this device and another share ([ADR-118](ADR-118-what-a-node-is-sent-by-sync.md)). It is a
choice: 1, a list of at most 4096 objects in ascending order of their names, each a name and how far it is shared (1 its
content may be sent to that device, 2 it is withheld and only taken from that device, 3 its creation alone may be sent);
or 2, every object, with nothing after it. A scope that nobody filled in is the empty list, which allows nothing.

- **It tells the store what to offer, and replaces no check.** The broker still makes the egress check on the objects
  named beside every message that leaves, because a store that was taken over goes by no scope.
- **It is good for one round or one message.** A hosting decision can end in between, so the store asks again each round
  and keeps none.
- **A device that shares more than 4096 objects is refused, and not told a part of them**, since a list that was cut
  short would look like a smaller scope.

**Broker to gate**, 1 send datagrams, and **gate to broker**, 1 a message arrived: address; a list of datagrams, bytes.
Neither has results.

## The programs a runtime starts

`Encoding/StartedPrograms.h` is a record and not a call: a value the store keeps for the runtime, under the name of 31 zero
bytes and a 1. The runtime starts each program in it once when it starts, but a view, which it starts when its app is
opened ([ADR-107](ADR-107-how-neuroncore-asks-you.md)). The fixture tool writes it, so it is defined where both can read
it, and it is stored, so it has a version of its own.

**Started programs**: a list of at most 16, each: component, name; the app it is of, name; holder, principal;
arguments, at most 4,096 bytes; imports, a list of at most 64 in the component's order, each 1 the console; 2 an active
object: capability, and interface, name; 3 a watched object, name; or 4 the frame of a view.

## What is worth a second look

- **The broker is on the path of every write and every call to an active object.** That puts every number and every check in
  one place, and it costs two more passages between processes than a direct road would. Nothing has been measured.
- **The runtime tells the broker the caller's name, and the broker believes it.** The runtime holds the handles, so nobody
  else knows. A runtime that was taken over can act as any principal of this device, and as no other device.
- **The broker can't check the object names beside a sync message**, because it can't read the message. A store that was
  taken over can name one object and send another. It holds ciphertext alone, so what a node could get that way is
  ciphertext that is not hosted on it.
- **Awaiting a device is a call that stays open.** It holds one of the channel's calls for as long as it waits, and the IPC
  allows a limited number of them. A runtime that waits for many devices has to share the calls out.
- **A list that was found goes stale when the view changes.** The runtime asks again about each handle it holds. Between the
  change and its answer a handle that was revoked can still be used on this machine.

## How it was tested

- **Against a second writer.** `Build/ServiceCallSamples.py` shares no code with `Encoding/` and writes samples, at
  least one of every call and every answer. `EncodingTests` builds the same values in C++ and gets the same bytes, both
  ways.
- **On every sample**: every shorter length, a byte too many, another version, a call number outside the list, and three
  changes of every byte. The rules a call has beyond that are broken one at a time.
- **`Fuzz/ServiceCallsFuzz` runs all the readers**, chosen by an input's first byte, from the same samples.
- **In the container**: the suite under g++ 13.3 with AddressSanitizer and UndefinedBehaviorSanitizer, and the target under
  clang 18's libFuzzer with both: 7.6 million inputs in 46 seconds, clean. Three rules were taken out one at a time, and a
  test failed for each.

## What this forecloses

- **A served intent and an entry of a chain are part of the object store's record on disk.** From the first store that is kept,
  a change to either is a new version of that record.
- **The record of the programs a runtime starts**, from the first installation that is kept.
- **A second caller of the gate.** Whether a session's keys get a process of their own stays open
  ([Platform.md](../Platform.md#deferred)), and would take a new pair.

## What is left open

- **Wiping what carried a secret.** Since P20 *find an epoch* gives the key, and *find the keeping key* the device's own
  ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)). The IPC's buffers are not wiped, which AGENTS.md R15 asks of a
  secret. That is settled with the calls themselves.
- **Creating an object from an app, and minting a token** for a handle that is passed to another machine.
- **Suspending an instance.**
- **What stores say to each other**: opaque here, and sync's own.
