# ADR-033 — Frontiers in layers, so that a flood never blocks the event that ends it

**Status:** chosen by the owner on 2026-12-22 ("Frontiers in layers"). The text grew in three revisions as the
identity broker, the encodings and the harness each showed a version wrong; **the section "Third revision" is what
holds**, and the earlier sections are kept for the reasons they give. It changes what a key event says it had seen,
which is part of the encoding of [ADR-043](ADR-043-the-canonical-encodings.md), so it goes in before the first
record is kept.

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

## Revised after the identity broker's review

The broker's review found four faults in the first draft above. The layering stands. These parts change, and until
they are worked through with the harness this ADR is a direction and not yet a rule.

1. **A position is a frontier of layers 0 to 2.** Tokens, hosting decisions, changes and calls cite a log position.
   If a position could name suspensions, a change signed during a flood would cite flood events and could never be
   judged once they are gone. Who is a device of yours is decided in layers 0 to 2 alone, so a position needs no
   more. That is an encoding change to all four records.
2. **Nothing is void for good.** A removal that counts can become void later, by a switch or a contest, and what it
   had voided is then back. So what is left out of a layer is a function of the events held and of nothing else, a
   device that deleted such an event takes it again when sync offers it, and an event that an accepted event cites
   is always fetched and kept. Honest signers cite only events that count for them when they sign, so a flood that
   was already void when it arrived is cited by nothing.
3. **A full layer takes no more events. It does not suspend everybody.** The first draft's "every device counts as
   suspended" would have cut the devices off from the removal that ends the flood. Instead a layer at its ceiling
   refuses further events of that layer at the door, and the layers above are untouched, so the remedy still
   travels. The thief can then keep a suspension of the stolen device from arriving, and the answer to that is the
   removal. Key events are synchronized with every device that is yours and not removed, suspended or not: a
   suspended device has to be able to learn of its lift.
4. **Suspensions are bounded by what they mean, not by a count of events.** A suspension is an item on its signer's
   chain and has a number. For each signer and each device it suspends, only the strictest suspension that no lift
   covers is live: the lowest cut, then the lower hash. A lift names a signer, the device and a chain number, and
   ends every suspension up to it. A removal voids every suspension of the device above the number it names, which is
   0 unless you keep some. A flood can only tighten a suspension that the device could have signed anyway, the live
   set is at most one for each pair of devices, and no list of hashes is needed in layer 3.
5. **Deleting needs a call the store does not have, and a rule for sync**, which point 2 gives: offered again, an
   event is taken if the function of point 2 does not leave it out.

What is still open: whether point 4's ordering can be turned by a signer that forks its chain, the same bound for
layer 2, where a list of hashes is still needed and may be long, and how many void events that honest events did
cite a device has to keep. The harness has to answer these before the rule is fixed.

## Second revision: split by what an event rests on

The encodings' review (`ADR-033-answer-from-encodings.md` beside this file in the project's files) showed that a
frontier limited to its own layer still strands honest events: an honest suspension signed during a flood of
suspensions cites the flood, and is never judged once the flood is deleted. It proposed a different split, and
after trying to break it the rules take it. **This section replaces the two lists of the Decision above.**

- **Rests on**: the events the signer's authority comes from, and nothing else. For a device, the event that added
  it. For a root key, the inception, switch or replacement that made it one, and for a switch also the event that
  committed to the fallback key. At most 16 names. An event is judged once these are held, and by rule 4 it is void
  if one of them is.
- **Had seen**: everything else the signer says it had seen, by name, at most 2,048. It reaches nothing further:
  having seen an event is not having seen what that event had seen. A name that is not held is not there.

What follows from it, each to be shown by the harness:

1. **Only something an event's authority rests on can leave it waiting**, and if that is void the event is void.
   So leaving out what is void strands nothing that is live, and a flood is never in a first list, because no honest
   authority rests on it.
2. **An event's past is what it names, not what those reach.** Its authority is judged from the events it rests on
   and the events it had seen, as a log of their own. Leaving an event out of the list is the same as not having seen
   it, which is what a back-dated event could always claim, so nothing is gained by it.
