# ADR-039 — Wrapping a key for a reader

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without
waiting for a review of each choice. That a wrap takes breaking two schemes, one of today's and one
believed to hold against a quantum computer, is the owner's
([Objects.md](../Objects.md#what-the-algorithms-must-give)). Which two, and how they are put
together, is recorded here.

## Context

The key of an epoch is wrapped once for each reader and once for the recovery key. The wraps go to
the off-site backup and stay there, so whoever keeps a copy can wait for a better computer. A wrap
made today has to hold then, and an epoch is as weak as its weakest wrap.

AGENTS.md R15 wants a published, analyzed construction. Putting two schemes together is exactly
where a home-made one goes wrong: a combination can lose what each half has.

## Decision

- **A wrap is HPKE** (RFC 9180) in base mode, with one message to a key, in the suite X-Wing
  (0x647A), SHAKE256 (0x0011), ChaCha20-Poly1305 (0x0003). `WrapFor` and `Unwrap` in
  `Crypto/KeyWrap.h` are the whole of it. The bytes are the encapsulation, the encrypted key and
  the tag: 1,168 bytes for a key of 32.
- **X-Wing** (draft-connolly-cfrg-xwing-kem-11) is X25519 and ML-KEM-768 as one encapsulation. Its
  paper (Barbosa and others, 2024) proves that it holds as long as either half does, with the hash
  modelled as a random oracle. ML-KEM-768 is FIPS 203, and X25519 is RFC 7748.
- **SHAKE256 derives, and not HKDF.** ML-KEM and X-Wing need Keccak in any case. HPKE's one-stage
  derivation with it is one call and has published answers for this exact suite. Every other
  derivation in NeuronCore stays HKDF on BLAKE2b
  ([ADR-038](ADR-038-encrypting-what-is-stored.md)).
- **A reader's key is one key of one algorithm.** The public key has 1,216 bytes and holds both
  halves. The private key is a seed of 32 bytes from which both are worked out. A format therefore
  writes one algorithm number for the pair, and never two keys that a reader has to know belong
  together: nobody can then use one of them alone, which would be the weakest wrap in the epoch.
- **The caller says what the wrap is for** through `info`: for the key of an epoch, the object and
  whatever else the epoch's record fixes before its wraps. A wrap moved to another record does not
  open.
- **The private key of ML-KEM is only ever a seed.** The standard's long form is never read, so the
  checks it needs do not exist and can't be forgotten.
- **No division on a secret.** Dividing by q is a multiplication and a shift, exact for every number
  that can occur, which the code asserts when it is compiled. The division whose time gave keys away
  elsewhere (KyberSlash) has no place to be.
- **Randomness is an argument.** `Crypto` has no generator. The caller hands over 64 bytes of the
  port's (AGENTS.md R15), and the same 64 bytes give the same wrap.

### What was weighed and not chosen

- **An own combination of X25519 and ML-KEM through HKDF.** It would not depend on a draft,
  and would need a proof of its own. X-Wing is still an individual draft: the revision of September 2026
  has no date for becoming an RFC. What it computes has not changed
  since ML-KEM was final, it ships in Apple's CryptoKit and in BoringSSL, and an algorithm number is
  how it would be replaced.
- **ML-KEM-1024.** X-Wing exists for 768 alone, and FIPS 203 recommends 768 as the default.
- **P-256 in place of X25519**, which is the curve a TPM has. See below.

## A device whose key is in hardware

Key hardware unwraps with P-256 or RSA, and not with X25519. So the day a device's first half is
really in its hardware, its wrap is another algorithm: HPKE has MLKEM768-P256 (0x0050) for it, which
is the same shape. **What is here serves the recovery key, which is software by design, and the
software keys that stand in for hardware in the prototype**
([Identity.md](../Identity.md#principals)). It does not give the property that a copied disk is
useless. Two wraps for one device, one under each half, would be wrong: either would open the epoch.

## How it was tested

- **Published answers, in the suite** (`Tests/CryptoTests/VectorLicenses.md`). RFC 7748: sections 5.2,
  with the thousand iterations, and 6.1. NIST's ACVP server: a key generation and an encapsulation. Project
  Wycheproof: all 518 cases for X25519, and the 21 for ML-KEM-768 that aim at a known mistake.
- **The wrap against somebody else's HPKE.** X-Wing and this suite have published answers in
  Internet-Drafts only, which the owner has not approved for the tree. The suite holds one wrap that this
  code made and Python's `cryptography` 50, whose HPKE and ML-KEM are other people's, opened. In the
  container, 200 random messages went each way between the two.
- **SHA-3 and SHAKE against CPython's `hashlib`** at twelve sizes either side of each rate.
- **In the container, and not in the tree**: draft-ietf-hpke-pq's public key, encapsulation, secret and
  first message for this suite; every ML-KEM-768 case of NIST's server that this interface can express, 25
  key generations, 25 encapsulations and 10 checks of a public key; the accumulated answer of 10,000 keys
  that Go's `crypto/mlkem` holds itself to; and the rest of Wycheproof's ML-KEM-768 cases, 245 for
  encapsulation, 100 for key generation and 161 for decapsulation in all. Cases for inputs of a wrong length
  were left out, because the type of the argument refuses them.
- **The implicit rejection** was wrong at first, and the vectors found it: the mask that picks
  between the two secrets was not all zeros for an honest ciphertext.
- **Negative tests**: one changed bit in every byte of a wrap, another reader, another info, other
  associated data, wrong sizes, a public key with a number at the modulus, and points of small order.

The suite was built and run in the container under clang, and under g++ with AddressSanitizer and
UndefinedBehaviorSanitizer. MSVC builds it in CI only, in Debug and Asan. **Release was not built
with MSVC and no timing was measured.** An optimizer can put a branch where the source has none, so
constant time is not established until it is measured on the build that ships
([Vision.md](../Vision.md#open-topics)). [ADR-101](ADR-101-secrets-and-the-optimized-build.md) has
since done that for unwrapping on x64, and not for wrapping or for the making of a key. Nobody but its
author has reviewed it (AGENTS.md R15).

X-Wing and HPKE were written from their drafts' own sources. X25519, SHA-3 and ML-KEM were written from
knowledge of their standards, before the texts could be reached from the container. It is the answers above
that hold them to the text, and not a reading of the code against it line by line. What FIPS 203 asks beyond
its results was then read and is met: the check of a public key (section 7.2), no floating point, and
intermediate values that are wiped (section 3.3).

## What this forecloses

- **A wrap does not say who made it.** The signed record around it does.
- **ChaCha20-Poly1305 does not commit to its key**, so a dishonest writer could make a wrap that
  opens to one key for one reader and another for the next. What is encrypted under an epoch's key
  commits to it ([ADR-038](ADR-038-encrypting-what-is-stored.md)), so at most one of the two could
  read any chunk.
- **The format of an epoch's record is not here** but in [ADR-049](ADR-049-epochs-grants-and-chunks.md).
  Nor is how the recovery key's private half is locked under a root security key, which is deferred with
  the security-key profile ([Identity.md](../Identity.md#deferred)).
