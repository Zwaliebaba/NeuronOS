# ADR-038 — Encrypting what is stored, and deriving keys

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without
waiting for a review of each choice. What the algorithms must give is the owner's
([Objects.md](../Objects.md#what-the-algorithms-must-give)); which ones give it is recorded here.

## Context

[Objects.md](../Objects.md#encryption-and-keys) encrypts each chunk under a subkey of its writer,
derived from the object's key for the epoch and the writer's device identity. It asks that
encrypting never depends on a number the device has to remember, because a store can be put back to
an earlier state. A nonce is therefore worked out from the content, or is random and long. It leaves
open whether a ciphertext must also commit to its key, and notes that none of this can be put right
once data has left the owner's devices.

## Decision

- **Keys are derived with HKDF (RFC 5869), on HMAC (RFC 2104) with BLAKE2b-512.** BLAKE2b is the
  hash that is already here, and this HKDF is the one the Noise framework prescribes with it, which
  [Vision.md](../Vision.md#open-topics) names as the pattern for the session. So there is one
  derivation for both, and SHA-2 is not needed for either.
- **Stored content is encrypted with SIV** (Rogaway and Shrimpton, 2006), built from two parts that
  are here anyway. The tag is HMAC-BLAKE2b, cut to 32 bytes, over the size of the associated data
  as eight bytes, little-endian, the associated data and the content. The content is then encrypted
  with XChaCha20, block 0 onwards, with the first 24 bytes of the tag as its nonce. What is stored
  is the tag followed by the ciphertext: 32 bytes more than the content.
- **A writer's key is `HKDF-Expand(epoch key, "NeuronCore writer key 1" || epoch || writer, 64)`**:
  the first half for the tag, the second for the cipher. The epoch is named by the hash of its
  record, and the writer by the hash of the key event that added the device. The number in the label
  is the version of the whole construction. A change to any part of it is another label.
- **It commits to its key.** Two different sets of key, associated data and content that give one
  tag are a collision in a 32-byte cut of HMAC-BLAKE2b, which takes about 2^128 work. That closes
  the question the design left open, now rather than when somebody else can write. It also means
  that two readers who were handed different keys for one epoch cannot both open a chunk of it.
- **ChaCha20-Poly1305 (RFC 8439) is for keys that never reach a disk**: a wrap, whose key is used
  once, and the session, which numbers its datagrams under a key that dies with the process. It
  breaks outright on a repeated nonce, and commits to nothing, so it does not touch stored content.
- **A secret of a fixed size is held in `SecretBytes`**, which wipes itself and cannot be copied.
- **BLAKE2b takes a message in pieces** (`Blake2bStream`), which
  [ADR-003](ADR-003-blake2b.md) had left until something needed it. HMAC does. The one-part and
  two-part functions are now written on it, so every known answer they had runs through it.
- **None of this names or signs a thing**, so what is hashed here carries no kind (AGENTS.md R28).
  Each hash is under a key. The chunk's address is still `HashOf(HashKind::Chunk, ...)` over the
  stored bytes, and is the caller's.

### What was weighed and not chosen

- **XChaCha20-Poly1305 with a random nonce.** It meets the design's second option, and libraries
  everywhere have it, with published answers for the whole. It rests on the generator never
  repeating, which a virtual machine put back to a snapshot can break in the same way as a counter,
  and it does not commit to its key. Encrypting a chunk again after a crash would give it another
  name. This is the closest alternative, and the one to go back to if the lack of published answers
  for the whole of SIV here weighs more.
- **AES-GCM-SIV (RFC 8452) and AES-SIV (RFC 5297).** Both are standards. AES without table lookups
  needs the processor's instructions, which the baseline of AGENTS.md R17 does not have on either
  processor, or bit-slicing, which is slow and easy to get wrong. AES-GCM-SIV does not commit to its
  key either.
- **BLAKE2b's own keyed mode instead of HMAC.** It saves one or two compressions a message. It would
  be a second way to use a key with the hash, and the session needs HMAC in any case.

## How it was tested

- **Published answers, in the suite.** RFC 8439: the block of 2.3.2, the encryption of 2.4.2, the
  authenticator of 2.5.2 and its edge cases 7 to 11 of appendix A.3, the authenticated cipher of
  2.8.2. Project Wycheproof: all 316 cases of ChaCha20-Poly1305 with a 12-byte nonce, and all 306 of
  XChaCha20-Poly1305 with a 24-byte one, which reach HChaCha20. The owner approved both sources on
  2026-12-22 (`Tests/CryptoTests/VectorLicenses.md`).
- **Answers from other implementations, in the suite**, where no document publishes any: HMAC and
  HKDF over BLAKE2b from CPython's `hmac` and `hashlib`, the HKDF ones agreeing with
  pyca/cryptography; and SIV as a whole from a Python program written from this ADR on CPython's
  `hmac` and OpenSSL's ChaCha20.
- **In the container and not in the tree**, because an Internet-Draft is not among those sources: the
  XChaCha draft's answer for HChaCha20.
- **3,000 random messages** up to 3,000 bytes gave the same bytes as the Python program for SIV and
  as OpenSSL for ChaCha20-Poly1305.
- **Negative tests**: every single changed bit, a wrong key, epoch, writer or nonce, other
  associated data, a tag cut short and buffers of a wrong size are refused, and what comes out is
  zeros.

The suite was built and run in the container under clang, and under g++ with AddressSanitizer and
UndefinedBehaviorSanitizer. MSVC builds it in CI only, in Debug and Asan. **Release was not built
with MSVC, and no timing was measured on any build**: that the code is free of branches and lookups
on secrets is a claim from reading it ([Vision.md](../Vision.md#open-topics), "Assurance for the
cryptography"). [ADR-101](ADR-101-secrets-and-the-optimized-build.md) has since shown it of the
machine code of MSVC's Release on x64. Nobody but its author has reviewed it, so it is not yet trusted with a real secret
(AGENTS.md R15).

## What this forecloses

- **The same chunk written twice by one writer in one epoch shows as the same chunk.** The design
  accepts that. Nothing else about the content shows but its size.
- **Content is read twice to be sealed, and decrypted before it is known to be authentic.** `Open`
  gives nothing back until the tag is right. A chunk therefore has to fit in memory, and cannot be
  read as it streams in.
- **There is no published answer for the whole of SIV as built here**, only for its parts. Anybody
  who writes a second implementation has the answers in `ContentCipherTests.cpp`.
- **The chunk's own format is not here**: its encoding version, what goes in the associated data,
  and padding. They are in [ADR-049](ADR-049-epochs-grants-and-chunks.md) and
  [ADR-081](ADR-081-how-large-content-is-cut.md).
