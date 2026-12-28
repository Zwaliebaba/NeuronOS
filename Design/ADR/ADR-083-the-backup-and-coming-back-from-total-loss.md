# ADR-083 — The backup, and coming back from total loss

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23.
Its first part is about how a backup is written, the second about coming back. Where it says that a link has no kind
yet, [ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md) has given it one. Where it says that this was built on
Linux only, CI has since built it with MSVC and run it on Windows, between installations on one machine.

## Context

ADR-082 says what a storage node is and who may use it. This says what a home device puts there, in which order, and
what it promises about it. Three things shape it.

- A node may lie, lose things, or be days behind. A recovery must be able to tell a whole backup from half of one, and
  a new one from an old one, without trusting the node.
- A device may be cut off (suspended or removed) while it still has its keys. What it writes after the cut must not
  count, in a backup as little as anywhere else.
- A backup is made over and over. Sending everything each time would not do for large content.

## Decision

### What a backup is made of

**Everything on a node is under the name it has everywhere, or is a backup record that such names are found
through.** A chunk, a manifest of chunks, an app's component, an epoch record, a key grant and a change are stored
under the hash they have in the store, as the bytes they are there. So a recovery can ask for one of them by its
name, as one store asks another. A backup record (`Encoding/BackupRecords.h`, hash kind 47) is one of:

- a certificate, a token, a hosting decision, an approval or a withdrawal
  ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)), with its signatures;
- a list that says, in the order the store holds them, which record each of those is in;
- a stretch of a device's signing chain, of at most 1,024 items, **ending at a link the device signed**, with that
  signature and, for each link, with the kind that is in it and how the device held the item: not, whole or without content
  ([ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md), [ADR-130](ADR-130-old-versions-go-after-a-time.md)). It is what one store hands
  another in a sync, kept as a record. The same line, the same signatures and the same items held give the same records at
  every backup, so only the last stretch is new, and one of which an old version went;
- a list of at most 64 key events, each with the signatures the device held it with; all of them together have at
  most 8 MiB. **Every key event the device holds goes this way** as far as there is room, in the order of their names,
  so that the same events make the same records. The suspensions always go: their signer cannot choose their size, and all a log has
  room for fit. Then goes what they rest on, and then the other events, of each the smallest first, and what finds no
  room is left out. A node leaves suspensions out of its log
  ([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)), and a stretch holds only their names. And a node's log
  drops what a later event makes void, with what only a suspension had kept in it. A machine that comes back can say
  that an event is void only if it is shown the event. Until 2026-12-27 these lists held the suspensions alone; the
  record is the same, and is still called `BackedSuspensions` in the code;
- a **backup manifest**: which device made it, its number in that device's line of manifests, the manifest before, the
  time, the lists of credentials and of suspensions, for every chain its end and the names of its stretches, the heads
  of every object as the device knew them, and the key events it held that no other rests on.

Links at the end of a chain that no signature held here covers yet are in no stretch. They are nobody's until one is,
and wait for the next backup.

The key events are handed to the node as key events, which it judges as a device would (ADR-082). A key event that
reached the store after they were read is on no node, so a backup whose store names one at the end is given up, and tried
again soon (`BackupTrouble::Changing`).

**The store lists what it holds; the broker sends it.** The store answers one question, part by part and without
keeping anything between the parts (call 17, `ObjectStoreCore/BackupReading`). The broker asks the node which of a
part's names it has, sends what it has not, and goes on. So every backup is a comparison with what the node holds, and
one that was cut off is simply made again.

### A manifest promises only what was read back

**Nothing counts as stored until the node has given every byte of it back.** That holds once for each item, when it is
sent, and not once for each backup: what a node says it already has is not read again. The order of one backup:

1. The key events, to the backup node and (those of the root keys) to the checkpoint node.
2. Every item and record the node does not have: sent, read back, compared.
3. The manifest is signed. Then it is sent and read back.
4. The **head** (hash kind 48) is sent to the backup node and read back, and last to the checkpoint node.

A head names its manifest; a recovery begins at heads. So a manifest that is on a node says that everything it names
was there when it was written, and a head that is on the checkpoint node names a manifest that was on the backup node.
A node that changes or loses bytes gets no manifest, and the device says "damaged" (`BackupTrouble`).

