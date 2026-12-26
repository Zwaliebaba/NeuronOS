# ADR-148 — What a switch brings back, and how it reaches a device that is void

**Status:** the owner chose its way of deciding by root key on 2026-12-26 ("You name the stolen root key"), and the
rule it rests on for a key that a replacement brought in ([ADR-149](ADR-149-a-switch-stands-on-the-fallback-key.md)).
The rest was taken while carrying out the build plan the owner asked for (package P50, for the limit that
[ADR-078](ADR-078-the-switch-through-the-owners-door.md#limits) left to it) and is not yet reviewed by the owner.
**Built: the shelf with its marks, the switch that names it, the start of a device that is void, and the carrier. Not
built: adding a first device anew.** The page that asks the person is
[ADR-157](ADR-157-the-page-of-the-switch.md). It changes what a broker keeps of the
key-event log, so it is reviewed for security before its code is merged. Three reviews (2026-12-26) found it not
ready; what they found is closed below or stands under Limits. The state after the owner's choice is not reviewed.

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
- **A room is filled by its own key alone.** Nothing that another key or a device signed is kept in it, so whoever
  holds one root key takes no room from another.
- **What held a device leaves a mark.** A suspension is not kept, and a removal is kept as its key's event, where it
  may make way. When either was made void, and not used up as a suspension is by its lift, the room of the key that
  added the device gets a mark for that device: that it was removed or suspended, and up to four root keys behind
  it (of a removal its signer, of a suspension the key that added the device that suspended), with a flag for more.
  A mark has one size whatever was signed and however often, a room holds 4,096 of them, and they leave most of the
  room to events. A room that is full of marks holds every device in it. The mark is written whether the addition is
  kept or still in the log, and it is stored with the shelf and so outlives a start.
- **A mark holds, whoever signed what it stands for, and wherever the device's addition is.** Whether a device with
  a mark is held again is asked of the past that the switch names, and not of the log as it is, which does not say
  whose a hold is that stands now. Where the device is removed in that past, or suspended there and its mark says
  only suspended, it is a part of that past and comes back as held as it is there. Where it is not, it is left out,
  whether its addition is kept or still in the log, unless the person names it. So a stolen machine whose
  suspension a forged removal of the suspending device made void does not stay a device of yours through the
  switch, and a hold that the forger signs in its place, which the person names as not theirs, changes nothing.
  See "The person names the root keys that were not theirs" for why the key behind a mark decides nothing.
- **A device that is held in that past stays held or is left out.** A hold is lost when the device that signed it is
  left out for its mark, which no mark foresaw: the laptop that suspended a stolen machine has a mark and goes, and
  the stolen machine goes with it. So what is held in the past before any device is left out is asked about again
  after each is, four times at most; after that every device that is still asked about is left out. A hold that is
  lost because the person said that its signer's side was not theirs is their choice, as before, and
  `devicesBack` says so.
  When the four rounds run out, that leaves out every device that is held in the first past, also one that nothing
  touched: a chain of five devices, each held by the next, does it. All of them are listed, and each loses its past
  work unless the person brings it back. A device with a mark that is no device of yours in the past is not left
  out by name: the switch names its void addition among what it had seen, which brings nothing back.
- **Only the person lifts a mark.** It goes when a switch that counts names the device, which nobody makes without
  the fallback key and which this log writes only for a device that is held in its past or that it was told to
  bring back. Nothing else in the log takes a mark away.
- **Each record of a room is checked against the room's key when a start reads it.** A mark is not signed: see
  Limits.
- **A key that only a kept event names has a room too**, if that event is a replacement and lies in the room of a key
  that a held event names: sixteen such keys at most, the first that were kept. That is the key that a replacement
  brought in which was later made void, with what the owner signed with it. A start reads those rooms after the
  others.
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
  the log's and the kept ones that are left after the keys which were not theirs together are more, no kept one is
  listed and none is offered to the switch: what can't be pointed at as not yours is not brought back.
- **A switch that rests on a kept event is taken with it.** With [ADR-149](ADR-149-a-switch-stands-on-the-fallback-key.md)
  a switch may be signed by a key that a replacement brought in, and stands although that replacement was made void.
  The replacement is then on the shelf and not in the log, so taking the switch takes it from the shelf first, four
  steps deep at most, and the rules say what each is worth.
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
A device that holds it already answers and keeps nothing twice. Where the switch and what it names fill more than one
message, the switches go ahead in a message of their own, and the other end remembers what they named for the
messages that follow.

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

### The person names the root keys that were not theirs

The owner's choice of 2026-12-26, after the third review found that whoever holds one root key could make the shelf
as it was then give back nothing: by a large removal of each device, by more events than can be listed, or by many
small records that were kept with the owner's devices.

- `SwitchWish::notYourKeys` names root keys that were not the person's. No kept event that one of them signed is
  named by the switch, nor one of a key that one of them brought in by a replacement, held or kept, and so on down.
  What a thief signs with keys of their own making costs one choice, however much it is, and does not count against
  the 2,048 names. `AskEvents` takes the same keys, so that the list shows what the switch would be offered.
- `SwitchPrepared::devicesHeld` lists the kept devices that have a mark. They do not come back.
  `SwitchWish::broughtBack` names those that are to come back all the same: as devices like any other, since what
  held them is gone. The person can remove or suspend one again afterwards.
- **A mark holds also when the key behind it is named as not theirs.** The proposal had it the other way, so that a
  thief's removals would cost the person nothing. But a stolen key is also the owner's key: the removal that the
  owner signed with it before the theft looks like the thief's, and a laptop that was removed because it was lost
  would come back with every switch that names the key. So the keys in a mark are for the page to show, and only
  the person lifts a mark, device by device.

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
- **A stolen key is also your key.** Naming a key as not yours is clean for keys that the thief made. The key that
  was stolen signed your events before the theft and the thief's after it, and nothing in the log tells them apart
  (R25). Name it, and the devices that you added with it do not come back and are added anew. Do not name it, and
  you point at single events within 2,048, where the thief can still flood that key's own room and the list. The
  damage is bounded to the room of the stolen key. With both root keys stolen nothing here helps.
- **Whoever holds a root key can have you asked about every device**, by one removal of each that is then made void.
  The marks do not say which of them were yours.
- **A mark is not signed.** Whoever writes the store can drop one, and the device then comes back unheld. The store
  is this machine's own and is trusted with the shelf's being there at all.
- **The key that signed a replacement holds the room it is kept in.** After ADR-149 a switch by the key that the
  replacement brought in stands, but a device takes it only with that replacement, which it holds, keeps, or is
  handed. Whoever holds the signing key can fill its room until the replacement makes way. A device that then
  receives the switch from another device of yours gets the replacement with it. A device that has neither waits.
  The same end is reached by sixteen replacements of that key's that were kept before the owner's: only sixteen
  keys that kept events name have a room, and the owner's replaced-in key is then no key that this device knows.
- **Between the forgery and the switch a mark holds nothing.** A device whose suspension was made void is a device
  of yours in the log until the switch is made. That is the rules' answer and the same on `main`.
- **A mark is this device's own knowledge.** A device that never held the hold, or held it and never saw it count,
  has no mark, and a switch prepared there names the device. A switch that counts decides, so it lifts the mark on
  every device that takes it. A switch should be prepared on a device that saw the hold.
- **A device that was removed long ago loses its past work with a mark**, unless the person brings it back: its
  addition is then void, and with it what it signed before the cut. Where the removal itself is still kept, bringing
  the device back names both, and it is removed as it was; where it is not, the device is live. The page that asks
  the person, which is not built, has to tell the two apart.
- **ADR-149's rule is not on `main` yet.** This record is built against it. Until it is, three tests in
  `Tests/BrokerCoreTests/SwitchTests.cpp` whose names begin with `Review` fail without it, and neither they nor
  this paragraph are pushed.
- **Offering the shelf checks every kept signature again**, each time a switch or a replacement of a root key is
  taken. With many rooms that is much work for one small event. Not measured.
- **A forgery and the loss of every device together are not covered.** The empty machine asks a storage node, and the
  node holds the forger's log, so it refuses a permission that your replaced root key signed
  ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md#limits-of-coming-back) says the same of a contested
  identity). It would take a node that hands the key events and its shelf to a machine that showed the identity number,
  so that the switch can be prepared there. Open.
- **What the forger read stays read**, and what a device of the forger's wrote in between is void with its addition.
- **The carried switch needs an address.** A device that moved while it was void is told at its own screen.
