# ADR-137 — Locks that the backup proves

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P53). It changes what ADR-136 and ADR-083 decided, as said below. **The format and the code have had no
independent review of their cryptography. Until they have, this protects no real secret.**

## Context

The recovery key's private half is kept and backed up as a record of locks, one for each root key (ADR-136). Nobody
signs a lock: what shows that one is right is that the secret opens it and that the seed inside gives the recovery key
the log names. ADR-136 let a machine that comes back read up to sixteen such records from the backup node and keep
their locks together. The attack review's finding 30 showed what that is worth:

- A device that was stolen and may still write to the node puts sixteen records there whose names come first. After
  the loss of every device the real record is never read, and nothing that was encrypted for the lost devices alone
  opens again. The person is told that locks were left out, and can do nothing about it.
- A node leaves the locks out, and the backup still reads as *verified*.
- A lock made up for a root key that stands closes the way through the lock of a key that was replaced, which may be
  the person's last one.

A backup already has something that a writer to the node can't make: the manifest, which is a signed link of its
device's chain (ADR-083, ADR-129). This decision puts the locks under it.

## Decision

### The manifest names its device's records of locks

`BackupManifest` gets a last field, `lockRecords`: the names, as items of a node, of the records of locks the device
held when the backup was made. In ascending order, at most four (`BACKUP_LOCK_RECORDS_MAX`). **A list, and not one
name:** there is one record for each recovery key, and after a rotation (ADR-138) a device may hold the locks of an
older recovery key beside the new one's for as long as something is still wrapped for the old key alone. Today a
device names one record or none.

The device takes the record as it holds it in the step that makes the manifest, names it there, sends that same record
to the backup node and only then the manifest. So a manifest never reaches a node before what it names, as for
everything else a manifest names.

The format changes in place, at version 1, as in ADR-129. **A backup made before this change can't be read after it**,
and installations made for tests are made anew. Nothing real is stored.

### A machine that comes back takes locks only from manifests it proved

