# ADR-073 — What the runtime service seals

**Status:** in force in the code. The owner asked on 2026-12-22 for the whole design to be built
without stopping for each choice, so what is settled here beyond the design was decided while
building and can be challenged.

**The formats and the code have had no independent review. Until an independent expert has reviewed
them, this protects no real secret.**

## Context

The object store must never hold plaintext
([Objects.md](../Objects.md#encryption-and-keys)). The runtime service is the process that hands the
store its bytes: the content an object writes, an app's components, and records of its own, which are
the intents an object kept, the answers it stored for an intent, and the list of programs it started.
[ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md) says where an epoch's key comes
from. This record says what is sealed with which key.

## Decision

### Content is sealed under the epoch's key

- **Every chunk is a chunk of ADR-049**: sealed with the cipher of ADR-038 under the key that
  `Crypto::WriterKey` derives from the epoch's key, the epoch and the writing device. One byte in
  front of the content says its form, 1, and is sealed with it. Large content has forms 2 and 3
  ([ADR-081](ADR-081-how-large-content-is-cut.md)). A chunk sealed by another writer or in another
  epoch does not open.
- **The runtime asks the broker for the key**: without an epoch to write, and with the epoch a chunk
  names to read. It keeps at most 64 keys in memory, wiped when dropped, and shares them with the
  loading of apps, so that an app's components cost one question.
- **Content whose key this device is not given is *not available***, and is never guessed at.
- **An epoch that ended before the commit is sealed again, once.** The broker refuses the version
  with *epoch ended*. The runtime then asks for an epoch again, seals the same content under it and
  commits. A second refusal is the call's outcome.

### The runtime's own records are sealed under the device's keeping key

- **The keeping key** is derived by the broker from the device's unwrapping key (ADR-072) and handed
  to the runtime when it starts. No other device has it.
- **A kept record and a stored answer are sealed with the same cipher**, under a key derived from the
  keeping key and a label for the kind of record. The record's name, or the intent, is the associated
  data. So a record that was changed, or moved to another name, is not taken, and an answer this
  runtime did not seal is not handed on.
- **Nothing is served before the key is there.** The runtime asks for it at start and again after a
  pause until it has it. Up to 64 calls that come first are held and admitted when it arrives; more
  are answered *busy*. The kept records and the started programs are read only after it.

### Where an object runs when nothing ranks its hosts

Without an answer from placement, the runtime tries this device first when it hosts the object, and
then the others. With the link cut, a call to an object hosted on both machines must not wait for the
unreachable one first.

## How it is tested

`Tests/RuntimeServiceCoreTests/SealedStoreTests.cpp`, against a model of the broker and the store:
the store holds no byte of what an object writes; the runtime's records are sealed under their names;
a changed or moved record is not taken; an answer this runtime did not seal is not handed on; a call
before the keeping key waits for it; an epoch that ended is sealed again once; content without a key
is not available; a chunk of another writer or epoch does not open. The suite's crash runs pass with
it.

`Tests/SystemTests/SealedStoreTests.cpp` runs the demonstrator between two whole simulated
installations and then searches every record of both stores for the apps' content, the components'
bytes and the runtime's records in the clear.

## What it does not do

- **The list of started programs is not sealed.** It holds the names of programs and no content of
  an object, and was left as it was to keep this change narrow.
- **A stored answer can't be read by another device or by an heir.** It is sealed for this device
  alone. A device that takes an intent over finds the answer unreadable and says *needs checking*
  ([ADR-060](ADR-060-the-runtime-service.md)). An heir is never given it
  ([ADR-077](ADR-077-who-decides-after-a-removal.md)).
- **The store sees sizes, names, times and who writes.** A chunk's length is the content's plus a
  fixed number of bytes.
- **Equal content under one key, epoch and writer gives equal chunks** (ADR-038).
- **A chunk sealed under an epoch that ended stays in the store**, named by no version, until the
  store is written anew ([ADR-114](ADR-114-the-store-is-written-anew.md)).
- **Keys cross IPC in buffers that are not wiped** (ADR-111).

## Alternatives

- **Seal the runtime's records under an epoch of their own.** Other devices would read them, which
  an heir needs. It makes the runtime a writer of an object nobody decides for, and waits for P22.
- **Let the store seal.** Then the store sees plaintext, which is what must not happen.
- **Refuse calls until the keeping key is there.** Every caller at start would see *busy* and retry;
  holding 64 costs less and loses nothing.

## What this forecloses

- The form byte in front of content, 1, and in front of a kept record, are part of what is stored. A
  new form takes a new number.
- The two labels, `NeuronCore runtime kept values 1` and `NeuronCore served intent reply 1`, are
  fixed for what was sealed under them.
