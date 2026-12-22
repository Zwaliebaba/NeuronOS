# ADR-033 — Frontiers in layers, so that a flood never blocks the event that ends it

**Status:** proposed, not yet reviewed by the owner and not yet implemented. It changes what a key event says it had
seen, which is part of the encoding of [ADR-043](ADR-043-the-canonical-encodings.md), so it is settled before the
first record is kept. Two tests in `RulesTests` show the fault as the rules stand.

## Context

The key-event log has a ceiling of 512 events (R16), and `JudgeLog` refuses a log above it. Anyone who can sign
events that the log must keep can therefore stop the log being judged at all.

1. **A stolen, unlocked device** signs suspensions up to the ceiling. Its own removal is then one event too many
   (`FindingAStolenDeviceFillsTheLogAndBlocksItsOwnRemoval`). Found by the identity broker's work.
2. **A root key that was removed and has leaked** signs device additions, or replacements of the other root key, from
   the old past. Each is authorized by its own past and void by rule 3, and each stays in the log, because whether it
   is void can change. At the ceiling even the switch to the fallback key is refused
   (`FindingARemovedRootKeyFillsTheLogAndBlocksTheSwitch`).

The first idea was to judge the events that rest on root authority first, under their own ceiling, and the
suspensions afterwards. It is not enough, for two reasons.

- **Honest events cite the flood.** Every event lists the frontier its signer had seen. An honest removal signed
  after the flood names flood events in its frontier, and an event whose past is not held is not judged. So the flood
  cannot be left out of the judgment, and no device may delete it, however dead it is.
- **The layer above floods in the same way**, as case 2 shows. Whatever is judged first needs its own protection.

Refusing events at the door does not solve it either. A store may refuse an event that its own past does not
authorize, because that never changes, and it should. It may not refuse a void event, and it may not keep "the first
N of a signer", because devices would keep different ones and then fail to judge each other's later events.

## Decision

**Key events are in four layers, and an event's frontier names only events of its own layer or a layer above.**

| Layer | Events | Who can flood it | What ends the flood |
|---|---|---|---|
| 0 | Inception, switch | Only who holds the fallback key | Nothing: the accepted limit of [Identity.md](../Identity.md#the-fallback-key) |
| 1 | Replace a root key | A root key, a removed one included | A switch |
| 2 | Every other event that rests on root authority | A root key, a removed one included | Replacing the key, or a switch |
| 3 | Suspension | A device | Removing the device |

An event says what it had seen in two lists.

- **Its frontier**, as today, but only of events in its own layer or above. The past of an event is what its frontier
  reaches, and an event is judged once that past is held. Nothing in a lower layer is ever in it.
- **What else it had seen**: events of lower layers, by hash, with a small ceiling. This list reaches nothing further.
  An event named there that a device does not hold is simply not there. "Had seen" then means: in the past, or in
  this list of the event or of an event in its past.

So rule 3 for a device reads: a removal voids every suspension the device signed that the removal does not name.
A lift ends the suspensions it names. A switch voids every event of layers 1 and 2 that it does not name and that
had not seen it, and a replacement of a root key voids every layer-2 event of the removed key that it does not name.
The default is to name nothing from the device or key one is acting against, which is what clears a flood.

**Each layer is judged from the layers above it and has its own ceiling.** Before a layer is counted, the events in
it that the layers above have made void for good are left out: suspensions by a device whose removal is in force and
does not name them, layer-2 events of a key whose replacement counts and does not name them, layer-1 and layer-2
events that a standing switch voids. What is left out is not in the result at all, and a device may delete it,
because nothing can cite it.

**A layer that is still over its ceiling fails closed, and only that layer.** With too many live suspensions every
device counts as suspended. With too many live layer-2 events none of them counts. With too many replacements the
identity is contested. The layers above are judged as always, so the event that ends the flood always gets through.

**A switch is judged in layer 0 alone.** It needs the committed fallback key and a key that an inception or switch
in its past made a root key, or that a replacement it names added, followed back to such a key. Whether that
replacement is void today is not asked. This gives nothing away: with the fallback key and any key that was once a
root key, a switch from an older past is already possible, and Identity.md accepts that.

**A store refuses at the door** every event its own past does not authorize, and every event whose frontier names a
lower layer.

## What this asks of others

- **Encodings (ADR-043):** a key event carries the second list, and the frontier rule is part of a valid event.
- **The identity broker:** it makes frontiers by layer, names nothing of the target when it removes a device or
  replaces a key unless you choose to keep something, refuses at the door, and deletes what the result leaves out.
- **The rules:** `KeyEvent` gains the second list, `JudgeLog` judges by layer, and the harness enumerates both lists
  and floods each layer past its ceiling, checking that the layer above still judges and that the remedy clears it.

## What this forecloses

"Had seen" no longer comes for free from one frontier: an event that is to survive a removal, a lift or a switch has
to be named. A suspension or a root event that nobody named, and whose signer was then removed, is gone for good and
is not kept as history.

## Not solved

Whoever holds the fallback key can flood layer 0. A flood below the ceiling still costs every device the work of
judging it until the remedy is signed. And the ceilings themselves, 512 for layers 1 to 3 and a smaller one for layer
0, are numbers to settle with the encodings.
