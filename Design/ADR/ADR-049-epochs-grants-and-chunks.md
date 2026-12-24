# ADR-049 — The records of epochs, grants and chunks

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without
waiting for a review of each choice. What an epoch's record holds and who its readers are is the
owner's ([Objects.md](../Objects.md#encryption-and-keys)). The layouts are recorded here, and become
permanent with the first record that is kept.

## Context

[ADR-043](ADR-043-the-canonical-encodings.md) gives the rules every record is written by, and a
manifest that names a chunk's address, epoch and writer. [ADR-038](ADR-038-encrypting-what-is-stored.md)
and [ADR-039](ADR-039-wrapping-a-key.md) give the encryption and the wrap. This is what stands between
them: the records that carry a key to its readers, and the stored form of a chunk.

## Decision

The words *name*, *signer*, *place* and *position* are those of ADR-043. A **wrap** is the name of the key
group it is for, its algorithm as four bytes, and its bytes, at most 4,096.

**Epoch's record** (hash kind 6, at most 2 MiB): the *head*, which is object, name; signer; place;
position, of at most 1,024 names (ADR-072); hosting decisions, up to 256 names in ascending order; and the commitment to the key, 32
bytes; then the recovery key's wrap; then the readers' wraps, 1 to 256 in ascending order of their key
groups.

**Key grant** (hash kind 20, at most 32 KiB): the *head*, which is epoch, name; signer; place; position;
and optionally a hosting decision, name; then one wrap.

**Chunk** (hash kind 2, at most 4 MiB of content): the encrypted content as a length and its bytes, tag in
front.

- **A wrap is bound to everything the record says before its wraps.** The `info` of the wrap is the hash,
  as a *wrap context* (kind 21), of the kind of the record and its head, version included. A wrap that is
  copied into another record does not open, whether or not anybody checks the signature first.
- **A record is named by the hash of its bytes, and signed over its link on its signer's chain**
  (ADR-043, "The signing chain"), as every item with a place is.
- **The record commits to its key.** The commitment is `HKDF-Expand(epoch key, "NeuronCore epoch key
  commitment 1", 32)`. `OpenEpochKey` refuses a key that does not match it. Without it, a reader who was
  wrapped a wrong key would find that its reads fail, and would *write* chunks that no other reader can
  open, which nobody notices until the content is needed.
- **A wrap names the reader's key group, not the device.** The recovery key then needs no case of its own,
  and after a rotation the record says which recovery key it was wrapped for. The key-event log says whose
  group it is.
- **The recovery key's wrap is a field and not a member of the list**, so a record without one can't be
  written.
- **A wrapping group has one key.** X-Wing is itself made of two schemes, and has algorithm number 257.
  `WrapEpochKey` refuses a group of more: a wrap under one key of a group would be weaker than the group
  says, and combining several is another algorithm.
- **A grant is how a reader is added without a new epoch**: a cache device that fetches the object, or a
  node that joins its hosting set. It holds no commitment, because the epoch's record it names does.
- **A chunk says nothing of what it belongs to.** The manifest does. Nothing is passed as associated data:
  the writer's key already depends on the epoch's name, and so on the object, and on the writer.
- **There is no chunk without content.** An empty version has no chunks. What the runtime writes is never
  empty here: a byte for its form is sealed with the content
  ([ADR-073](ADR-073-what-the-runtime-service-seals.md)).

## What is worth a second look

- **4 MiB for a chunk** fits four times into the largest call and allows 256 GiB in one version. The chunking
  algorithm may cut far smaller, and can't cut larger; it is [ADR-081](ADR-081-how-large-content-is-cut.md),
  which does.
- **256 readers and 256 hosting decisions.** A grant can add to the first and not to the second.
- **Kinds 17 to 19 are left free.** They were kept for work going on at the same time.

## How it was tested

- **Against a second writer**, `Build/EncodingSamples.py`, for the three records, their names and the two wrap
  contexts, and Python's `hmac` for the commitment.
- **The rules are broken one at a time**, and every shorter length, an extra byte, another version and three
  changes of every byte are tried on each sample.
- **A wrap** is opened by its reader and the recovery key, and refused to another key, for another object,
  another position and another kind of record, and when it holds another key than the record commits to.
- **`Fuzz/EncodingFuzz`** has the three readers. In the container it ran on 9 million random changes of the
  samples under AddressSanitizer and UndefinedBehaviorSanitizer, without libFuzzer and so without coverage to
  guide it. CI runs it with libFuzzer.

The suite ran in the container under clang and g++. MSVC builds it in CI only.

## What this forecloses

- **Deleting a reader from a record.** Taking somebody out is a new epoch, as the design has it.
- **Hiding who can read.** The record shows how many readers an object has and which key groups they are, to
  whoever stores it. That adds the reading set of each object to what
  [Objects.md](../Objects.md#what-encryption-doesnt-hide) says a storage node can see.
