# ADR-081 — How large content is cut

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P24). It settles what [Objects.md](../Objects.md#deferred) left open: the algorithm, whether the cut depends on a
key, and whether sizes are padded. Like all cryptography here it has had no independent review.

## Context

A large file is cut where its content says, so that an edit changes few pieces. Whoever stores the pieces sees their
sizes. If everybody cuts alike, the run of sizes names a published file with nothing decrypted. That matters for the rented storage
node of the backup.

Backup programs meet this with a secret in the cutter, mostly a secret table for a rolling hash. **That does not hold.**
Truong and others computed the secret of five such programs, Borg, Restic and Tarsnap among them, from known or chosen
files and the sizes of their pieces
([*Breaking and Fixing Content-Defined Chunking*, 2025](https://eprint.iacr.org/2025/558)). What they propose instead makes
every decision with a pseudorandom function.

## Decision

### Every cut is decided by a pseudorandom function under a secret of the object

**At each byte the 64 bytes before it are hashed, and ChaCha20 under a secret key says from the hash whether the piece ends
there**, with a chance of one in 2^20 (`Crypto/ContentCut.h`). A piece has at least 256 KiB, unless it is the last, and at
most 4 MiB less one byte, which with its form fills a chunk. That gives about 1.2 MiB on average.

- **The hash** is the 64 bytes as a polynomial modulo 2^31 - 1, at two secret points. It rolls: one byte in, one out.
- **The decision** is the first four bytes of the cipher's key stream, with the two hashes as the first eight bytes of the
  nonce, the rest of the nonce and the counter zero. Its lowest 20 bits have to be zero.
- **The keys** come from a cut secret of 32 bytes, by HKDF with the label `NeuronCore cut keys 1`: 32 bytes for the decision,
  32 for the padding, and two numbers of 8 bytes for the points.
- **The cut secret** is derived when the content is first cut, from the epoch's key and the object's name, with the label
  `NeuronCore cut secret 1`. **The versions after it keep it**, also in a later epoch. Otherwise every cut would move when
  a device is removed.

### The size of the whole is padded

**A secret cut alone would hide little: the sizes of the pieces add up to the exact size of the file, which names a
published file nearly as well.** The build plan proposed no padding. This record goes against it, for that reason.

The content is rounded up to a size that keeps only its first few bits, by the rule called Padmé
([Nikitin and others, 2019](https://arxiv.org/abs/1806.03160)). That adds at most 12%, and from 1 MiB on at most 3.2%. All
files between 99 and 100 MB then have one of a few sizes. The padding follows the content, is a key stream under the padding key, and is cut
with the content, so its pieces look like the others.

### The first chunk is the layout

**A blob's manifest names its layout first, and then its pieces.** The layout holds the cut secret, the content's true
size and the size of every piece, and is sealed like the pieces. A reader finds a byte's piece without reading the ones before
it. The layout has the form byte 2 and a piece 3, where whole content has 1
([ADR-073](ADR-073-what-the-runtime-service-seals.md)), so none passes for another.

A manifest has room for 65,536 chunks, so a blob is at most about 80 GB.

## What it costs

- **Cutting runs at about 10 MiB a second** on one thread of a cloud machine, g++ at `-O2`. A film of 1 GiB takes a
  minute and a half, once. Vector instructions would make it faster and cut in the same places.
- **An edit makes about three new chunks**: its piece, the last one with the padding, and the layout, and now and then one more.
  The manifest is new as well, 96 bytes for each piece.

## What a storage node still learns

- About how large each blob is, how many pieces it has, and which of them change when.
- **The exact size of small content**, which is one chunk and is not padded.
- That content is regular. A long run of one byte is cut into pieces of one size, whatever the secret.
- Nothing about where the cuts would be in a file it knows, as long as ChaCha20 is a pseudorandom function.

## What this leaves open

- **A new epoch or another writer seals every piece again.** The cuts stay, but a chunk's name changes with its
  key, so the first edit after a device was removed sends the whole blob. The design lets a version name chunks of earlier
  epochs and other writers. The broker refuses that today, since it can't tell which chunks an earlier version named.

How an app writes such content was open here too. It is settled in [ADR-126](ADR-126-large-content-from-an-app.md) and
[ADR-127](ADR-127-an-edit-names-what-it-did-not-touch.md).

## How it was tested

On Linux with g++ 13, AddressSanitizer and UndefinedBehaviorSanitizer. MSVC runs in CI.

- `Tests/CryptoTests/ContentCutTests.cpp` holds the secret and the cuts against a Python program written from this record,
  with the real bounds and with small ones.
- `Tests/RuntimeServiceCoreTests/LargeContentTests.cpp`, which was `BlobSealTests.cpp`: a blob comes back however it was handed over, ten bytes put in the middle of
  sixty pieces' worth make at most four new chunks, and a piece in another's place, another key's or a layout that does not
  add up is refused. The bounds are 256 times smaller, since the real ones take minutes under the sanitizers.
- 768 MiB of made content with the real bounds, once, by hand: 618 pieces, 1,273 KiB on average, 16 of them at the
  largest size, where 2.4% of them were to be expected.
