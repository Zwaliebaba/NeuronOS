# ADR-082 — The storage node, and who may use it

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23.
The part "Who may read once every device is lost" decides who gets your backup's ciphertext, and is the one the owner
should look at first.

## Context

Your objects are also backed up to a storage node that is trusted with nothing, and a second node holds a checkpoint
(Design/Objects.md, "Off-site backup"). The design left open what such a node is, and "who may read, write and delete
on one — including a new device that asks for the backup before it is in your key-event log" (the same document,
"Deferred"). That last one is the hard part. After a fire the machine you restore to holds no key that any list
names, and the only thing you still have is a root key and each node's address and key
(Design/Identity.md, "Recovery from total loss").

What is there to build on: a machine that is no device can be a peer by its key
([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)), and a broker starts without an identity
([ADR-125](ADR-125-a-broker-without-an-identity.md)).

## Decision

### What a storage node is

**A storage node is an installation whose broker has no identity, and that was told whom it stores for.** It is not a
device of yours or of anybody: it is in no key-event log and holds no key but its own machine key, which only says
which machine it is.

- **It has a store of its own**: the byte store `Node`, kept by `ObjectStoreCore/NodeKeeper` in the object store's
  process. It is not the object store in another mode. The object store judges what it takes, by your log and the
  rules, and a node has nothing to judge with and must not look as if it had.
- **It stores for holdings.** A holding is everything it keeps for one identity, and is named by that identity's
  name. Two holdings share nothing, also where two hold the same bytes.
- **In a holding there are items and a key-event log.** An item is bytes under the hash that names them, with the
  kind the hash was taken with. The log is yours, as far as the node was sent it.
- **It checks an item's name and nothing else of it.** An item is kept only if its bytes hash to its name under the kind
  it came as. The node reads nothing of an item, and what is in one is ciphertext, signed records and the locked
  recovery key (Design/Execution.md, "Egress").
- **Key events are no items. The node takes them one by one, as a device does**, with the same code
  (`BrokerCore/KeyLog`): the signature is checked first, what is spent is dropped, what has no room is refused, and the
  sender is told *taken*, *not yet* or *refused* for each. So an event that was stored beside a signature that doesn't
  hold is not "already there", and nobody can hide a removal by storing it first. The log is judged when it changes
  and never when somebody asks to read. Suspensions are left out: they change nothing about root keys, and are the
  only events a device signs alone.
- **It asks nobody anything.** A home device takes no request from a node
  ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md), the closed lists). Everything is a request to the
  node and its answer.

The checkpoint node is the same program. What makes it the checkpoint is what your devices send it: the head of each
chain of backup manifests, your key-event log, and no chunk.

### Who may write

**The machines on the node's list, each into the holding the list gives it, and each up to its own room.**

- The list is the node's, kept by whoever runs it (the broker's kept value 7): the machine's keys, the holding, and the
  room in bytes. It has at most 16 entries, as the known machines have.
- **Room is counted for each machine and not for the holding.** A laptop that was stolen stays on the list until
  whoever runs the node takes it off, which may be days. With a room of its own it can fill that and no more, and the
  other devices go on backing up.
- **A writer is told only of what it sent itself, and reads back only that.** Whether an item is there is answered
  for the machine that asks: it is there if this machine sent its bytes. So each home device sends everything once, the
  node keeps one copy, and room is counted for the machine that sent an item first. Nothing passes from one writer to
  another through the node. A laptop that was stolen and is still on the list reads back what it sent and already
  has, and nothing that the others stored since.
- **A machine whose keys the log names as a removed device is served nothing more**, whatever the list says. A removal
  is signed by a root key, so a thief can't turn this against the other devices. Whether a removal counts is asked of
  the rules (`Rules::IsRemovalInForce`), as everywhere else: a removal that was contested and voided removes nobody
  here either.
- Reading back is how a device asks back what it stored before it publishes a backup manifest.

### Who may delete

**Nobody, in this first form. A node only grows.**

What that costs:

- A room fills up and never empties. A full room is said plainly on the device, as *backup is full*, and the backup
  stops being current from then on. Getting room back means that whoever runs the node gives more or empties the
  holding, after which each device stores everything again.
- Old versions, pieces nothing refers to any more, and everything that an old recovery key opens stay for as long as
  the node keeps them. Rotating the recovery key takes nothing back that is already there
  (Design/Identity.md, "A disclosed recovery key").