The half of a recovery that has no keys yet (`BrokerCore/Recovering`) reads no locks any more. The device it becomes
(`BrokerCore/Restoring`) reads, for each lost device's manifest, the records that manifest names, by their names. A
record that does not come, or is not what its name says, or is no record of locks of this identity, is a hole in that
backup, and the verdict is **incomplete**. The manifest stays in use: the record is the same item in every backup
until a lock changes, so every older manifest names it too, and dropping them would lose everything the device wrote
for one item of a few hundred bytes (the review's finding 35). No other record on the node is read in its place. What lies on the node under the kind of a locks
record and is named by no manifest is never read.

A manifest that names no record is allowed: a device that never held a lock backs up all the same. It is said to the
person: `RecoveredDevice.lockRecordCount` for each device's backup, and `RecoveryState.lockRecordCount` for all that
came back, where none means that the recovery key can't be opened on this device.

**Proved** means what it means for the verdict: the manifest's link is the link at its number in the device's chain as
this device's store took it back, signed by the device, at or below any cut (ADR-083). The locks are taken when the
backup gets its verdict, from every backup that is proven then, whatever else of it is missing. **Proving goes on
after the verdict for as long as the device reads**, also after a restart, and the locks of a backup that is proven
later are added then, and a last time when the person says to go on. A verdict can come before a chain is back: a
backup is called incomplete 150 seconds after the last progress when something is missing, and one head that names a
manifest that is not there is enough for that (finding 36). **A device's records in the note are those of the last of its manifests that is proven**, and say that manifest's
number in the device's chain. A later proven manifest takes the place of an earlier one if it names a record and all it
names came. The same manifest adds what was missing, and an earlier one adds nothing (finding 38). So a lock that the
device replaced does not come back beside the new one when a node holds the newest head back until the verdict is there.
The number in the chain decides, not the generation: a device in other hands can sign two manifests with one
generation, or one with a huge generation, but a number of its chain has one link (finding 39). What is held from above
the cut of a removal gives way to any proven backup at or below the cut that brought a record, and nothing from above
that cut replaces what is held from below it. A suspension's cut does not count for this, since a device in other hands
can sign a suspension. And one device never has more than four records in the note, whatever a node holds, so the note
can always be written. Not decided by the owner: a record held from above a removal's cut stays while no backup at or
below the cut brought one, because a device that was lost and not stolen may have backed up honestly after the cut.
Otherwise what the note holds stays. They are written into the recovery note (broker kept value 10, `RecoveryNote.locks`) in the same
commit as the verdict, **each device's apart** and under that device's name, at most 32 records
(`RESTORED_LOCK_RECORDS_MAX`); where more came, those of devices that are not removed go first and the person is told
(`areLocksCut`). The note stays, so the locks outlive a restart.

So before the verdict, and before the lost device's chain is back, the recovery key does not open on a device that
came back. ADR-136 let it open at once, from
whatever the node gave.

### Opening tries each device's record alone

`RecoveryKey::Unlock` tries this device's own record (kept value 11) and then each record of the note, in the order of
the devices. A lock counts as before: the secret opens it, and its seed gives the recovery key the log names. A device
in other hands can bring records that open nothing. They cost one try each and displace nothing, since no record
takes another's place.

The rule about a root key that was replaced (finding 31) is now judged like this. The secret of a key that is no root
key any more opens nothing while a root key that stands has a lock in **this device's own record**, which holds only
locks this device made or opened itself. It opens nothing of a backup's record in which a root key that stands has a
lock. A backup's record that holds only locks of keys that were replaced is that device's last way in, and stays. A
backup's record is judged alone, so a lock that another device made up for a root key that stands closes nothing of
another device's record.

**A root key that has a lock in this device's own record is judged by that record alone** (finding 37): what backups
brought for that root key is neither tried nor shown. So when the person locks anew for a root key on a device that
came back, the secret before ends there, as on a device that was never lost.

A lock from a backup that opened becomes this device's own, if the device may write and the key is a root key: the
record of kept value 11 then holds it, and the device's next backup names a record with a lock that is known to open.
A device that only reads keeps nothing new, and adopts at a later opening. `RecoveryKey::Lock` no longer needs a
record to exist: a device that came back and opened the key locks it for the other root key.

The screen is shown every lock it may ask a secret for, with the lost device whose backup brought it
(`ShownLock.ofDevice`, none for the device's own). A lock that two devices brought is shown under both: salts lie
open on a node, and a device in other hands that copies one must not be the only name the real lock is shown under.
There is room for all of them (`SHOWN_LOCKS_MAX`), so none is hidden.

### A backup signed after a removal's cut is given up in the same run

A backup that was read whole is given up when a removal's cut comes below its manifest, and the device's backup from
before the cut is read in its place, without a restart (finding 40). A suspension's cut does not do this.

### Home devices tell each other their locks (part 2)

Not yet reviewed by the owner. A home device tells every other home device of the identity its own record of locks, in
a message of its own between devices (`PeerLocks`, the tenth peer request; the answer is `PeerLocksTaken`). It makes no
session for it: it tells a device once a session with it has been there, one device at a time, again after each change
of its record, and tries again each minute while one has not taken it, beginning each time after the device it asked last, so that
one that never takes the locks keeps no other from being told (finding 44). A device that is not a home device tells nothing
and is told nothing, and what a device that is not a home device of this identity sends is not taken.

What a device is told it keeps apart from its own record, under the teller's name, in broker kept value 12
(`ToldLocks`, at most 32 tellers, one record each). A telling replaces what the same device told before and nothing
else: what a device told stays when it is suspended or removed later, since it may be the only copy of the lock that
opens (finding 41). Only with all 32 places taken does a removed device's entry make way, never a suspended one's. The
answer says whether to tell again (`PeerLocksNotTaken`, peer answer 10): the device is busy, has not read its own
records, or does not know the teller or the recovery key yet (finding 42). One change a minute of one teller is kept,
the rest is told again later, and keeping what was told does not make the desk wait (finding 43). It is
never the device's own record and never goes into its backup. Opening tries the own record, then each told record
alone, then each restored record alone, under the same rules as for restored ones: a lock for a root key that the own
record has a lock for is left out of the others, and a lock that opens is taken as the device's own, which the device
then tells and backs up. So a root key's secret opens the recovery key at any home device, and the person can lock
there for a root key that was replaced.

A secret that the person replaced at one home device still opens the recovery key at another home device that has
a lock of its own for that root key, until that device is told and the person opens or locks there: a device's own
record is judged alone, and nothing told changes it.

What it does not give: a told record is signed by nobody, like every record of locks, so a home device in other hands
can tell a record that opens nothing. It displaces no other record and none of the device's own. A device that never
had a session with another home device is told nothing. A device that came back and never opened the recovery key has
no record of its own, so it tells none and its backups name none: `BackupState.lockedRootKeyCount` is 0 there and
`RecoveryKeyState.locks` shows every lock under another device's name, which is where the screen must warn.

### After an opening every epoch is wrapped for the device (part 2)

Not yet reviewed by the owner. Under ADR-136 an epoch that was wrapped only for lost devices became the new device's
own when somebody asked for it while the recovery key was open, so whatever nobody opened within the hour needed the
secret again. Now, when the recovery key opens on a home device, the broker looks through every epoch its store holds
and wraps each for the device itself, without anybody asking.

- **An epoch is the device's own only by its own word.** It is so where the epoch's record wraps the key for the
  device, or a grant that the device signed itself does, and that wrap opens. A grant that another device signed
  does not count: it may open nothing, and one that opens today may be followed by one that does not (finding 45).
- The store lists the epochs of which it holds no grant to the device's key group that the device itself signed
  (`ListEpochsWithoutGrant`, `BrokerToStore` 18), in ascending order of their names, a bounded number looked at for
  each answer. The broker reads each record and the grant with it. What is the device's own needs nothing. Else the
  key is taken as when the runtime asks, from another device's grant or the open recovery key (ADR-136), and the
  device grants it to itself, one item of its chain. Then the epoch is read once more, and counted as left if the
  store does not hold the device's grant. The rest is left.
- **The store keeps one grant for each device that signed one**, and `ReadEpoch` names the device whose grant is
  wanted first (finding 46). Before, the grant that came last stood for the key group. Grants do not sync today and
  a restore reads none: one enters a store by the device's own commit, or when a peer hands it over and the broker
  opened it. So this guards against a grant from another device that comes later by any way. If grants ever sync,
  the store must take the signer from the chain's link and not from what the grant says of itself. This changes
  `ReadEpoch` in place and is in the object store's index (`StoreIndex::FindGrantBy`).
- **At a bounded rate**: one epoch in 20 ms at most, and the grant of one is committed before the next is read, so
  one key is held open for this at a time.
- **What is left is listed**: `RecoveryKeyState` says whether a look came to its end, whether one is under way, how
  many epochs are left and names the first 16 by object and epoch. A device that only reads signs nothing, so there
  everything is left until the person says to go on and opens the recovery key again.
- **It survives a restart** because it is made from the store and not kept beside it: a device that came back counts
  at every start, with the recovery key shut, and a question about the state begins a new look where the last is
  older than ten seconds, so that what a restore or a sync brought since is counted too. A device that never came
  back and never opened the recovery key is never looked through.

What it does not give: the count is of this device's store, so an epoch whose record is not here yet is not in it.
A look that is cut off by a stop of the device is begun anew at the next start or opening, never continued, and an
opening during a look begins it anew at once. The
look reads every epoch record the store holds without a grant, also those the device was a reader of from the start,
which is a cost in time on a large store and none in what is signed. An epoch whose recovery wrap is not for the
recovery key the log names (a rotation, P54) is left.

## What this gives and what it does not

**A writer to the node that is no device of yours** can't add, exchange or hide a lock without the backup reading as
incomplete, and can't make the real one unread.

**A device of yours in other hands, not yet removed,** can still sign manifests. It brings its own records, which are
kept under its name and tried after the others have their turn. It can't displace another device's locks. It can bring
up to four records of eight locks each, so the screen may be shown that many more salts for a root key. The person
then gives the security key's PIN and a touch once for each salt tried. `ofDevice` lets the screen try the locks of
the devices the person trusts first. That choice is the screen's (P50) and is not built.

**A device that was removed** is treated the same: its backup at or below its cut is proven, its locks stay apart.

**A replaced root key's secret** opens the recovery key on a device that came back if some lost device's proven
backup holds only that key's lock, also when another lost device had a lock for a key that stands. ADR-136 refused
that. It is the price of a made-up lock closing nothing, and it ends when this device has opened and adopted a lock of
a key that stands. Whoever has the replaced key, its PIN and a copy of the node needs no desk for this at all (P54).

**An old backup.** A node that gives out an older manifest gives out the locks that one names. The checkpoint says the
backup is stale, as for everything else in it.

**Not changed:** the locks' own format, how a lock is made and opened, the hour it stays open, what being open does.

## Tests

`Tests/BrokerCoreTests/BackupTests.cpp`: the manifest names the record; nothing opens before the verdict; a record no
manifest names opens nothing; a named record that is left out or exchanged makes the backup incomplete; a backup
without locks is verified and said to hold none; after a second backup only the newer locks come back; a device that
only reads opens and keeps nothing new. From the review of this change: a lost record of locks does not take the
backup with it; locks come also when the backup is proven after its verdict; a lock made anew shuts out the old
secret. The review's `ReviewForgedLocksDoNotPushOutTheRealOne` is in and passes, with
one addition and nothing else changed: before it asks to unlock, the new device takes the center's chain back and
waits for the verdict, since that is when locks now come.
`Tests/BrokerCoreTests/RecoveryKeyTests.cpp`: a made-up lock for a root key that stands does not close the way through
a replaced key's lock in another device's record, and this device's own lock of a standing key does.

## Open

- A device that came back and never opened the recovery key names no locks in its own backups. `lockedRootKeyCount`
  0 says it at the backup desk; the second part of P53 says it where the person looks.
- A look through the epochs is not begun when a device that only read may write again: the person opens the
  recovery key again, or the keys opened meanwhile are granted when they are next asked for (ADR-136).
- Locks from a branch of a forked chain that a removal gives up later still count by their number in the chain. It
  touches that one device's locks only (the review's low point with finding 40).
- Home devices telling each other their locks is tested between whole brokers with real sessions and stand-in stores
  (`RecoveryKeyTests`), not between whole installations: the system tests' household has one home device, and a device
  that came back answers its store for every device it has a backup of, so it makes no session with one that lives on.
  The test belongs with the first system test of joining by a code (open since P46).
- The refusal of `PeerLocks` from a sender that is no home device is not shown by a test of its own: the test device
  that is no home device never sends one.
- The order in which the screen tries locks (P50).
- A device that only reads adopts no lock; it does at the first opening after it may write.
- The rotation (ADR-138, P54), which is what the list of names is for.

- The store believes what a grant says of who signed it as far as it believes the grant: a grant is an item of its
  signer's chain. A grant that a peer hands over in answer to a key ask (`KeepKeyGrant`) is kept once the broker
  opened it, and the broker does not ask whose chain it is on. Not looked at for this change.
- A device whose working key was renewed still signs under its own name, so its older grants stay its own.

## Numbers

ADR 137. Broker kept value 12 (`ToldLocks`), peer request 10 (`PeerLocks`), peer answers 10 and 11 (`PeerLocksTaken`,
`PeerLocksNotTaken`). `BrokerToStore` 18 (`ListEpochsWithoutGrant`). No new hash
kind, desk ask or `ServiceDetail`. Changed in place at version 1: `BackupManifest`, `RecoveryNote`, `RecoveryState`,
`RecoveredDevice`, `ShownLock`, `PeerRequest`, `PeerAnswer`.
