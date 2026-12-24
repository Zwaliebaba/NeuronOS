# ADR-003 — BLAKE2b, without a key, written here

**Status:** accepted. The algorithm is the owner's choice
([Objects.md](../Objects.md#what-an-object-is)); what this records is how it is built and tested
(AGENTS.md R15).

## Context

A hash names an interface by its canonical encoding and a component by its file
([Components.md](../Components.md#interfaces)), and the design fixes it as BLAKE2b with a 32-byte
result. Cryptography is written here (AGENTS.md R14, R15), and an algorithm is recorded by ADR.

This ADR is about the primitive, which hashes the bytes it is given. What is hashed to name a thing
is its kind followed by its bytes, and that is [ADR-008](ADR-008-a-hash-and-its-kind.md).

## Decision

- **BLAKE2b as RFC 7693 specifies it**, sequential, with no key. The size of the result, 1 to 64
  bytes, is part of the function, as the RFC has it: a shorter result is a different hash and not
  the front of a longer one. `Neuron::Crypto::Blake2b256` is the 32-byte one, and the design's
  "hash" of a thing is that function over the thing's kind and its bytes
  ([ADR-008](ADR-008-a-hash-and-its-kind.md)).
- **The whole message is given at once**, as one run of bytes or as two that are hashed as if they
  were one. [ADR-038](ADR-038-encrypting-what-is-stored.md) has since added hashing in pieces,
  `Blake2bStream`. Everything hashed so far is already in memory: an interface's description, a
  component's file.
- **Written from the RFC**, using its names, and not from another implementation.
- **Nothing depends on the message but the result.** There is no branch, loop bound or memory index
  that a byte of the message decides. BLAKE2b is built that way; the code does not undo it.
- **Hashes are compared with `Neuron::Crypto::ConstantTimeEqual`**, which looks at every byte and
  gathers the differences without a branch.

## How it was tested

- **RFC 7693's own answer**, from its appendix A: BLAKE2b-512 of `abc`.
- **Further answers from CPython 3.13's `hashlib`**, which is the BLAKE2 authors' implementation and
  shares no code with this one: the empty message, `abc` at result sizes 1, 20, 32 and 48, a
  million bytes, and messages of 1, 3, 127, 128, 129, 255, 256, 257 and 1024 bytes. Those sizes are
  where the handling of blocks changes.
- **Negative tests**: one changed bit changes the hash, a trailing zero byte changes it, a result
  size the function does not have is refused with nothing written, and nothing outside the result
  is written.
- **The RFC's appendix E self-test is not run.** Half of it hashes with a key, and there is no key
  here.

## What this forecloses

- **BLAKE2b with a key** — a MAC — is not here. Adding it is new cryptographic code that handles a
  secret: it needs the wipe R15 asks for, and the RFC's appendix E becomes its known answer.
- **Hashing in pieces** is not here, beyond the two parts [ADR-008](ADR-008-a-hash-and-its-kind.md)
  added. It came with ADR-038.