What it does not promise: that the node still has it. Only reading it back at a recovery, or at a later check, says
that. A later backup does not ask again after what it saw the node have, in the same run of the broker.

### A manifest is a link of its device's signing chain

**The manifest takes the next number of the device's own signing chain, and the head carries the working key's
signature over that link.** The link is of the kind *backup manifest* ([ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md)),
so an heir's start passes over it. It is committed in the store in one step with the device's note of its last manifest
(broker kept value 8), before it is sent.

- A cut names a link of the chain. A manifest above the cut is the cut-off device's word after it was cut off, and a
  recovery passes over it by the same rule as over its changes. A removed laptop that numbers its manifest very high
  gains nothing: the number that counts is the chain's, and the chain is cut.
- Two home devices that backed up apart both have a head. Neither replaces the other; a recovery takes the heads of
  all of them together.
- A number is never used twice. If the power goes after the commit and before the sending, the manifest is nowhere
  but the number is spent: the next manifest follows, and its "manifest before" names one that no node has. That gap
  is harmless and a recovery must not take it for a loss.

### Which nodes, and when

**A home device has at most one backup node and one checkpoint node**, named at its screen (ADR-082), kept in broker
kept value 8, and told to no other device. Naming a node of a role replaces the one before. A device that is not a
home device names none. A backup is made a minute after the broker starts, every hour after one that ended well,
five minutes after one that did not, and when the person asks.

### What the screen is told

The desk answers how the backup stands (`BackupState`): which nodes are named; whether there is none, none was made
yet, one is being made, the last one failed and why (not reachable, refused, full, damaged, too large, the store
failed), or it is done; and the number and time of the last one that was whole. The time is kept in the store, so it
is right after a restart. If the note of it is lost in a power cut, the screen shows the backup before as the last:
older than it is, never newer.

A backup does **not** hold: intents that are being served, records of activations, and drafts that were not written.
Whoever shows "backed up" must not say it of those.

### Coming back

*Not yet reviewed by the owner.*

Every device is lost. The person has a root key, and what they wrote down: the number of the identity, and each
storage node's address and number ([ADR-131](ADR-131-introducing-a-storage-node.md), which replaced naming the identity
and the nodes' keys in full).

