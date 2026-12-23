# ADR-083 — The backup, and coming back from total loss

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23.
This first part is about how a backup is written. The part about coming back is added with the code that does it.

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

- a certificate, a token or a hosting decision, with its signatures;
- a list that says, in the order the store holds them, which record each of those is in;
- a stretch of a device's signing chain, of at most 1,024 items, **ending at a link the device signed**, with that
  signature and with what stands behind each link (a change, a key event, or neither). It is what one store hands
  another in a sync, kept as a record. The same line and the same signatures give the same records at every backup,
  so only the last stretch is new;
- a **backup manifest**: which device made it, its number in that device's line of manifests, the manifest before, the
  time, the lists of credentials, for every chain its end and the names of its stretches, the heads of every object as
  the device knew them, and the key events it held that no other rests on.

Links at the end of a chain that no signature held here covers yet are in no stretch. They are nobody's until one is,
and wait for the next backup.

The key events are handed to the node as key events, which it judges as a device would (ADR-082).

**The store lists what it holds; the broker sends it.** The store answers one question, part by part and without
keeping anything between the parts (call 17, `ObjectStoreCore/BackupReading`). The broker asks the node which of a
part's names it has, sends what it has not, and goes on. So every backup is a comparison with what the node holds, and
one that was cut off is simply made again.

### A manifest promises only what was read back

**Nothing counts as stored until the node has given every byte of it back.** The order of one backup:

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
signature over that link.** It is committed in the store in one step with the device's note of its last manifest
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

- **Not built by the Windows compiler and never run on two machines.** g++ with sanitizers on Linux only.
- An item is held in memory whole while it is sent, at most 16 MiB (a node's largest item).
- A manifest names every object's heads and must fit in 16 MiB: about 65,536 objects. More than that fails as "too
  large". Splitting the manifest is the way on.
- What the device saw a node have is forgotten at a restart, and asked again. That costs questions, not content.
- Nothing checks later that the node still has what it had. A periodic check that reads back a sample is open.
- The store drops nothing because of a backup, and a node only grows (ADR-082).
- Every manifest takes a number of the signing chain: 24 a day for each home device that backs up.

## How it was tested

`Tests/BrokerCoreTests/BackupTests.cpp`: the center as a whole broker with two machines without an identity as its
nodes. A backup ends with the change, the item and the key events on the backup node, a manifest that names them, a
head that is a signed link of the center's chain, and on the checkpoint node the head and the root keys' events alone;
the second backup sends two things. A node that gives back other bytes gets no manifest, and one that changes the
manifest gets no head at either node. A node that does not serve the device is told nothing. Only a home device names
a node. The names and the last backup outlive a power cut. `MayLeaveForBackup` is tested line by line.
`Tests/ObjectStoreCoreTests/BackupReadingTests.cpp`: the real store's listing, in parts of every size, with a
chain of more than one stretch. Not tested there: credentials, which that test's stores hold none of with signatures.
