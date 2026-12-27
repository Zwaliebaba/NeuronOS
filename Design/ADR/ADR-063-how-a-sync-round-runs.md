# ADR-063 — How a sync round runs, and what a store keeps of an answer

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.

## Context

[ADR-062](ADR-062-what-object-stores-say-to-each-other.md) says what stores ask each other. This record says when a
store asks, what it checks before it keeps anything, and how it knows which devices hold a change, which the runtime
shows as *not yet synced* ([ADR-111](ADR-111-the-calls-between-the-services.md#what-is-not-yet-synced)).

Another device is the owner's, and its store may still be wrong, old, or taken over. **Nothing is kept because
another machine said so.**

## Decision

### One round

A round is one store taking from one other what it lacks. It asks one question at a time:

1. It reads the list of key events, fetches those it lacks, and shows them to the identity broker. Then the same for
   credentials.
2. It asks the broker what the two devices share ([ADR-118](ADR-118-what-a-node-is-sent-by-sync.md)), states its chains
   and is answered stretches.
3. For each stretch it asks the broker how far the signatures reach, then fetches the changes it lacks, then their
   manifests, chunks and components, and commits.
4. It states its chains again, for as long as that brings something or lets it walk further along a chain.

A round keeps nothing that has to survive it. After a crash, or when a round ends halfway, the next one goes on from
what is in the store.

### What is checked, and by whom

| What arrives | What it has to be | Who checks |
|---|---|---|
| A key event or a credential | The bytes whose hash is the name that was asked for | the store |
| | Signed, and in order after the events it has seen | the broker: *taken*, *refused*, *not yet*, or *spent* |
| An item of a chain | Up to a link the device signed | the broker: the number its check of the signatures reaches |
| A change | The bytes whose hash is the chain's item, saying of itself the device, the number and the link before it that the chain gives it | the store |
| A manifest | The bytes whose hash the change names, for that object, device and number | the store |
| A chunk or a component | The bytes whose hash the manifest or the creation names | the store |

- **A record the broker refuses is not kept and not fetched again** from that device while the process lives. One
  that is *not yet* is shown again later in the round, up to four times, since what it waits for may have arrived.
- **An answer to another question than the one that is out, or one that breaks these rules, ends the round**, and the
  next one with that device begins a minute later. What was kept before stays.
- The store's own rules for a commit hold as well: a change is refused without its manifest and, except on a cache device
  ([ADR-117](ADR-117-what-a-cache-device-keeps.md)), its chunks, and without the changes it follows
  ([ADR-054](ADR-054-what-the-object-store-keeps.md)). So two of the checks above are made twice.

### The order of writing

**Chunks first, then the manifest with its change, one change to a store record, together with the links before
it.** A crash then leaves a chain without a gap and no change without what it leads to. The signatures of a stretch are
written when its last link is. The store answers nobody about any of it, and says nothing of it to another store,
before it is durable ([ADR-055](ADR-055-when-the-object-store-answers.md)).

The other store says of each item the kind that is in its link, and whether it gives the item
([ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md); at first it said: a change, a key event, or neither). For
a key event and for what is not given the store keeps the link alone: a key event comes with the list of key events, or not at all
([below](#key-events-the-rules-leave-out)). A store that lies about the kind breaks the signature over the stretch, and nothing of it is kept. One that says it
does not give a change it holds can make this one hold a link without its change. It counts as lacking it
then, and takes it in the next round with any store that says what it is.

### Key events the rules leave out

The rules may have no use for a key event as the log stands, and may have a holder drop one it kept
([ADR-033](ADR-033-frontiers-in-layers.md)). Then stores of one owner keep different key events for a while. Sync has
to leave that alone, and still bring an event back when it counts again.

- **The broker answers *spent* for an event it has no use for now.** The store does not keep it and does not fetch
  it from that device again. Unlike a refused one it is remembered only until the next point.
- **When the store commits a key event it did not hold, and that event is not a suspension, everything remembered as
  spent is forgotten and every device's list of key events is read from its beginning again.** It does not matter who
  committed it: sync, the broker, or the fixture tool. Only such an event can make a spent one count. A suspension
  can't, so a flood of suspensions starts nothing over. A drop starts nothing over either. A round that is under way
  reads its list once more.
- **When the broker answers *not yet* for a key event, the store asks the same device by name for what that event
  rests on**, at most 16 names for an event and 256 in a round, also where it remembers them as spent. An event that
  stays keeps what it rests on, void or not, so the broker may take now what it found spent before. This starts
  nothing over. What an event rests on is the list it carries, and for a suspension the events that added its
  signer and the device it suspends (`Encoding::WhatItRestsOn`).
- **The waiting event is then fetched once more, after what it rests on and in one question with it.** A broker keeps
  an event that the rules have no use for only while it holds one that rests on it, and it remembers nothing of an
  event that waits: shown alone, the event below is spent again, and the one above waits for ever. So the two are put
  at the end of what is still to be fetched, the lower first, and with them whatever one of them was already to be
  fetched with. A question ends before such a group and not inside it, where the group fits one question. An event is
  fetched again so at most twice in a round, which is enough where it waited for a certificate, since the credentials
  are read after the key events. Until 2026-12-27 only what the event rests on was fetched, and a suspension of a
  device that a switch had left out never reached another device, nor a machine that came back from a backup
  ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md)).
- **A chain goes on over a key event.** A suspension is a link of its signer's chain. The store keeps that link with
  the stretch, whether it holds the event or not, so a spent or dropped suspension never holds up the changes behind
  it. The store that answers says of a dropped event that it does not give it.
- **A suspension comes with its own signature**, over its link, which its holder keeps for as long as it holds the
  event. So the link may be here first, under the signature of a later link, and the event follows with its own.

### When a round begins

| When | With whom |
|---|---|
| The store has started | every device |
| This device committed something of its own that the others are to hear of | every device, at once |
| A round kept something | every other device, at once |
| Another store's statement shows that it may hold more | that device, at once. After a round that was asked for like this and kept nothing, a quarter of a second later, then twice as long each time, up to a minute |
| Nothing happened | each device once a minute |

The devices are those a key event in the store has added and none has removed, at most 64, and at most four rounds run
at once. Sync does not leave its own device out: the broker refuses to carry to it.

- **A question that was sent and not answered in 30 seconds is asked again**, up to three times. Then the round ends
  and the device is tried after 1, 2, 4, 8 and then every 15 seconds.
- A device the broker says it can't reach was sent nothing, and is tried the same way.
- Any other refusal, by the broker or the other store, is tried again after a minute.

None of these times was measured.

### Which devices hold a change

**A device holds a change when its own store has said so.** Each *compare chains* a store is asked carries the
asker's statement of itself. The store keeps the last one of each device, in memory only, and **replaces it whole**: a
device whose store was set back says less than before, and is taken at its word.

A change counts as held by a device if it is on the line this store follows, at or below the highest place where that
device's statement has **the same link and the same digest of stored items** as this store has. Then the two hold the
same items up to there, and this store's change is one of them.

- **The count may be too high, and is never too low.** Above a place where the two differ, nothing is counted until
  both have taken what they lack. After a restart every device counts as holding nothing until it has been heard.
- A device that is not known, which this device is to its own store, lacks everything.
- The runtime is told that an object's sync state changed when a statement changes what a device holds of it, and
  when this store has taken changes to it. It is told that an object changed only for changes that came from another
  device.

## What was tested, and how

On the simulated platform, with one process standing in for the launcher, the broker and the runtime on each machine,
and a network between them that loses, repeats and delays messages:

- Four machines write the same objects through loss, repeated and late messages, cut links, power cuts at any step and
  failing byte stores. When the network heals they hold the same, and after every power cut the store that is left
  holds no change without its manifest and chunks, and everything it last told another store that it held.
- A chain longer than one answer names, a chain that forks, a device that was off, a change that reaches a device only
  through another.
- A store that is answered bytes that do not read, an answer to another question, a record or an item under a name
  that is not its hash, signatures that do not hold, a broker that vouches for less, and a change that stands elsewhere
  than the chain says: it keeps what it had and stays up.
- The two cases the calls between the services asked for: a device that holds a link and not the change, and two
  devices that each lack a different item of as many.

Ten faults were planted one at a time. Seven made a test fail. Two were checks the store's own commit rules make again,
so nothing wrong was kept without them. One was the second asking of a lost question, which only makes sync faster.

For key events the rules leave out, with a stand-in broker that is told which events are spent and what brings them
back:

- A spent event is not kept, is shown to the broker once, and again only after the log gains an event that is not a
  suspension. A suspension in between changes nothing.
- A chain with a spent or a dropped suspension in it is taken whole, each store knows that the other holds every
  change, and the event comes back to its link when it counts again.
- An event that waits has what it rests on fetched, though that was found spent, and is shown to the broker together
  with it: also two levels down, and also where the end of a question of 64 would fall between the two. The stand-in
  keeps a spent event only while an event it holds rests on it, as the broker's log does. Before 2026-12-27 it also
  kept what a waiting event rested on, which the broker never did, and so this passed while the fault was there.
- Three devices through loss, cuts and power cuts: one suspends, one finds every suspension spent, one drops those it
  holds. They end with the same changes, and after an event that makes the suspensions count, with the same key
  events as well.

Eight faults were planted in this part, and each made a test fail. The stand-in is told what is spent; the rules
themselves ([ADR-033](ADR-033-frontiers-in-layers.md)) and the real broker have not run against this.

## Limits

- **A statement costs a pass over each chain**, at the store that makes it and at the one that reads the sync state.
  That is fine for chains of thousands of items and will need a running digest for longer ones.
- A store that holds an item which the other one never takes is offered the same stretches in every round, and walks
  through them.
- The last statement kept of a device has at most 4096 places. Chains beyond that count as not held there.
- Built with g++ and run under AddressSanitizer in a Linux container. MSVC and the fuzz target run in CI only.