**A machine without an identity becomes a device again** (`BrokerCore/Recovering.h`). At its backup desk the person
types the numbers and the addresses. The machine finds each node, is told the identity's name and its root keys by a
node it showed the identity number to, and writes one permission to read for each node (ADR-082):
for its own keys, at that node, for three days. The root key signs them somewhere else. With them the machine reads
the identity's key events at the nodes and judges them by the identity's name alone, so a node can hold events back
and can add none. It then writes the event that adds its own keys as a home device, the root key signs that too, and
the machine keeps the log, its keys as a device's and a note of where the backup is, in the way a machine that joins
by a code does (`BrokerCore/Adopting.h`, which is the joiner's last steps in a file of their own). Nothing is durable
before that last step: a power cut loses a conversation. The last step is commits in parts, and one that was cut short
is begun again from the start and skips what the store holds.

**The device only reads until the backup is judged** (`BrokerCore/Restoring.h`). While the note says so, it asks no
device and answers none, the runtime's writes and sends are refused, its view of the log is never fresh, and it makes
no backup of its own. The flag is read before the broker serves anything, and it changes only after the store has
kept the new note.

**The backup of a lost device answers as that device's store would.** The new device's object store runs its rounds of
sync as with any device (ADR-062). The broker, asked to carry a message to a lost device, answers it from what the
node holds: the key events from the node's log and, those the node's log lacks, from the lists the manifest names, the
credentials from their lists,
the chains from the stretches the manifest names, changes and items under their own names. So recovery takes nothing
that sync would not take. Every key event, credential and stretch goes through the broker's own checks, and every item
is held against its hash by the store. This is why the broker now reads sync messages, which it otherwise carries
unread: `BrokerCore` depends on `Sync` (`Build/CheckProjectFiles.py`).

The manifest's own link is the last thing a chain gets: it follows the end of the device's chain as the manifest
names it, and the head is the device's signature over it. So a backup is given up, and tried again soon, if the
device wrote between the store's listing and the manifest (`BackupTrouble::Changing`).

**What is judged.**

- *Whose it is.* A manifest counts once its link is on its device's chain as the broker took the chain. Heads are
  tried from the newest down. A head above a cut of its device is passed over: what a removed or suspended device
  signed above its cut is not read. That is why a removed laptop with a high number does not make the backup look
  old. **A removal is a root key's word and a suspension is any device's**, so what is passed over for a suspension
  alone is never passed over silently: while a device that is suspended and not removed has a head above its cut, on
  either node, the verdict is unknown, and the recovery's state names that device (`RecoveryState::suspended`). A
  stolen laptop that suspends the others below their backups does not get its own backup called verified. The
  person lifts the suspension, removes the device, or goes on. After a lift while the device still reads, the heads that
  were passed over are tried again, from the newest.
- *Whole.* The store is asked whether it holds every change with what it leads to, every key event and every
  credential that the manifests name (`AskBackupHeld`). A chain's links alone do not say so: a store holds links
  whose items it lacks. A version that the store holds without content counts only where the backup says so of it too,
  and of at most 65,536 versions over all backups
  ([ADR-130](ADR-130-old-versions-go-after-a-time.md)).
  A suspension that a removal ended is not asked for, though an older backup names it: a removal in force ends every
  suspension its device signed but those it keeps, and no store holds them after that. One that this device's log has no
  room or no certificate for stays missing.
  **An event that this device's own log leaves out as void is not asked for either.** A switch, a removal or the
  replacement of a root key makes void what it had not seen, and from then on no log holds that, while a backup from
  before still names it. The broker judges its log with the event as the backup carries it, and with what the event
  rests on that the backup carries and the log does not hold (`KeyLog::IsVoidWith`). Only an event that the rules
  then call void and leave out is passed over. One that is not carried, one that rests on an event that is neither
  held nor carried, one that finds no room, and one that the rules keep stay asked for: a suspension of a device that
  a switch left out counts, and is kept with the addition it rests on, so that a device that a later switch brings
  back comes back suspended. Nothing is passed over because a node did not give it. If the log has other events when
  the store answers than when the question was put, the answer is not used and the question is put again. And what
  was passed over was void in the log of then: when the log has changed since a backup was found held with something
  passed over, the whole backup is asked about anew, also where it was whole.
- *New.* Every head on the checkpoint node is looked at. One that is a link of a chain that came back is covered, if
  that device's own backup, this one or a later one, is whole. The chain alone may have come from a stolen device's
  backup, which says of what it likes that it was not held. Without the device's own backup the verdict is unknown.
  One beyond the chain, signed by a working key of its device: a later backup that is not here.

| What was found | Verdict | The device |
|---|---|---|
| every backup whole, every checkpoint head covered, at least one | verified | may write |
| a signed checkpoint head beyond what came back | stale | reads only |
| a head, a manifest or something a manifest names is missing or is not what its name says | incomplete | reads only |
| the checkpoint did not answer, holds nothing that counts, or holds a head that can't be checked | unknown | reads only |
| the checkpoint lists a head and can't give it, or gives other bytes | unknown | reads only |
| the checkpoint holds a head of a device that the log that came back does not know | unknown | reads only |
| a node's list of heads is longer than is read | unknown | reads only |
| a device that is suspended and not removed has a head above its suspension | unknown | reads only |

Two devices that backed up apart both count: each has its own heads, each backup answers as its own device, and the
store takes the union as it does from two devices. Anything but verified stays read-only, over power cuts too, until
the person says at the desk to go on from the backup as it is (`AskContinueFromBackup`). Nothing else ends it.

**The lost devices are removed afterwards**, by the person, at the identity desk as any device is (ADR-076), with the
new device as heir. The recovery's state lists them. A lost device that turns up later is then a removed device.

### Limits of coming back

- A contested identity is not served: the permission the machine writes names no fallback key (ADR-082), so a node
  refuses it. The person would need the fallback key beside the root key.
- **The recovery key was not built with this.** It is since [ADR-136](ADR-136-the-locked-recovery-key.md), but for its
  rotation. When this was written, nothing in the product made, locked, backed up or unlocked its private half, so a
  recovery brought back every change, item and key event, and the new device could open nothing that was encrypted for
  the lost devices. Step 5 of the package, a new recovery key with a new epoch for every object, is still not built.
- Everything has to be read within the permission's three days. After that the person begins again.
- A node that withholds the newest key events makes the machine judge an older log. The other devices are gone, so
  nothing can contradict it. A root key that was removed, together with a node that helps it, could come back this
  way; it would still open nothing without the recovery key.
- A storage node now lets the device that a reading machine became read on under its working key
  (`BrokerCore/SessionProofs.cpp`). It is named by the same keys as before, and is told nothing without a permission.
- A suspended device's own backup is not read: the store syncs with no device that is not accepted. What the other
  devices' backups hold of its chain comes back.
- The person who goes on from an incomplete backup may lack suspensions that only the missing part held.
- **What is passed over as void is judged by the signatures the backup carries, and they are not checked there.** The
  lists are named by the manifest, and the manifest is a link of its device's chain, so they are that device's word
  for how it held each event. A device that lies about them makes its own backup look whole, which it can do anyway
  by naming less. What a node's log hands out is not used for this: a node chooses the signatures it gives, and an
  event under another root key's signature is another event to the rules. Every event that is taken into the log is
  still checked as before.
- A machine that comes back judges by the log it was given. A node that withholds the event that made a root key's
  replacement void, or the switch that undid a removal, makes that log pass over what counts. That is the limit
  above, of a node that withholds the newest key events, and nothing new: the log is wrong in the same way for
  everything else.
- The key events that the backups carry are kept in mind while the device reads, to 64 MiB over all backups. Of a
  backup that finds no room none is kept, and nothing it names is passed over.
- A backup's lists hold at most 2,048 key events and 8 MiB. A log has room for 1,568 events; with 10 KB of signatures
  each they would not all fit, and an event that a root key signs may name 2,048 others and then has about 64 KB. So
  the suspensions go whatever they take: a suspension names no list, and the 512 a log has room for have about
  5.5 MB. Then what they rest on, and then the other events, of each the smallest that fit, up to the bound. An event
  that is left out is waited for if an older backup names it, as before this change: only the passing over is lost
  for it. A suspension whose addition found no room is still carried and still asked for, and comes back only where
  a node gives the addition. Whoever holds a root key and signs large events therefore stops no backup, also when the
  events are additions of devices that are then suspended. Only when the suspensions do not fit by themselves does
  the device make no backup ("too large"), as it did when the lists held suspensions alone. One changed event changes every list after it, and a node only grows: each
  change of the log costs the log once more on the node.
- A backup that was whole because something was passed over is asked about anew when the log changes. That holds
  while the device still reads. Once a recovery has ended "verified" nothing is read any more, so an event that
  reaches the log only after that changes no verdict.
- A backup from before 2026-12-27 carries its suspensions alone. It still reads. What a switch made void after it
  stays waited for, until its device backs up again.
- Until the rehearsal of the second run on two machines, no backup carried a suspension. So once a device had been
  suspended, also when that was lifted or the device was removed since, every recovery ended "incomplete". A backup from
  before this was repaired does not read any more, because its manifest names no lists of suspensions: a recovery that
  meets one is incomplete, also for an old backup of a device that is long gone. **So a node that holds one has to be
  emptied** and backed up to anew. No node with such a backup is known outside tests.
- The heads of one node are read to at most 16,384, each fetched by itself, and of each device the 64 with the highest
  chain numbers are kept; the stretches of all chains to 65,536. Head names are hashes, so a list that is cut short
  lacks heads at random and on both nodes alike: it is never taken as whole (unknown). With one home device and a
  backup every hour the bound is reached after about 22 months; from then on every recovery is unknown until the
  person goes on. Reading them all is also slow over a far link. **Open:** a node that hands out a device's heads with
  the highest chain number first, or a writer that may take back its own older heads. A node's order need not be
  trusted for that, since the checkpoint's is compared with the backup's.
- The checkpoint node is sent the root keys' events and not those that add or remove devices. So a head there of a
  device the log does not know gives unknown and not stale, and a removal that the backup node withholds does not
  show. **Open:** send it those events too.
- At the first reading the checkpoint's events go before the backup node's, and what is no key event is dropped, so a
  backup node can't fill the log's 4,096 places and push out what the checkpoint says. The device that the machine
  becomes still reads the backup node's log only, and a checkpoint that did not answer at the first reading is not
  asked for its log again. **Open.**
- The cut of a device does not know work of it that was accepted above the cut (ADR-077). A head there is passed
  over like any other above the cut.
- A round of the store that a backup answered never makes this view fresh, also when it ends after the verdict: the
  devices a backup answered for are remembered until the broker starts again.
- A reading machine that became a device and was then removed is told nothing more by a node, also before its
  permission ends.
- A chain link whose item no store keeps (the first send of an intent, a manifest) ends "held through" as the store
  answers it for an heir (ADR-077). So once a device has backed up, an heir's start on its chain is at or below its
  first manifest. A device that came back and was then named heir of the lost ones could read what they decided and
  not go on with it. [ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md) (P48) ended this: it gives a chain link
  a kind, and a manifest one of its own.
- A version that the store took without its content is not missing where a later version of its object is whole
  ([ADR-130](ADR-130-old-versions-go-after-a-time.md)). The verdict comes with the number of those.
- A creation counts as whole once the change is held. The component it is bound to is not asked for, because a store
  need not hold it as an item of its own: an app's version carries its components as content (ADR-096), and that is a
  write, which is checked. A component that a store did keep as an item of its own and a node lost is not noticed.
- What the store asks the backup for and does not get does not by itself make the backup incomplete: a store also
  asks for what it can do without. It counts once nothing has come back for a while and a manifest is still not whole.
- Built by g++ with sanitizers on Linux only. Never built by MSVC, never run against a real socket.

## Alternatives

- **One archive per backup.** Simple to judge, and every backup would send everything again.
- **The manifest as a record beside the chain, with a counter of its own.** Then a cut-off device could keep
  publishing, and a recovery would need a second rule to stop it. One rule for everything a device says is less to
  get wrong.
- **Believing the node's "stored".** A node whose disk is full or broken says so too. Reading back costs the bytes a
  second time on the way down, once for each item.
- **Several backup nodes per device.** Wanted later. The book has room for it; the order of sending to two, and what
  a manifest promises when one of them fails, is a decision of its own.

## What this forecloses, and what is open

- **Never run on two machines.** CI builds it on Windows and runs it between installations on one machine.
- An item is held in memory whole while it is sent, at most 16 MiB (a node's largest item).
- A manifest names every object's heads and must fit in 16 MiB: about 65,536 objects. More than that fails as "too
  large". Splitting the manifest is the way on.
- What the device saw a node have is forgotten at a restart, and asked again. That costs questions, not content.
- Nothing checks later that the node still has what it had. A periodic check that reads back a sample is open.
- The store drops nothing because of a backup, and a node only grows (ADR-082).
- Every manifest takes a number of the signing chain: 24 a day for each home device that backs up.

## What the attack review changed

Findings 22 to 27 of `/review/p25-recovery-findings.md` (2026-12-23, at 72a276b), all on the verdict: nothing got in
and no content leaked, but an old backup could be called verified, which opens the device for writing. Changed as
said above: a list of heads that is cut short (22), a checkpoint head of an unknown device (23), a checkpoint head
that can't be read (24) and a suspension without a removal (25) each give unknown; the checkpoint's events go first
(26); freshness and a removed reader (27). The reviewer's five tests are in `Tests/BrokerCoreTests/BackupTests.cpp`.
The second look at those fixes (findings 28 and 29) changed three more things. Heads cost a writer nothing to make,
and a node does not ask whose head it is given, so a device that may still write there can put heads under another
device's name. So: **a device whose heads were tried and of whose backups none came back whole makes the verdict
unknown**; what a removed device signed above its cut takes no place among the 64 heads kept of it; and at the
checkpoint an unsigned head that is not held gives unknown below a removal's cut as well. *Stale* now wins over every
reason for unknown, so the person hears that a backup is known to be old. **Open:** a backup node that refuses a head
whose device is not the sender's. It would be no substitute, since the reader does not trust the node.
Not yet reviewed by the owner.

### What the review of `main` after bringing devices back changed

The look at `main` at 5b8458e9 (2026-12-27, findings 6 and 7 of the review of the suspensions in the backup) found
two ways to a recovery that never reaches a verdict. Both fail to the safe side: nothing was called verified.

- A forged device is suspended, and a switch leaves it out. The device's log keeps the void addition, because the
  suspension counts and rests on it. A node has no suspensions and drops the addition, so every later backup named a
  suspension that a machine that comes back could never take. The same holds where the root key that added the
  device is replaced.
- A backup from before a switch names events that the switch made void, and no log holds them any more.

Three things changed. The backup carries every key event that finds room and not the suspensions alone. A machine that comes back
passes over what its own log shows to be void, and nothing else. And the store's sync shows the broker an event that
waited together with what it rests on ([ADR-063](ADR-063-how-a-sync-round-runs.md)): without that the suspension and
the addition under it reached no other device either, by sync or from a backup. No format changed.

Not chosen: passing over a suspension whose device the log does not know. A node that hides an addition would then
get "verified" for a backup that lacks both. Nor having the rules drop such a suspension: a device that a later
switch brings back would come back unsuspended.

Not yet reviewed by the owner.

## How it was tested

`Tests/SystemTests/RecoveryTests.cpp`, on the simulated platform with five whole installations, each store, gate and
broker as its own main runs it: the demonstrator's two devices, two machines without an identity as nodes, and a
third as the new machine. The center backs up to both nodes, both devices are cut off for good, and the new machine
becomes a device from the fixture's root key and the nodes' addresses and keys. Its real object store takes every
change the center held back through its ordinary round of sync, and the backup is judged verified. With the
checkpoint node gone as well, it is unknown and the device only reads. Nothing in an installation asks a broker for
the person yet, so a stand-in for the screen runs there in the runtime's place and hands the broker what the test
asks. This test found three faults that the suites below had not: a backup did not name the change that created each
object, a restoring device without a first-stage peer address carried nothing, and a creation was counted incomplete
without its component as an item. Not in the system test: the stale and incomplete verdicts, two home devices (the
demonstrator has one home device and one edge device), and what a node can read; those are in the broker's suite
below, against stand-ins for the stores.

Coming back, in the same suite: a machine becomes a device from a root key and two nodes and nothing before the
second signature is kept; wrong signatures and another event are refused; the test, as the new device's store, takes
the center's chain and the manifest's link back and the verdict is verified; an older copy is stale and stays
read-only until the person goes on; a missing and a changed manifest are incomplete; a silent checkpoint leaves it
unknown; a head of a removed laptop far up its chain changes nothing, and the same head of a laptop that is still a
device makes it stale.

`Tests/BrokerCoreTests/BackupTests.cpp`: the center as a whole broker with two machines without an identity as its
nodes. A backup ends with the change, the item and the key events on the backup node, a manifest that names them, a
head that is a signed link of the center's chain, and on the checkpoint node the head and the root keys' events alone;
the second backup sends three things: the last stretch of the chain, which grew by the first manifest's link, the manifest and its head. A node that gives back other bytes gets no manifest, and one that changes the
manifest gets no head at either node. A node that does not serve the device is told nothing. Only a home device names
a node. The names and the last backup outlive a power cut. `MayLeaveForBackup` is tested line by line.
`Tests/BrokerCoreTests/BackedSuspensionsTests.cpp`: the key events that the backup carries, with the same brokers:
suspensions; a suspension of a device that a switch left out, which comes back with the addition under it and is
missed when the store does not hold it; an event that a switch made void, which is passed over, and the same event
while nothing voids it, which is not; a backup that goes on while a root key has signed more large events than the
lists hold, also where those are additions of devices that were then suspended; and what was passed over, which is asked again when a later event makes it count. `Tests/BrokerCoreTests/KeyLogTests.cpp` asks the log directly which events it
would leave out as void. The test plays the new device's store there, and the store's own part, showing two events in
one question, is tested in `Tests/ObjectStoreCoreTests/SyncSpentEventTests.cpp` against a stand-in for the broker.
With whole installations, `Tests/SystemTests/RecoveryTests.cpp` has one recovery after a switch: a forged device
is suspended, a switch leaves it out, every device is lost, and the machine that comes back under a new root key
finds the backup whole and holds the suspension with the addition under it. Not run with whole installations: a
backup of another device from before the switch, which names what the switch made void.
`Tests/ObjectStoreCoreTests/BackupReadingTests.cpp`: the real store's listing, in parts of every size, with a
chain of more than one stretch. Not tested there: credentials, which that test's stores hold none of with signatures.