- On a rented node the bill follows.

Deleting needs someone who may order it, and that someone must not be a device, since a device that was taken over
would then delete your backup. It is not designed yet; most likely it is an order a root key signs.

### Who may read once every device is lost

**A root key signs a short permission, and the node checks it against the key-event log it holds.**

The permission (`BackupPermit`) names the identity, the node's key, the keys of the machine that may read, and the time
it is good for, at most 72 hours. It has a hash kind of its own (46), so a signature over it is a signature over
nothing else.

1. The machine you restore to has no identity. You give it the node's address and key, as you would on any device,
   and it makes its own machine keys ([ADR-125](ADR-125-a-broker-without-an-identity.md)).
2. A root key signs a permission for those keys and that node.
3. The machine makes a session with the node. To the node it is a machine on no list, which is a peer of a kind of
   its own with a small room of its own. The only thing the node takes from such a peer first is a permission.
4. The node looks at the permission in the order of what it costs: that it names this node, this peer's keys and a
   time that is now; that its key is one the log lets in, as it was judged when it last changed; and then one
   signature, checked as a key event's is, with the security key's touch and PIN and an algorithm the log accepts.
   A wrong permission ends the connection, and the same machine may dial again: one from a key the log does not
   know costs the node no signature check, so there is no count of tries.
5. From then on that session may read the holding and do nothing else. It can't write, and there is nothing it can
   delete. **It ends when the permission ends, and it is judged again whenever the log changes**: a removal that
   arrives an hour later ends it then.
   There are eight places for such machines. One whose permission was taken makes way for no stranger, and that
   holds only as long as the permission does: the node looks every five seconds, and a machine whose permission
   ended or whose connection is gone loses its session and its place, and has to show a permission again.
6. Until the signature is known to be a root key's of this identity, a refusal says nothing and ends the connection.
   After that it says why: the time, or that the identity is contested. On the worst day a wrong clock must not look
   like a dead node. To say "contested" the node checks the signature against any key that is or was a root key in
   the log it holds, since while contested it can't say which of them stands. So a removed root key learns that the
   identity is contested, which it could bring about itself, and nothing else.

**Which keys the log lets in:**

- **A root key that stands, while the log was judged whole and the identity is not contested.** Whole means that no
  layer was over its ceiling and nothing was left unjudged.
- **While the identity is contested, a root key together with the fallback key, and neither alone.** A root key that
  you removed can sign an event that contests its own removal, and get it into the holding by a laptop that is still
  on the list. The rules then void both sides, and the removed key would stand again. So while the log is contested a
  permission needs two signatures: one of a root key the judged log gives, and one of the fallback key, which the
  permission shows and the log has committed to from the inception. That is what a switch to new root keys asks for
  too (package P23 of the [build plan](../BuildPlan.md)), and a contested identity needs that switch anyway. *This
  is the reviewer's recommendation, and the owner chose it on 2026-12-23: a security key alone is refused.* It is in one
  place in the code (`BrokerCore/BackupPermits`). What it costs: a thief with a removed root key can keep you out of
  the quick way in for as long as the contest lasts, and you need the paper with the fallback key. The other choice
  lets that thief copy the ciphertext for good.
- **The fallback key alone, never, and a fallback key that was shown, never again.** A switch shows the fallback key
  to everyone who gets the log, and names the commitment to the next one. A fallback key that any switch in the held
  log has shown is refused in a permission, whatever the judging says of that switch. While the identity is not
  contested the fallback key is not asked for, so a permission does not spend it.
- Beside both there is the keeper's list. A machine on it as a writer is let in as a writer. **The keeper can also
  put a machine on it as a reader**: of one holding, until a date, and never to write. That is the way in when the
  quick way is shut and the keeper is someone you can ask, and it replaces copying the holding out by hand. It rests
  on the keeper alone, as the list does.

**What the reader gets is what the node holds: ciphertext, signed records and the locked recovery key.** It opens
nothing without the root key, and a root key is what the design already says is enough to get everything back.

What this accepts, and it is the part to decide:

- **A root key you removed can still read from a node that was never sent the removal.** Your devices send the log
  first in every backup, so on an honest node that is from the removal to the next backup. Once the node has the
  removal, the removed key is out, and what it does to contest that lets no root key in without the fallback key. A node
  that keeps an old log on purpose is the node itself, which has the ciphertext anyway. What the removed key gets is
  ciphertext, and the recovery key as it was locked for it. So **a root key that was lost and not destroyed is a
  reason to rotate the recovery key**, as the design says of a disclosed one. Nobody deletes, so what was locked for
  the lost key stays on the node.