3. **Whoever acts on something names what is to survive.** A removal, a replacement of a root key and a switch void
   what they do not name, of the device or key they act against. A lift and an acceptance of held work change only
   the cuts they name. The four layers stay as the order of judging and for the ceilings: 512 live events in each of
   layers 1 to 3, and a full layer takes no more of its own.
4. **A position** in a change, certificate, token, hosting decision, call or epoch record is a list of names of the
   same two kinds: the addition its signer's membership rests on, and what the rule that reads it needs. Admission
   needs the lift a device resumes after and nothing else. An epoch record names the withdrawals it had seen. No
   position names a suspension.
5. **The price** is that seeing is no longer passed on: an event that is to count as having seen many events names
   them all, so a log can grow with the square of its length, 8 MiB for a full layer at worst.

Points 2, 4 and 5 of the first revision stand. Its points 1 and 3 are replaced by 4 and 3 here.

## Third revision: what the judge and the harness made of it

The judge for this shape is written (`Rules/KeyEventLog.cpp`) and the harness runs it against every log of the
household plus three events, where each event names any set of the earlier ones. **Where this section differs from
the two before it, this one holds.** The harness forced six changes, each with an ordering that broke the version
before.

1. **Authority comes from what an event rests on, and from nothing it only names.** A name may be missing, so if a
   name could take authority away, two holders of which one had dropped the named event judged differently: one saw
   a contest and the other did not. What an event had seen now does one thing only: it protects the named event from
   being voided by this one.
2. **Having seen an event is not having seen what it rests on.** The second revision said it was. Then dropping a
   void event changed what another event had seen. The past of an event is what it rests on, all the way down, and
   the names it gives, each for itself.
3. **After a switch means resting on it.** Naming a switch proves nothing: anyone who has seen it can name it. A
   switch that counts voids every root-key event it does not name and that does not rest on it, a later switch
   included. Two switches of which neither names the other or rests on it are contradictory, as before. A switch
   that names the contradictory ones and rests on the commitment before them ends the contest, as before.
4. **Two replacements of one root key**: the one that names the other was signed knowing the key was gone, and is
   void. Of two that do not name each other the lower hash stands, as before. *Changed by
   [ADR-151](ADR-151-one-answer-for-the-replacements-of-a-root-key.md): the lower hash stands whatever either names.
   With this point as it was, three replacements could each be void beside the next.*
5. **A replacement stays in force while the identity is contested**, like a removal of a device (ADR-032, finding 1).
   A replacement voids what it does not name, so without this a removed key that contests the identity brought back
   every device that a later replacement had left out. The root keys stay as they are; only the voiding is kept.
6. **What a remaining event rests on is not dropped**, void or not. Otherwise the event waits for ever.

### The fields

- A root-signed event carries **rests on** (at most 16 names) and **had seen** (at most 2,048). A suspension and the
  inception carry neither: a suspension rests on the additions of its signer and its subject, which it names already.
  What goes in **rests on**: the event that made the signing key a root key; for a switch the event that committed to
  the fallback key; for a replacement the event that made the removed key a root key; the addition of every device
  the event names; for the naming of an heir the removals and namings that show nobody decides for the device.
- **Had seen** never names a suspension. A removal carries **keeps**: the suspensions the removed device signed that
  stay, by hash, none by default. A lift and an acceptance of held work carry **reaches**: pairs of a signing device
  and a number, and they reach every suspension of their subject that this device signed up to that number.
- A suspension carries a **number**: its signer's count of what it has signed. It is a claim. A device that forks or
  is put back and signs a lower number again finds that suspension ended by a lift that reached past it, which
  costs only the device that did it. Rule 5 of Identity.md is unchanged for a device that counts upwards.
- **A position** in a signed item is a list of names and nothing those reach. Admission reads the certificate's
  position for the lift (work resumes under a working key whose certificate names the lift; the item's own position
  is not needed for that, because nothing is signed under a key before the key is certified), and the item's
  position for a device that names its own removal. The decided order reads the item's position for the event that
  made its signer an heir. An epoch record's position names the withdrawals. Nothing reads a position in a call or a
  token.

