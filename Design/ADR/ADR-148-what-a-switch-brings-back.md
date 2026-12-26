# ADR-148 — What a switch brings back, and how it reaches a device that is void

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-26
(package P50, for the limit that [ADR-078](ADR-078-the-switch-through-the-owners-door.md#limits) left to it). **Built:
the shelf, the switch that names it, the start of a device that is void, and the carrier. Not built: adding a first
device anew.** It changes what a broker keeps of the key-event log, so it is reviewed for security before its code is
merged. A first review (2026-12-26) found it not ready. What it found is closed below, except for one case that waits
for a decision on the rules: see "Open after the first review". The carrier has not been reviewed.

## Context

Whoever holds one root key and its PIN can sign a replacement of the other root key that names nothing the other key
signed. By rule 3 every device that key added is void, and by rule 4 so is everything those devices signed
([Identity.md](../Identity.md#concurrent-identity-events)). The remedy is the switch: the fallback key and the root key
you still hold sign it from the last past that was yours, and the forger's keys end.

Three things then stand in the way, and ADR-078 names the first two:

- **The additions are gone.** A void addition can be left out ([ADR-033](ADR-033-frontiers-in-layers.md)), so every
  broker forgets it and has its store drop it. A switch brings back what it names, and it can't name what no device
  holds. P23's test `ASwitchIsPreparedOnADeviceThatAForgeryMadeVoid` shows it: after the switch the identity has root
  keys and no device.
- **The switch stays where it was made.** A machine that is no device of yours makes no session, so the switch does not
  leave it by sync, and each other device stays with the forger's log.
- **A device that is added anew is empty.** It gets a new name. What is on its disk was signed under the old name,
  which the log no longer knows, so that work is undecided for good (ADR-033, "Limits found and left"). The backup on
  the storage nodes is made of the same devices' chains and is worth as much.

So a way to add a first device to an identity that has none does not give back what the forgery took. Only the old
additions, named by the switch, do: then each device is the device it was, with its chain and its work.

## Decision

### A broker keeps what a root key's event took away

**What the rules leave out is still not kept in the log.** ADR-033's reason stands: each layer of events needs room for
the one that ends a flood in the layer below it.

**A broker keeps some of it beside the log, on a shelf.** When judging leaves out an event that counted on this device
until then, and that rests on root authority, the broker keeps the signed record (`BrokerCore/KeyLog.h`). It keeps
an event that a root key signed and that counted or was kept at some judging here. It does not keep one that never
did, such as one that nobody had the authority to sign or that was void when it arrived, nor a suspension, which a
device signs. At a start the store's events all pass for ones that counted: the store holds only what this log held.

- **The shelf is no part of the log.** The rules are not given it, sync does not list it, and nothing is allowed or
  refused by it. A name on the shelf is a name that is not held (rule 3).
- **It is kept values of the broker**, number 18: one for each root key that signed something on the shelf
  (`Encoding/KeyEventShelf.h`). Its name is the key's name with 18 worked into the first byte. A store has an entry that drops key events alone in its commit
  (`Encoding/StoreRecord.h`), so the shelf is written first and the events are dropped after. A power cut leaves an
  event in the log, on the shelf or in both, and never in neither. One that is in both is the log's.
- **Each root key has room of its own**, which is one kept value: 1 MiB (`KEPT_BYTES_MAX`). Only whoever holds a key
  can use its room up. A forger who makes events count and voids them again fills the room of the keys they hold and
  of none of yours. When a key's room is full, the event that was kept first goes. In the tests an addition
  of a device is 1.5 KB with its signature, so a key's room holds some 690 of them. A root key that signs with
  SLH-DSA adds 7.9 KB to each, and then it holds about 110.
- **The shelves together have a ceiling that follows from the log's** (AGENTS.md R16). A key gets a shelf only while an
  event that is held names it as a root key, and the log holds 32 switches and 512 replacements. With the two of the inception and two for each switch that is 578 keys at most,
  and so 578 MiB, for whoever holds a root key and signs five hundred events to get there. The log itself lets the
  same person store 400 MiB. Each shelf is read when the broker starts.
- **An event leaves the shelf** when it is in the log again, when its key's room is full and it was kept first, and
  when no held event names its signer as a root key any more. Nothing else takes it off. A first draft also took off
  what a counting switch did not name. That was wrong: the forger signs a second event that counts, and what you would
  have needed is gone. A switch that counts can itself be left unnamed by a later one, so no held event says that
  something is gone for good. What you left out on purpose therefore stays on the shelf, and comes back only if you
  later say that the switch which left it out was not yours.
- **A kept event is its key's.** An event does not say who signed it: the signatures lie beside it. One whose name is
  on the shelf is taken into the log from the shelf alone, under the key it was kept for. Offered from outside with
  another root key's signature it is set aside. Otherwise whoever holds one root key signs your kept additions too and
  moves them into that key's room.
- **What comes back from the shelf and is left out again is kept again**, as is one that is offered from outside while
  it is kept.
- **What holds a device is kept with the device**: a suspension or a removal goes into the room of the key that added
  the device it is about. Where that key did not sign it, it is a guest there: one for each signer and device, and
  8 KB at most. So nothing in one room hangs on what another room has space for, and whoever holds one root key
  fills another key's room only by a small record for each device that is in it. A suspension that can be no guest
  is not kept. A device that comes back comes back as suspended and as removed as it was.
- **A removal that can be no guest is kept as its key's event, and the device's addition is then not kept**, unless
  another removal is kept with it: in its key's room the removal can make way alone, and the device would come back
  less held than it was. Whoever holds a root key of yours can so keep a device from coming back, by a large
  removal of it. That device is then added anew (P60).
- **What removes or suspends a device and is kept with it never makes way alone.** The addition of its device, which
  is in the same room, goes with it. No room is reached into from another.
- **Each record of a room is checked against the room's key when a start reads it**, a guest excepted, which is
  checked when it is offered and taken back only under the key that signed it.
- **Only the log of a device's own identity keeps a shelf.** A storage node's logs and the logs that joining and
  recovering make keep nothing: no store would write it down there.
- **A shelf that can't be read is forgotten**, and stops no start. It gives nothing any standing, so the log is then
  as it would be had nothing been kept.

### The shelf is offered again when a root key's event is taken

ADR-033 has a holder ask its peers again for what it dropped, whenever it newly takes an event that a root key signed,
because a dropped event counts again once what voided it is void. **The broker now asks its own shelf first.** It adds
every record of the shelf to the log, judges, and keeps in the log what the rules then do not leave out. What they leave
out again stays on the shelf. Asking the peers stays as it is, for what the shelf does not hold.

This is no new rule for authority. A holder that takes a dropped event again whenever it is offered and would not be
dropped ends with the same events as every other such holder, and the harness of ADR-032 already holds holders to that.
The shelf only makes it likely that the event is at hand. Two devices with different shelves can differ for a while,
as two devices with different peers can today, and end the same once they have met.

### The switch names what the shelf gives back

**The preview of a switch judges the log together with the shelf.** The broker works out the past that the wish names,
as today, and then which records of the shelf would count in a log that holds that past, the switch and the shelf.
Those are named in the switch, beside the events of the log that it names.

- `SwitchPrepared::devicesBack` lists the devices that come back, as it does today for a removal that the switch
  voids. The screen says of each that it is a device of yours again, and that a device which is to stay removed is
  removed again.
- **The person is shown what was kept, and can say that it is not theirs.** The list of events has the kept ones
  beside the log's, as events that count for nothing, and `notYours` takes their names. A kept event that is named
  there is no part of the past, and nothing that rests on it is offered. This matters: a forger who holds a root key
  of yours adds a device with it, resting on the inception, and voids it again. Nothing in the log tells that addition
  from one of yours. It is in `devicesBack` unless the person says that it is not theirs.
- **A switch names 2,048 events** (`HAD_SEEN_CEILING`). Where that is too few, nothing comes from the shelf: a part of it
  could be an addition without the removal or the suspension that held its device.
- **Kept events are shown all or not at all.** The list that the person chooses from holds 2,048 events too. Where
  the log's and the kept ones together are more, no kept one is listed and none is offered to the switch: what
  can't be pointed at as not yours is not brought back.
- **Taking the switch offers the shelf again**, as taking any switch or replacement of a root key does. The store is
  given the switch first, then the events that came back, then the shelf without them, and only then drops what the
  switch made void: one commit each, in that order (`DropSpentKeyEvents`). A power cut in between leaves an event on
  the shelf, and the next start offers it again. The device that made the switch is a device of yours again when its
  own addition was among them.

### A device that is void starts again

Until now a broker did not start on a device that its log does not name. A forgery is noticed days later, and by then
the machine has been switched off and on. **A broker whose own addition is on the shelf starts as the device it
was**, which is no device of yours: it signs nothing that counts and makes no session, and it prepares a switch.

- The signer and the unwrapper compare the device's keys with the addition on the shelf, where the log has none.
- The device's own signing chain is read, so that what it commits goes on from its end. No other device's chain is
  taken on the word of a shelf.
- While the store is read, the certificates of devices whose additions are on the shelf are held again, as a broker
  holds them that did not start anew. A device that a switch brings back then has its certificate. After the start
  such a certificate is set aside as before.

### A switch is carried to the devices it brought back

A device that was brought back does not know it. In its own log it is still no device, so it dials nobody and answers
nobody.

**A device that holds a switch which counts hands it to every device of yours, once after each start**, as a lift is handed to a
lifted device ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md), `BrokerCore/LiftCarrier.h`). To the
sender the other device is a device like any other, and it dials it as one. The other end, which is void in its own
log, takes the caller for a peer of a kind of its own, `Switched`, number 10. The switch is sent with what it rests on.
A device that holds it already answers and keeps nothing twice.

- **The other end knows the caller from its own shelf.** A device that is void accepts a peer of this kind only from a
  machine whose addition is on its shelf, by the keys that addition names. Without a shelf entry it answers nobody, as
  today.
- **Of what arrives only a switch by the fallback key is looked at, and the events it names.** The caller may be a
  machine of the forger's: one that the forger added and voided is on every shelf. A forger holds a root key and not
  the fallback key. So the device first looks for switches that are signed by the fallback key they show, to which an
  inception or a switch that it holds committed (or a switch before it in the same message), and drops every event
  that is neither such a switch nor in its lists (`KeyLog::IsByTheFallbackKey`, `LiftCarrier::Receive`).
- **What is left is key events and nothing else**, within the ceilings of a carried lift. Each is checked as every key
  event is, and judged from the log alone (R25). A caller that is not what it seems can make the device read events,
  and can make it believe nothing.
- **A carried switch is taken as sync would bring it.** At the screen a switch is handed in with proof that its new
  root keys are held. One that another device hands over was made elsewhere, and counts by its signatures alone.
- **The device then offers its own shelf again**, by the rule above, and is a device of yours once its addition counts.
  It keeps its working key: no lift asked for a new one.
- **It is tried again**, further apart each time, until the device has answered.
- **A device whose addition the other end did not keep is not let in**, and that end stays void until a device it
  kept reaches it.
- **A storage node is not void**: it has no identity and serves the machines on its list
  ([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)). It takes the switch from a device as it takes any key
  event. Whether it then asks for the records it had dropped is tested when this is built, and written here.

### Adding a first device anew is the last resort

Where nothing was kept, an identity can still have root keys and no device: the shelf was full, the store was written
on another machine, or every device was removed on purpose. For that, a root key signs the addition of the machine at
hand, on that machine, as the last step of coming back does (`BrokerCore/Adopting.h`). It is built with the first
device of a new identity (P60), which needs the same step. The device is new and holds no work of the old ones.

## Proposed after the third review: decide by key, and mark instead of keeping

Not built, not reviewed, not decided by the owner. It is read beside ADR-149. This section stays out of anything that
is pushed while what it describes is open.

### Why

The third security review (`/mnt/project-files/review/back-after-forgery-findings.md`, "Third look") found no way
left to make a switch bring back more than the owner wants. It found three cheap ways to make it bring back
nothing, for whoever holds one root key:

- a large removal of each device. It can't be kept with the device, so the device's addition is not kept either;
- more than 2,048 events in the log and on the shelf together. Then no kept event is shown, and none is offered;
- many small removals and suspensions of the owner's devices under many signers. They are kept as guests in the
  owner's room, the room overflows, and what makes way takes additions with it.

All three come from one choice in the design as built: the shelf protects the owner by throwing away whatever it
cannot keep whole. The code is public, so a thief will use them. The owner is then where P23 left them: the switch
ends the thief's keys and no device comes back.

### The proposal

Two changes. The rules (`Rules/`) are not touched.

#### 1. The person says which root key was not theirs

Today the person points at events (`SwitchWish::notYours`, 2,048 at most). The proposal adds root keys to the
wish. Of a key that is named:

- no kept event that it signed is offered to the switch, in whatever room it lies;
- every root key that it brought in by a replacement is named with it, and so on down;
- no mark (below) that goes back to it counts.

So what a thief signs with keys of their own making costs the person one choice, however much there is. It is not
counted against the 2,048 names, since none of it is named or shown one by one. The list on the screen holds the
kept events of the keys that are left, which only the holders of those keys can fill.

#### 2. A mark instead of a kept removal or suspension

A removal or a suspension of a device is no longer kept with the device as a guest. Instead the room of the key
that added the device holds a mark of fixed size for that device: that it was removed or suspended when the log
lost that event, and the names of up to four root keys behind it (for a removal its signer, for a suspension the
key that added the suspending device), with one more bit for "and others". About 130 bytes for each device,
whatever was signed. The mark is written whether the device's addition is on the shelf or still in the log, and it
is part of the kept value, so it outlives a start.

At the switch:

- a device with no mark that counts comes back as today;
- a device with a mark that counts is shown as "was removed" or "was suspended", and does not come back unless the
  person says so for that device. If they do, it comes back as a device like any other, since the removal itself is
  gone. They can remove or suspend it again afterwards;
- a removal that a kept key signed and that fits its own key's room is still kept there and offered, as today. The
  mark only stands in where it is not.

No addition is thrown away any more because of what somebody else signed. A room is filled only by its own key
and by one small mark for each device that the key added.

### What it closes

- 17: all three ways above. A large removal leaves a mark. A flood under the thief's keys is one choice. Guests
  no longer exist.
- 18: nothing of another signer's is kept in the owner's room but the fixed mark.
- 19: the mark is stored, so nothing is forgotten over a start.
- 21: no guest removal is read from the store unchecked. A mark is read unchecked, and the worst a changed mark
  does is ask the person about a device, or stop asking about one (see the weakest point).

It does not touch finding 1 (ADR-149), finding 3 (the replacement that a switch rests on has to be kept and
offered with it, which stays to be built under any of A, B and C), or finding 20 (a switch carried in several
messages, a small fix in the carrier).

### Cost

- **Formats.** The kept shelf (broker kept value 18) gets a list of marks, and `SwitchWish` gets a list of root
  keys and a list of devices to bring back in spite of a mark. Nothing of this is on `main` or in any store yet,
  so no version step is needed. Samples and the fuzz corpus are made again.
- **Code.** `KeyLog::PutOnShelf` gets simpler (no guests, no pairs that go together, no `m_unkeptDevices`).
  `WithLists`, `JudgedWith`, `IdentityDesk::WhatChanges` and `ListEvents` learn keys and marks.
  `SwitchPrepared` gets "held" devices beside `devicesBack`. About the size of the second fix round.
- **The screen.** The switch page asks one more question, which keys were not yours, and one for each marked
  device. Views work that P23's page does not have today.
- **Review.** A fourth look, at least for the wish, the marks and the preview.
- **What the owner loses against the design as built:** a device that was removed or suspended by a key that is
  not named no longer comes back held on its own. It stays away until the person decides.

### The weakest point

**A stolen key is also your key.** "Not yours" by key works cleanly for keys that the thief made and brought in by
a replacement. The key that was stolen in the first place signed your events before the theft and the thief's
after it, and nothing in the log tells the two apart: there is no time in it, and the thief chooses what an event
says it had seen (R25). So for that key the person has two bad choices. Name it, and the devices that you added
with it do not come back and are added anew (P60). Do not name it, and you are back to pointing at single events,
within 2,048, where the thief can still flood that one key's room and the list. The proposal bounds the damage to
the room of the stolen key. It does not remove it. With both root keys stolen nothing of this helps, as today.

Three smaller ones:

- The thief can mark every device, by one small removal each under the stolen key. Naming that key clears the
  marks. Not naming it leaves a question for each device, and the person may not know the answer.
- A mark says that a device was held, and cannot hold it. Bringing a marked device back is a decision of the
  person at a moment when they have just been robbed. The page must make "no" the answer that needs no thought.
- Whoever writes the store can drop a mark, and the device then comes back unheld. The store is the same machine's
  own and already has to be trusted for the shelf's being there at all, but a guest removal as built at least could
  not be made to lie. If that matters, the marks of a room can be bound to the device key with a signature of this
  device, at the cost of one more thing that a void device has to be able to do.

### What I would decide first

Whether naming the stolen key itself, and adding its devices anew, is an acceptable end for the common case of
one stolen key. If it is, this proposal is sound and smaller than what is built. If it is not, no shelf design
that I can see gets around the fact that a stolen key's events look like yours, and the honest alternative is
"keep it as built" with its limits written down, or to drop bringing devices back and add every device anew.

## What this forecloses

- A log that holds only what counts. The broker now keeps records that count for nothing, within the room above.
- A switch whose preview needs the log alone.
- A void machine that answers no dial at all. It answers one kind of peer, from machines it once knew, for key events.

## Limits

- **The shelf holds what counted on this device.** An addition that this device never held, or that it dropped before
  this was built, is not on it. Another device's shelf may hold it, and the carried switch brings it.
- **A second switch made at another device's screen is not a way to the same end.** It is another event, signed with
  the same fallback key, and what the rules make of the two has not been tried. The one switch has to reach the
  others, which is what the carrier is for.
- **A key that was named as a root key after the last event was read at a start has its shelf read at the next one.**
  The keys are taken from the events that were held when the shelves were asked for.
- **The room is the forger's to fill for the keys they hold.** If the forger holds the key that added your devices, the
  additions that were kept first go first. That takes more
  additions than a household has devices, and each has to count before it is voided. An event's size is its signer's
  choice, though: with 2,048 names it is 64 KB, and sixteen of those fill a room.
- **Open after the first review: a key that came in by a replacement.** The root key that signed a replacement can
  later sign a rival to it with a lower hash. The replacement is then void, with all that the new key signed, and a
  switch signed by the new key is void with it. That is in the rules and not in this record, and the owner decides it.
  Until then the shelf fails in that case too: a room goes when no held event names its key, a start reads rooms only
  for keys that held events name, and a switch that rests on a kept event is not taken. Three tests in
  `Tests/BrokerCoreTests/SwitchTests.cpp` whose names begin with `Review` say what should hold, and fail.
- **Whether a store takes a suspension a second time** when it comes back from the shelf has been run against the
  tests' stand-in for the store only. The store's judge was read for it (`ObjectStoreCore/CommitJudge.cpp`): a
  suspension whose link the chain still holds goes to the place it has, and needs what it rests on, which is
  returned before it. No system test runs it.
- **Offering the shelf checks every kept signature again**, each time a switch or a replacement of a root key is
  taken. With many rooms that is much work for one small event. Not measured.
- **A forgery and the loss of every device together are not covered.** The empty machine asks a storage node, and the
  node holds the forger's log, so it refuses a permission that your replaced root key signed
  ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md#limits-of-coming-back) says the same of a contested
  identity). It would take a node that hands the key events and its shelf to a machine that showed the identity number,
  so that the switch can be prepared there. Open.
- **What the forger read stays read**, and what a device of the forger's wrote in between is void with its addition.
- **The carried switch needs an address.** A device that moved while it was void is told at its own screen.