- **The node judges a key-event log**, which is the one place where it does more than check names. A fault in that
  judging gives away ciphertext and nothing readable. It is the same code a device judges with, and a permission is
  taken only where that code reports no fault.
- **Whoever holds a root key and knows where the nodes are can fetch the ciphertext.** With a security key that takes
  the key in the hand and a touch.
- A permission is of no use on another machine, because it names the reader's keys, and of no use at another node.

A node that runs for one household and is at nobody's hand needs nothing else. The other way was considered and is
below.

### What the checkpoint node learns and can do

It is sent the head of every chain of backup manifests (the chain's device, a number and a hash, signed by that
device), and of the key-event log only what says which root keys stand: the inception, the switches, the
replacements of root keys and the accepted algorithms. It needs those to let a reader in.

- **It learns** the identity's name, how many root keys there are and when they changed, which machines back up, when
  and from which address, and how often. The log it gets doesn't name your devices, though it can count the chains.
  It learns nothing of objects: no count, no size, no name. It can't tell a removed device from another, so a stolen
  laptop on its list can go on storing heads, which a restore ignores above the cut.
- **It can** withhold, which a restore shows as *freshness unknown*, or give an older head.
- **Alone it can't make an old backup pass.** With an honest backup node, an older head only makes the backup newer
  than its checkpoint, which is *verified*. With an honest checkpoint, an old backup is *stale*.
- **Both together can.** If the two nodes give the same old state, the restore says *verified*. That is the limit the
  design names. What you are shown beside it is the backup's age, so you can see that it is three weeks old when you
  backed up yesterday.
- It can't invent a head: a head is signed, and a restore judges signers by your log, cuts included.

### Naming a node