- **Who fills the lists.** `Rules::ListsFor` writes them from what the signer holds, and every maker of key events
  uses it: the fixture tool in the first stage, and whatever signs key events later. It names everything the signer
  holds, so an honest event voids nothing its signer knew of, and it keeps no suspension unless told to.
- **A name that is not held is not there, in a position too.** The rules only ever ask whether a position names an
  event that is in the log, so a name of a dropped event changes no answer. It follows that an item can count and
  stop counting: an item that names its signer's removal is admitted by a holder that does not have the removal, and
  refused once it has. Admission is judged again when the log changes, so every holder ends with the same answer,
  and only a device that signed after its own removal loses by it. A lift or the naming of an heir that has not
  arrived leaves the work held, not refused, and it is admitted when the event arrives.

### Ceilings

Layer 0 (inception and switches) 32 events, layers 1 to 3 (replacements; other root-key events; suspensions) 512
each. A layer over its ceiling is not judged, nor is what rests on it; the layers above it are. One device has at
most 64 suspensions in force: of more, those with the lowest numbers count and the rest are surplus, so every
holder keeps the same ones. A stolen device therefore cannot fill the layer of suspensions on its own, and another
device can still suspend it.

### What can be left out

The judgment marks each event that can be dropped: one nobody had the authority to sign, a void or surplus
suspension, and a root-key event that is void because an event that counts voids it or because what it rests on is
dropped. Void by contest alone is kept, since the contest is known by it. A replacement of a root key that another
replacement voids is kept too ([ADR-151](ADR-151-one-answer-for-the-replacements-of-a-root-key.md)): dropped, it
left holders that ended with different root keys. A holder drops what is marked, keeps an
event that waits for what it rests on, and takes a dropped event again when it is offered and would then not be
marked. The harness checks that such holders, offered the same events in three different orders and all at once,
end with the same judged events, and that those say the same about the root keys, the contest, every device and
every heir as the whole log does.

- An epoch record's position has to hold every withdrawal in force, and the layer ceilings allow 1,024 of those
  (512 replacements of a root key, 512 removals and rotations), while a position in the encoding holds 256 names.
  `Rules::WithdrawalsSeen` writes the position. So an epoch record has a ceiling of its own of 1,024 names
  ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)). With 256, every write past that count
  would start a new epoch.

### What was run

84 tests under clang 23 with the address and undefined-behaviour sanitizers. The harness at depth 3 with the holders
checked at every depth: 111,768 and 177,212 logs. The same again with every event resting on every event that claims
to have made its key a root key, void or not, which is what a made-up event may do. By hand at depth 4, with the
holders checked up to depth 3: 21,345,432 and 39,515,196 logs, none failed, in 25 minutes. That run was made before
the last changes (the surplus set aside before judging, `Rules::ListsFor`, the holder as it is built), which were run
again at depth 3.

### As it is built in the services

- **The encoding** (ADR-043) carries the two lists, a lift's and an acceptance's reaches and a removal's kept
  suspensions. A token and a call carry no position. A position in what a device signs never names the event that
  added the device.
- **The broker** (`BrokerCore/KeyLog`) takes an event once what it rests on is held and its layer has room. It judges,
  and forgets what the rules leave out, round after round until nothing more goes. An event that is spent on arrival
  is answered *spent* and never reaches the store. One that never had authority by what it rests on is *refused*. An
  event that was held and is left out by a later one is named to the store in a `DropKeyEvents` commit, after the
  events taken since, and again after the next events if the store did not hold those yet; at a start the broker
  names what it finds spent in what the store gave it. A flood from one signer in one call does not pass its layer's
  ceiling: when a layer is full the broker judges once, which empties it of what is spent, before it answers *not
  yet*. `KeyLog::WithLists` writes the lists of an event a root key is about to sign, from `Rules::ListsFor`.
