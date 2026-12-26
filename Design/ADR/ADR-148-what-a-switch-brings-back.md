# ADR-148 — What a switch brings back, and how it reaches a device that is void

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-26
(package P50, for the limit that [ADR-078](ADR-078-the-switch-through-the-owners-door.md#limits) left to it). **Nothing
of it is built yet.** It changes what a broker keeps of the key-event log, so it is reviewed for security before its
code is merged.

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
until then, and that rests on root authority, the broker keeps the signed record. It does so for an event that an
event which counts or is kept voids, and for one that rests on such an event. It does not for an event that nobody had
the authority to sign, for one that was void when it arrived, for a suspension or for a surplus event: none of these
ever counted here, or nothing rests on them.

- **The shelf is no part of the log.** The rules are not given it, sync does not list it, and nothing is allowed or
  refused by it. A name on the shelf is a name that is not held (rule 3).
- **It is kept values of the broker**, number 18: one for each root key that signed something on the shelf, named by
  18 and that key's name. A store has an entry that drops key events alone in its commit
  (`Encoding/StoreRecord.h`), so the shelf is written first and the events are dropped after. A power cut leaves an
  event in the log, on the shelf or in both, and never in neither. One that is in both is the log's.
- **Each root key has room of its own**, which is one kept value: 1 MiB (`KEPT_BYTES_MAX`). Only whoever holds a key
  can use its room up. A forger who makes events count and voids them again fills the room of the keys they hold and
  of none of yours. When a key's room is full, the event that was kept first goes. An addition of a device is about 200
  bytes and the names of what its signer had seen, 32 bytes each, so a household's additions fit many times over.
- **The shelves together have a ceiling that follows from the log's** (AGENTS.md R16). A key gets a shelf only while an
  event that is held names it as a root key, and the log holds 32 switches and 512 replacements. With the two of the inception and two for each switch that is 578 keys at most,
  and so 578 MiB, for whoever holds a root key and signs five hundred events to get there. The log itself lets the
  same person store 400 MiB. Each shelf is read when the broker starts.
- **An event leaves the shelf** when it is taken into the log again, and when a switch that counts on this device does
  not name it: from then on no later switch can name it either, since a switch rests on the one before.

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
- **What the person said is not theirs comes back in no way.** An event on the shelf that rests on an event of
  `notYours` is not offered. A device that the forger added and then voided themselves is therefore not brought back.
- **A switch names 2,048 events** (`HAD_SEEN_CEILING`). The log's events go first, then the shelf's additions of
  devices, then the rest of the shelf. The preview says how many were left out.
- **Taking the switch takes the named records too**, in one commit with the switch: the records are added, then the
  switch, and the log is judged once. The device that made the switch is a device of yours again when its own addition
  was among them. Its signer opens as before, since the log names the device by the same event.

### A switch is carried to the devices it brought back

A device that was brought back does not know it. In its own log it is still no device, so it dials nobody and answers
nobody.

**A device that holds a switch hands it to every device that the switch brought back**, as a lift is handed to a
lifted device ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md), `BrokerCore/LiftCarrier.h`). It dials the device as a peer
of a kind of its own, `Switched`, number 10. It sends the switch, the records that the switch names from its shelf, and
what they rest on. Nothing else is sent and nothing is taken.

- **The other end knows the caller from its own shelf.** A device that is void accepts a peer of this kind only from a
  machine whose addition is on its shelf, by the keys that addition names. Without a shelf entry it answers nobody, as
  today.
- **What arrives is key events and nothing else**, within the ceilings of a carried lift. Each is checked as every key
  event is, and judged from the log alone (R25). A caller that is not what it seems can make the device read events,
  and can make it believe nothing.
- **The device then offers its own shelf again**, by the rule above, and is a device of yours once its addition counts.
  It makes a new working key and starts again, as a lifted device does.
- **It is tried again**, further apart each time, for as long as the device has not been heard as a device.
- **A storage node is not void**: it has no identity and serves the machines on its list
  ([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)). It takes the switch from a device as it takes any key
  event. Whether it then asks for the records it had dropped is tested when this is built, and written here.

### Adding a first device anew is the last resort

Where nothing was kept, an identity can still have root keys and no device: the shelf was full, the store was written
on another machine, or every device was removed on purpose. For that, a root key signs the addition of the machine at
hand, on that machine, as the last step of coming back does (`BrokerCore/Adopting.h`). It is built with the first
device of a new identity (P60), which needs the same step. The device is new and holds no work of the old ones.

## What this forecloses

- A log that holds only what counts. The broker now keeps records that count for nothing, within the room above.
- A switch whose preview needs the log alone.
- A void machine that answers no dial at all. It answers one kind of peer, from machines it once knew, for key events.

## Limits

- **The shelf holds what counted on this device.** An addition that this device never held, or that it dropped before
  this was built, is not on it. Another device's shelf may hold it, and the carried switch brings it.
- **The room is the forger's to fill for the keys they hold.** If the forger holds the key that added your devices, the
  additions that were kept first go first. With 128 for each key that takes more devices than anyone has.
- **A forgery and the loss of every device together are not covered.** The empty machine asks a storage node, and the
  node holds the forger's log, so it refuses a permission that your replaced root key signed
  ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md#limits-of-coming-back) says the same of a contested
  identity). It would take a node that hands the key events and its shelf to a machine that showed the identity number,
  so that the switch can be prepared there. Open.
- **What the forger read stays read**, and what a device of the forger's wrote in between is void with its addition.
- **The carried switch needs an address.** A device that moved while it was void is told at its own screen.