**You name a node at the screen of a home device, and it takes a click** (the owner's door, desk 5): its address, its
key, and whether it holds the backup or the checkpoint. The screen asks for the address and short numbers in place of
the key ([ADR-131](ADR-131-introducing-a-storage-node.md)). Only what is named there is ever sent a backup, and the
broker's check for what leaves goes by that list.

- It takes no security key. What a named node gets is unreadable, and a home device that was taken over holds the
  keys already.
- **Each home device is told for itself.** The names are not synced. A home device that was not told backs up nowhere
  and says so.

## Alternatives

- **Whoever runs the node lets the new machine in**, by typing its key into the node's list. Nothing would be read on
  a root key's word, and the node would judge nothing. But a rented node may offer no such thing, the person who runs
  it becomes somebody who can keep you out of your own backup on the worst day, and somebody who can be talked into
  letting another in. It stays possible beside the permission: a machine on the list reads its holding.
- **Anyone who knows the identity's name may read.** It is all ciphertext. But it hands every stranger what the design
  shows only to the node: sizes, counts and times, and the ciphertext to keep for the day a key or an algorithm fails.
- **A secret for reading, kept on paper.** One more thing to lose, and what you have after a fire is by design the root
  key, the two addresses, and numbers that are no secret
  ([ADR-131](ADR-131-introducing-a-storage-node.md)).
- **Let the log say who writes too.** Then a recovered device could back up again without the node's keeper. But a
  stolen laptop would fill the holding's room until its removal arrives, and nobody deletes. The list and a room per
  machine bound that.
- **The object store as a node, in another mode.** It would carry every check it must not make and every index it
  can't fill.

## What this forecloses, and what is open

- **After a recovery the new device backs up nowhere until whoever runs each node puts its key on the list.** A
  permission to write, signed by a root key, would close that. It needs a bound on room that a root key can't raise.
- **The session with a machine on no list** is a kind of peer of its own, `Reader` (`Session/PeerName.h`), beside those
  of [ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md).
- A node signs no receipt. A device asks back what it stored instead.
- A node's keeper sets the list on the node's own screen ([ADR-107](ADR-107-how-neuroncore-asks-you.md)). A node
  without a screen still needs a tool.
- How often a device backs up, and the format of a backup manifest, are in
  [ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md) and the code beside it.
- Seventy-two hours is a guess: long enough for a large restore over a slow line, short enough that a permission left
  on a machine is soon worth nothing.

## What the attack review changed

"Review security of device changes" read the first form of this before there was code
(`/mnt/project-files/review/p25-adr082-findings.md`, eight findings). From it: key events are taken through the key
log and are no items; no root key alone is let in while the identity is contested; a writer reads
only what it sent; a removed device is served nothing; a reading session ends with its permission and is judged again
when the log changes; the order of the checks; a refusal that says why once the signer is known; and the PIN.

A second look, at 03679f1, gave four more: while contested the fallback key counts only together with a root key; a
fallback key that a switch has shown is never taken; the keeper can name a machine that may read one holding until a
date; and how the node can say "contested" without knowing which root key stands.

A third look, at the code (14afae0, `/mnt/project-files/review/p25-reading-findings.md`), found no way to read without
a permission, and six faults, which are fixed:

- **The log a node judges by is never ahead of the one its store keeps.** If the store does not keep events, the node
  forgets its log and reads it from the store again. Otherwise an event that came later would be kept without what it
  rests on, and a removal that was answered as taken would be gone after a start.
- **The index has parts that can't use each other up.** Each holding has 16 MiB that only its key events use. The rest
  is for items, and a machine has a sixteenth of it, about 150,000 items. A stolen laptop that sends millions of tiny
  items fills its own share. *This is a limit of the first design: a device with more items than that can't back up
  until the node's index is stored and not held in memory.*
- **The log is read on from the name of the last event**, not from a count, which passes an event over when the node
  drops one in between. If the name is gone the node says so and the reader begins again.
- **An item that was begun and left makes way** once nothing has come for it for 30 seconds and another machine needs
  the room. Room for items on their way is counted by the bytes that came, not by the size a machine names.
- Readers whose time is over hold no place, and room is asked for a whole item also when it is there already, so that
  the answer says nothing of what another machine sent.

## The third place bytes leave your devices

[Execution.md](../Execution.md#egress) names two ways out of your devices: a call to an outside system, and an export
you decide on. A backup is the third. What goes to a node is ciphertext, records that a device signed, key events, and
the recovery key locked; it goes only to a node that the person named at a home device. Whether something may go is one
function that says yes or no, `BrokerCore/BackupEgress.h`, and nothing else hands bytes to the message that carries a
backup. It does not go by a task's sensitivity: a backup holds every task, and what protects it is that the node can
read none of it.

The function is `MayLeaveForBackup`, and `Backup::Send` asks it for every request before anything else is done with
it. What it lets through: to a node that was named, and to no other machine; to the backup node what asks after
items, stores one, reads one back or hands over key events; to the checkpoint node the same for heads alone, and only
the key events of the root keys and of the accepted algorithms. A piece of an item goes only if the whole item is at
hand, has the name it is sent under, and reads as what its kind says: a chunk that is no encrypted chunk, or a record
that is no backup record, does not go. Listing, reading a log back and showing a permission are a recovery's and never
a device's. An app's component goes as it is, which is the app's code and not your content; whether a node should
learn which apps you use that way is open.

## How it was tested

On Linux with g++ 13, AddressSanitizer and UndefinedBehaviorSanitizer. Since then it is on `main`, and CI builds it
with MSVC and tests it on Windows. **It has never run between two real machines.**

- The node's store (`Tests/ObjectStoreCoreTests/NodeKeeperTests.cpp`, `NodeInStoreTests.cpp`): items in pieces and
  again, wrong names, room for each machine and for each layer of a holding's log, power cuts between any two writes.
- Who is served what (`Tests/BrokerCoreTests/NodeServingTests.cpp`): writers see only what they sent, a removed
  device is served nothing, permissions by a standing root key, by a removed one, while contested with and without the
  fallback key, a log that fails to be kept, and the reviewer's cases for findings 13 to 20.
- The node as a whole broker on the simulated network (`Tests/BrokerCoreTests/NodeHostTests.cpp`): naming a machine at
  the desk, a device storing and reading back, the list across a power cut, a stranger with and without a permission,
  and a reader's place ending with its permission (finding 21).
- Not tested: many strangers dialing at once. They take each other's places, longest-held first, so somebody on the
  network who dials fast enough can hold a recovery up, and can read nothing. That is the bound a pairing has.

Limits that follow from the numbers: about 150,000 items for one machine's room in the index, 16 MiB of key events for
a holding in four layers of 4 MiB, sixteen machines on a node's list together with those it was told of otherwise.