- **Membership at a position** is whether the device is yours and the position does not name its own removal. A name
  that is not held is not there, so no item waits for an event that was dropped. An item a device signs cites the
  events that made it an heir (`KeyLog::PositionOf`), and a certificate the lifts it was made after.
- **The store** keeps for each key event what it rests on, refuses to drop an event that a kept one rests on, and
  takes a suspension only where the events that added its signer and the device it suspends are held. **Sync** asks
  by name for what a waiting event rests on, and starts its lists over when the store commits a key event that is no
  suspension (ADR-062, ADR-063).
- **The fixture tool** writes its three events as `Rules::ListsFor` gives them, which its test checks.

Run with all of it on Linux under g++ 13 with stand-ins for the test framework: the suites of the encodings, the
rules, the broker, the store with sync, the fixture tool, the runtime service and the session, and the system tests
with two whole installations on the simulated platform, the crash runs among them. Among the broker's tests: 80
suspensions by one device, of which 64 are kept and all go with the device's removal; a full layer of events by one
root key, which leaves room for that key's replacement and is empty after it; and a replaced root key that goes on
signing, of which nothing is kept in the layer below its replacement, while its own replacements of the other key
are kept and contest the identity, up to what their layer holds.

### Limits found and left

- The number of a suspension is its signer's claim, so the 64 that stay are the signer's to choose. A stolen device
  that counts downwards pushes one of its own suspensions out with each new one: every holder checks, judges, writes
  and drops again, and who is suspended moves back and forth, until the device is removed, which the layer above
  always admits. A store may limit how many events of one signer it takes in a period. That limit answers "not yet"
  and never "refused", so that holders still end with the same events.
- A stolen device can sign a suspension with a number near the top. The lift that ends it reaches that far, so every
  suspension the device signs after it is back in your hands is ended already. The broker says so when it signs such
  a lift, and advises removing the device and adding it again.
- The 64 are counted before anything is judged, over every suspension of the signer that is given, void ones
  included. A void one is dropped, and what it kept out is taken when it is offered again.
- More events than every layer full are not judged at all (1,568). Whoever feeds the judge gives it one signer's
  suspensions 64 at a time at most.
- Sync lists key events by place, and a list that only grows (ADR-062). So a store that drops an event it had listed
  keeps the event's name at its place and drops the body. An event that is spent when it arrives is never listed:
  the broker answers that it is refused as the log stands, and sync asks again for it only after the log has
  changed. A device that makes its own suspensions push each other out leaves one name for each, which the limit on
  events of one signer in a period keeps small. Sync's thread owns how this is written into ADR-062.
- A dropped event can count again, when what voided it is voided in turn. Its name is still listed, so no peer
  offers it by itself. The holder that is built does two things, and the harness checks that it ends with the same
  events as a holder that is offered everything for ever. It remembers what it judged and dropped, and asks its
  peers for those again only when it newly takes an event a root key signed: a suspension brings nothing back, and
  a round for each suspension of a flood would cost the square of the flood. And when an event it is offered has to
  wait, it asks once more for what that event rests on, remembered or not, because a void event stays when something
  that stays rests on it. Without that second rule the harness found a removal that waited for ever for the
  addition of the device it removes. A dropped suspension keeps its entry on its signer's chain, so it costs about
  a hundred bytes on disk and not thirty-two.
- A removal by omission is not a removal: a replacement that leaves a device's addition unnamed voids it, and while
  a contest lasts that is kept, but a switch that names the addition brings the device back. The broker removes a
  device with a removal.
- A lifted suspension stays an event, and counts toward its signer's 64. A device that suspends and is lifted 64
  times suspends nothing more until a root key removes and adds it again.
- An event that waits is kept by its holder. Anyone can sign an event that rests on something that does not exist,
  so the store bounds what it keeps waiting, for each key the log knows.
- A device whose addition was dropped is unknown, and its work is undecided and no longer refused.

## What this asks of others

- **Encodings (ADR-043):** a key event carries the second list, and the frontier rule is part of a valid event.
- **The identity broker:** it writes an event's lists, names nothing of the target when it removes a device or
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
