# ADR-136 — The locked recovery key

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23.
The owner chose where the secret comes from (D13 in the build plan: a secret from the root security key). Everything
else here is a choice of the build. **The format and the code have had no independent review of their cryptography.
Until they have, this protects no real secret.** [ADR-137](ADR-137-locks-that-the-backup-proves.md) changed how a
machine that comes back takes the locks, how they travel between home devices and what an opening wraps, and closes
those points of "Open" below.

## Context

Every object key is wrapped for the recovery key, which is a key pair ([Objects.md](../Objects.md#encryption-and-keys)).
Its private half is what lets a new device read your objects after every old device is gone. The design says that it
"is stored encrypted so that either root security key can unlock it, and no device keeps it unlocked", and that it is
re-locked when a root key is replaced. Until now nothing made, kept, backed up or opened it: a recovery (ADR-083)
brought every byte back and could open nothing that was encrypted for the lost devices alone.

Three things shape the decision.

- A storage node holds the locked key for years, and whoever takes a node's disk has it for good.
- A root security key signs key events. The secret that opens the recovery key must not be something that a
  signature, or a touch without the PIN, gives away (ADR-104, [Identity.md](../Identity.md), "Every use of a root key
  needs its PIN").
- There is no security-key hardware in the build yet (P36). What is built now must leave only the source of the secret
  open.

## Decision

### What a lock is

The private half of the recovery key is 32 bytes, the seed its X-Wing key is made from. **It is locked once for each
root key, each time under a secret of its own**, and the locks are one record (`Encoding/RecoveryKeyLocks.h`, hash
kind 49): the identity, the name of the recovery key as the key-event log names it, and at most 8 locks in ascending
order of root key, salt and sealed bytes. Two locks may differ in the sealed bytes alone: one of them is somebody's
forgery, and only the secret tells which, so both are kept and both are tried. A lock is the root key's name, the kind of its secret, a salt of 32 bytes and 48 sealed
bytes.

- The secret is 32 bytes. For a lock of kind **security key after PIN (1)** it is what the root security key gives
  for the lock's salt **only after its PIN**: never the secret it gives on a touch alone, and never asked for together
  with the signature of a key event. Asking the security key is P36's; nothing here does it. **What the security key
  is given is never the lock's salt itself**, which after a recovery is what a node chose, but a hash of a label of
  our own, the identity, the recovery key, the root key and the salt. So a node can't have the key asked for a secret
  that some other use of the same credential rests on. This is fixed now because every lock made otherwise would
  have to be made again.
- **Since [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md), proposed**, the secret comes from a credential of
  its own on the root security key, not from the one that signs. A lock will also hold that credential's ID and public key.
- A lock of kind **stand-in (2)** is made under bytes a test or the fixture tool made up. **A broker makes or opens a
  stand-in lock only where its own device keys lie open in the store**, which is so for fixture keys and for nothing
  else. Since [ADR-144](ADR-144-unlocking-a-device.md) that is: or where the device's own lock is a stand-in's. A lock says its kind, the kind is bound into the lock, and a secret is tried only against locks of the kind
  it is said to be: a stand-in never passes for a security key's secret.
- The key of a lock: HKDF with HMAC-BLAKE2b, extract with the salt over the secret, expand to 44 bytes (key and nonce
  of ChaCha20-Poly1305) with what the lock is bound to: a label used for nothing else, the identity, the recovery
  key's name, the root key, the salt and the kind. The same bytes are what the cipher is told beside the seed. So a
  lock moved to another identity, recovery key, root key, salt or kind does not open, and no key is used for two
  different seeds: the recovery key's name fixes the seed.
- **Nobody signs the record.** What shows that a lock was not exchanged is checked after it opens: the seed must
  give exactly the recovery key that the log names. A seed of any other key is thrown away and the answer is the
  same as for a wrong secret.

### Where the locks are

- On a home device: the broker's kept value 11.
- On the **backup node**, as an item of kind 9, sent first in every backup, before the manifest (`Backup::Publish`).
  The same locks are the same item, so it is sent once until a lock changes. The checkpoint node is not sent it.
- A machine that comes back (ADR-083) reads every item of that kind the backup node gives, at most 16, keeps the
  locks that are of its identity and of the recovery key the log names now, at most 8, and commits them with its
  device keys. It can't tell a lock that opens from one that does not; the secret does, later. When there are more
  than it keeps, the locks of root keys that stand go first. **When the node had more records than are read, more locks than are
  kept, a record it listed and did not give, or no list to give, the person is told** (`RecoveryState.areLocksCut`, kept in the recovery note): the lock that
  opens may be among those left out.
- A backup carries only the locks of root keys that stand. `BackupState.lockedRootKeyCount` says how many root keys
  have one: with 0 the backup still ends as done, and brings back nothing that was encrypted for lost devices.
- The fixture tool locks the recovery key of a fixture for both root keys under stand-in secrets made from the seed
  (`Tools/FixtureCore/FixtureKeys.h`), on the center, which is the home device.

### Opening it

At desk 5 of a device (`Encoding/BackupDesk.h`, asks 13 to 16; `BrokerCore/RecoveryKey`):

- **AskUnlockRecoveryKey** {root key, kind, secret}. The broker tries the locks of that root key and kind. Refused
  with detail 250 when none opens to the log's recovery key. A device that only reads after a recovery may unlock.
  **The secret of a key that is no root key any more opens nothing while a root key that stands has a lock on this
  device.** Where only such locks are left it is the person's last way to their content, and it stays.
- While open, the private half is in the broker's memory **for at most one hour, and never across a start**.
  **AskForgetRecoveryKey** shuts it at once. A recovery key that the log has replaced since is not used.
- **AskLockRecoveryKey** {root key, kind, salt, secret}: while it is open, lock it again for a root key that stands.
  The new lock takes the place of that root key's old one; locks of keys that are no root keys any more are dropped
  from the device's record. Refused with detail 251 when the key is shut or the device holds no locks, and on a
  device that only reads. This is how a replaced root key gets its lock: unlock with the one that is left, lock for
  the new one. They are two uses of two security keys, each after its PIN, and neither is the signing of the event.
- **AskRecoveryKeyState**: whether it is open, and each lock's root key, kind and salt, and whether that key is a
  root key as the log stands. The salt is what the screen hands the security key. The sealed bytes stay in the
  broker.

### What being open does

When the store has an epoch that is wrapped for no key of this device and no grant for it, and the recovery key is
open, `EpochKeys` opens the wrap that every epoch has for the recovery key. **A device that may write then wraps the
epoch key for itself**, as a key grant on its own chain, so the recovery key is needed for each epoch once. A device
that only reads signs nothing: it knows such a key for as long as the recovery key is open and forgets it with it.
Once it may write, the next time the epoch is asked for it signs the grant it could not sign before.

### What counts for the milestone

Making (the fixture), locking, backing up, coming back and unlocking are built and tested with stand-in secrets. A
whole recovery in the system test now ends with the new device reading the key of content that was encrypted only
for the two lost devices. The rotation of the recovery key, with a new epoch for every object, is not built.

## What a storage node, a thief and a loss can do

**What the backup node sees.** The identity's name, the name of the recovery key (which the log it holds says too),
and for each lock which root key it is for, its kind, its salt and 48 bytes it can't read. It sees how many locks
there are and when they change, so it learns when a root key was given a new lock. Whoever reads the backup with a
root key's permit (ADR-082) sees the same.

**What someone with the locks and no security key can try.** Guess a 32-byte secret, which is not a thing to try.
The PIN can't be tried against the locks: the secret is made inside the security key from a key that never leaves it,
and the PIN is checked there, where a few wrong tries lock the key. With the security key and without its PIN, what
the key gives is by design another secret, which opens nothing. A node can withhold the locks, or give old ones; it
can't make a lock that opens to a key the log does not name. A lock is symmetric cryptography with 256-bit keys, so
storing it for a later quantum computer gains nothing. **Not covered:** someone who has kept a copy of the locks and
later gets a root security key and its PIN opens them, and with them every backup made before the recovery key is
rotated. That is the limit [Identity.md](../Identity.md) accepts ("A disclosed recovery key"), and rotation is its
remedy.

**When a security key is lost or its root key is removed.**

- The lock of the other root key opens the recovery key as before. The new root key gets a lock by unlocking and
  locking again, on a home device that holds the locks.
- **The old lock of the removed key stays on the backup node until the recovery key is rotated.** A node never
  deletes, and a later backup only adds the new record. Whoever has the removed security key, its PIN and the node's
  copy still opens the recovery key. Removing a root key because it may be in other hands therefore calls for a
  rotation, which is not built. No new copy is made: a backup leaves the lock of a replaced key out, so a node named
  after the replacement never gets it, and on a device its secret opens nothing while another root key has a lock.
- A device that holds no locks can't make one: a root key that is replaced there gets no lock, and nothing says so
  but the state at the desk. Before a real identity exists, the screen must show when fewer root keys can open the
  recovery key than there are root keys, and every home device must hold the locks.
- If the locks exist for one root key only and that key is lost, nobody can open the recovery key again. Devices
  that are alive still read with their own keys; after a total loss, what was encrypted for the lost devices is gone.

## Open, named so that nobody takes it for done

- **Not reviewed** by the cryptographer the owner arranges, and not by the owner. The security reviewer of this
  project reads it before it merges.
- **Asking a real security key** (P36): which FIDO2 extension, that it is the after-PIN secret, that the request is
  never joined with a signature. Until then only stand-in locks exist, and they protect nothing.
- **Rotation**: a new recovery key and a new epoch for each object, and what happens to old locks. After M2.
- **Locks do not travel between home devices.** A lock made on one home device reaches the others only through a
  recovery. With two home devices their backups can carry different records; a recovery keeps the locks of all it
  reads.
- **The manifest does not name the locks, and this is a condition for real use, not a convenience.** A node takes
  an item of this kind from any machine that may write there, and the names in a lock are known to every device of
  the household. So a stolen device can put 16 records on the node whose names come before the real one's, and the
  real lock is never read: the person gives the right secret and nothing opens, after a total loss for good. The
  machine says that locks were left out and can do no more. A node can also leave the locks out or give old ones,
  and the backup still reads as verified: the verdict of ADR-083 says nothing about them. The cure is that the
  backup's manifest, which its device signed and a restore proves, names the current record, that each device's
  record is kept apart from the others', and that a manifest naming locks which don't come gives *incomplete*. It is
  a pull request of its own after P48, which changes the backup records. The security review's test for it,
  `ReviewForgedLocksDoNotPushOutTheRealOne` (16 forged records), can't pass before that and is left out of the suite
  until then (`/mnt/project-files/review/p25-recovery-key-tests.patch`, finding 30). A larger bound is no remedy:
  each forged salt costs the person one more use of the security key. A forged lock under the name of a root key
  that stands also closes the last way through a replaced key's lock, since that way is open only while no standing
  root key has a lock on the device. The manifest cures that too.
- **A secret said to be a security key's is 32 bytes like any other.** The broker can't tell one from bytes the
  runtime made up. While the recovery key is open, a hostile runtime can have a lock made that it opens itself, and
  the next backup carries it. That is within what a hostile runtime can do anyway, but it outlives the runtime.
- **The hour.** Epochs are opened when something asks for them. What nobody asked for within the hour needs the
  secret again; nothing lists what is still unopened, and nothing sweeps all epochs while the key is open. **An
  object nobody opened in that hour is lost if the root keys go before the next unlock.** Before the first real
  identity, an unlock on a device that may write must wrap every epoch for the device, with a list of what is left
  that outlives a start.
- **The secret crosses the runtime** on its way from the screen to the broker, as everything at the owner's door
  does (ADR-076), and lies in buffers that are not wiped.
- **While it is open, whatever may ask the broker for an epoch key gets it**, for any object in the store.
- **Timing.** The lock's key is made with HKDF from the secret, and HKDF's time follows key bits on some AMD
  processors (found by the timing tests, PR 100). Not looked at for this use.
- A kept secret kind other than open keys does not exist yet, so "only where keys are fixture keys" can't be tested
  the other way round: no broker in any test has keys that are not fixture keys.

## Numbers

Hash kind 49. Node item kind 9. Broker kept value 11. Service details 250 (not opened) and 251 (shut). Desk 5:
requests 13 to 16, result 8.
