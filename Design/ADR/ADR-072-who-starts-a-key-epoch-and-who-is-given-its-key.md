# ADR-072 — Who starts a key epoch, and who is given its key

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

**The formats and the code have had no independent review. Until an independent expert has reviewed
them, this protects no real secret.** Everything in it is NeuronCore's own code (`Crypto`); nothing
in the product calls Windows's cryptography. The random bytes are the platform's (AGENTS.md R15).

## Context

[Objects.md](../Objects.md#encryption-and-keys) says that an object's content is encrypted under the
key of an epoch, that an epoch's key is wrapped for each device that reads and for the recovery key,
and that a new epoch begins when a reader leaves. [ADR-038](ADR-038-encrypting-what-is-stored.md),
[ADR-039](ADR-039-wrapping-a-key.md) and [ADR-049](ADR-049-epochs-grants-and-chunks.md) gave the
cipher, the wrap and the three records. Nothing used them: the broker answered *find an epoch* with a
name made from the object's, and the runtime wrote "no cipher" in front of the content.

Package P20 puts them to use. This record says what the identity broker and the object store do.
[ADR-073](ADR-073-what-the-runtime-service-seals.md) says what the runtime service does.

## Decision

### The broker holds the keys, the store holds the records

- **Only the broker opens a wrap.** It is the one process with the device's unwrapping key. The
  runtime is handed an epoch's key over IPC and never a wrap, and keeps it in memory alone.
- **An epoch record and a key grant are items of the object store**, of two new kinds, and each is a
  link of its signer's chain like a version. The broker commits one with `CommitKeyRecord`. A record
  that is not on its signer's chain is read under and never written under.
- **The store refuses what it can check without a key.** A version whose manifest names an epoch that
  the store does not hold, or that belongs to another object, is refused as *epoch missing* (204). A
  chunk that is not in the sealed form of ADR-049 is refused as a bad value. The form that said "no
  cipher" is gone from the code, so nothing can ask for it.
- **Sync carries epoch records** as a fourth kind of item that a store may ask for by name. A key
  grant does not travel: it is for one device, which asks for it.

### Who reads an epoch

An epoch that a device starts is wrapped for the recovery key, for every home device the log accepts,
for every node that hosts the object at that moment, and for the device itself. A node is a reader
only of what is placed on it.

The record names every hosting decision of the object that is in force, in ascending order, and the
position names every withdrawal in force that its signer had seen, and nothing else. [ADR-033](ADR-033-frontiers-in-layers.md) allows
1,024 withdrawals in force, so the position of an epoch record may hold 1,024 names where ADR-049 said
256. With 256, every write past that count would have started an epoch.

### When an epoch may be written under

The broker asks this for every write, and again when it signs the version, so that nothing is written
under an epoch which a removed device reads, however long ago the runtime asked for the key. An epoch
is written under only when all of this holds:

1. Its record is admitted on its signer's chain as the log stands. A removed device can't start an
   epoch for the others.
2. Its recovery wrap is for the recovery key that stands, and every wrap is of a kind the log accepts.
3. Every reader is a device the log names, and a reader that is a node hosts the object now.
4. No hosting decision it names has ended.
5. The rules agree (`Rules::MayWriteUnder`): no reader was removed or suspended since the position.

Otherwise the device starts a new epoch. It tries the object's last 8 epochs before it does. A
version under an epoch that fails this is refused with *epoch ended* (205), and the runtime seals
again under a new one (ADR-073).

When two rotations of the recovery key are made at one moment, the one with the lowest name among
those that count stands. Both devices then agree which epochs ended.

When two devices of the log name the same unwrapping key, the one with the lowest name is taken to be
the reader, in whatever order the two were learned.

### Handing a key out later

A device that became a reader after an epoch began asks a home device for the key
(`PeerKeyAsk`). The home device answers only if the asker may read the object now by the same test as
above, wraps the key for it in a key grant, commits the grant to its own chain, and sends it. **A
node hands no key on**, whatever it holds. The asker keeps the grant in its own store, so it asks
once.

To read, a device tries its own wrap in the record, then a grant it holds, then the home devices, one
after another, within the caller's deadline or 30 seconds.

### A machine that is put back gives no key twice

A restored disk image or a virtual machine's snapshot can make the generator give the same bytes
again. The content cipher has no nonce to repeat (ADR-038): it is derived from the key, the epoch,
the writer and the content. What could repeat is an epoch's key and the randomness of a wrap. Both
are hedged:

- **The epoch's key** is derived (HKDF) from 32 fresh bytes and the device's *hedging key*, over the
  record's head, the recovery key's name and the readers' names. The same bytes with other readers,
  another object, another place on the chain or another position give another key. So a key that
  comes back is the key of the same record for the same readers, and tells nobody anything new.
- **A wrap's randomness** is derived from 64 fresh bytes and the epoch's key, over the wrap's context
  and the reader. No two wraps share it.
- **The hedging key and the keeping key** (ADR-073) are derived from the seed of the device's
  unwrapping key, each under its own label and the device's name. The hedging key never leaves the
  broker.

### Limits

The broker keeps 1,024 epochs open at once and forgets all of them beyond that. An epoch has at most
256 readers and names at most 256 hosting decisions (ADR-049). An answer about an epoch is at most
2 MiB. A device whose record has no unwrapping key does not start, and a reader without a key this
build wraps for is answered *no wrap* (206).

## How it is tested

`Tests/BrokerCoreTests/EpochTests.cpp` runs two and three brokers on the simulated platform with a
stand-in for the store. It shows: an epoch is started once and every reader opens it; a removed
device and a host that left are not in the next epoch; a rotated recovery key begins one; a key is
handed out for its own object alone, and only to who may read; a node hands none on; a generator that
repeats gives no key and no wrap twice; a store that was put back gives no key again to other
readers; and the power failing at any step while an epoch starts loses and doubles nothing.

`Tests/ObjectStoreCoreTests` shows what the store refuses. `Tests/SystemTests` runs the
demonstrator's four steps and the crash runs with all of it, in simulation, and reads both stores
for any content in the clear.

Test vectors for the primitives are those of NIST, the IETF's RFCs and Wycheproof alone
(`Tests/CryptoTests/VectorLicenses.md`). The records of this package have samples written by a second
writer in Python (`Build/EncodingSamples.py`, `Build/ServiceCallSamples.py`, `Build/SyncSamples.py`).

## What it does not do

- **The device's own keys lie open in its store.** The signing key and the unwrapping key's seed are
  in the broker's record of the device. Whoever reads the disk reads every epoch the device reads.
  Keeping them in the TPM is P36 ([ADR-105](ADR-105-reaching-the-tpm-through-windows.md)).
- **IPC buffers that carried a key are not wiped** (AGENTS.md R15, left open in ADR-111). The key
  itself is wiped where the broker and the runtime hold it.
- **An heir can't read what the device before it sealed for itself** (ADR-073), and an heir's writes
  are P22.
- **Equal content under one key, epoch and writer gives equal bytes.** That is ADR-038's cipher: the
  store learns that two chunks are the same, and nothing else.
- **A chunk may stay behind without a version.** When an epoch ends between sealing and committing,
  the chunks sealed under it are stored and named by nothing. They go when the store is written anew
  ([ADR-114](ADR-114-the-store-is-written-anew.md)).
- **A grant is not withdrawn.** A device that held a key keeps what it read. The next epoch is what
  it does not get.
- **Nothing here has run on two real machines**, and MSVC is the only compiler CI builds it with.

## Alternatives

- **Let the runtime open wraps.** It would need the unwrapping key, in the process that also runs
  every instance's calls. Refused.
- **Take the epoch's key straight from the generator.** Simpler, and wrong on a machine that is put
  back: the same key would be wrapped for a set of readers that had changed since.
- **A counter in the store against repeats.** A store that is put back puts the counter back too.
- **Let any reader hand a key on.** A node would then decide who reads what is placed on it.

## What this forecloses

- The epoch record's position allows 1,024 names. Lowering it later would refuse records that exist.
- The labels of the derivations end in a version, `1`. A changed derivation takes a new label, and
  nothing held needs it: derived keys are never stored.
- Item kinds 4 and 5 of the store, sync's item kind 4, and the answers 204 to 206 are taken.
