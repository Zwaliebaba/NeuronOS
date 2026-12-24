# ADR-102 — Checking ECDSA on P-256, for keys in hardware

**Status:** accepted. The build plan's package P35 ([BuildPlan.md](../BuildPlan.md)). The owner
asked for the design to be built without stopping for each choice (2026-12-22).

## Context

A device's own key lives in its TPM, and a root key lives in a security key
([Identity.md](../Identity.md#keys-signatures-and-algorithms)). Each one signs only with the schemes
it was built for. Every TPM 2.0 that Windows 11 asks for signs ECDSA on P-256, and every FIDO2
security key signs it as COSE's ES256. Few of either sign Ed25519
([ADR-030](ADR-030-ed25519.md)). Some security keys offer EdDSA, but not all do, and no common TPM
does. So the key-event log has to hold signatures made with ECDSA on P-256, and every device has
to check them the same way (AGENTS.md R21, R25).

Nothing here signs. No P-256 key is made or kept in software, so the code has no secret to protect.

## Decision

**Checking ECDSA as FIPS 186-5 section 6.4.2 specifies it, on the curve P-256 of SP 800-186, given
the digest.** It is `Crypto/EcdsaP256.h`, and outside `Crypto` it is reached only through
`VerifySignature` under **algorithm number 3**, `EcdsaP256`. For that number, the digest is the
32-byte `Hash256` itself, and nothing hashes it again. How keys and signatures are written down,
and how a TPM's and a security key's output becomes that form, is
[ADR-103](ADR-103-how-a-p-256-key-and-signature-are-written.md).

**The verifier's choices are fixed here** and never change under number 3. A signature is
accepted when:

1. **The public key is the uncompressed form of a point on the curve.** Its prefix is 0x04, x and y
   are each below p, and y² = x³ − 3x + b. P-256's cofactor is one, so that is SP 800-186's full
   validation, and the point at infinity can't be written this way. `IsEcdsaP256PublicKey` makes
   this check alone, so a key can be refused when it enters a log rather than when it is first
   used.
2. **r and s are each at least 1 and below n.**
3. **R = u1·G + u2·Q is not the point at infinity, and R's x modulo n is r**, where
   w = s⁻¹ mod n, u1 = e·w and u2 = r·w. e is the digest read as a big-endian number. It is 256 bits,
   n is 256 bits, so no bits are cut.

**s is not required to be low.** Both (r, s) and (r, n − s) are genuine. A TPM or a security key
gives either, and refusing the higher one would refuse half of what the hardware makes. So unlike
Ed25519 (ADR-030, rule 1), a signature here is not unique. Nothing may name a signature by its
hash or treat two signatures as two events. What is signed is named by its hash, and that is the
thing that is unique.

**The hash is BLAKE2b's, not SHA-256's.** FIPS 186-5 approves ECDSA only with approved hashes, and
BLAKE2b is not one. A TPM never sees the thing signed, only the digest it is handed. ECDSA's
security asks for a collision-resistant digest, and `HashOf(kind, bytes)` is that already: to
forge a signature on another thing, somebody finds a second thing with the same BLAKE2b hash,
which breaks the key-event log anyway. NeuronCore claims no FIPS approval for any of this.

**How it is computed.** Numbers are eight 32-bit limbs, so every product fits in 64 bits under
MSVC, which has no 128-bit integer. Arithmetic modulo p and modulo n is Montgomery's. Points are
added with the complete formula for a = −3 of Renes, Costello and Batina (2016), Algorithm 4. It
has no exception for doubling, for a point and its negation, or for the point at infinity, so a
signature built to reach one of those cases is judged like any other. Wycheproof has cases built
for exactly that, and they pass. u1·G + u2·Q is Shamir's trick, one doubling per bit. Inverses
are Fermat's. Nothing here is secret, so nothing is constant time, and the time taken shows which
check failed.

## Alternatives

| | Why not |
|---|---|
| **Ed25519 in the hardware** | Not on TPMs, and only on some security keys. It stays the scheme of software keys |
| **P-384** | Many TPMs lack it, and the rest of the design is at 128 bits |
| **Requiring low s** (as Bitcoin does) | Hardware gives either, so it would refuse genuine signatures. Converting to low s before storing works for one copy only, and a verifier can't tell who converted |
| **Hashing the `Hash256` with SHA-256 first**, as the textbook "ECDSA with SHA-256" does | A second hash adds nothing. A TPM signs a digest it is handed, and `HashOf` already is one |
| **Jacobian coordinates with separate add and double** | Faster, and has the exceptions above, each of which needs its own branch and its own test |
| **The platform's cryptography (CNG)** | R15: it is written here. P34 compares this code against Windows's on random inputs |

## Replacing it

A key's algorithm is in the log beside the key (R28). A device whose TPM later signs something
else gets a new key under another number. Number 3 is checked for as long as any log holds a key
of it. A flaw in this verifier is fixed under the same number only if the fix accepts exactly what
FIPS 186-5 and the rules above accept. A change to the rules is a new number.

## How it was tested

In the suite:

- **NIST's cases** from its validation protocol (ACVP) for P-256: the seven signature checks with
  SHA-256 and the three key checks (`NistEcdsaP256.h`).
- **Every case of Project Wycheproof's** `ecdsa_secp256r1_sha256_p1363_test.json`: 262, of which
  173 are genuine. They cover r and s at and beyond their bounds, arithmetic edge cases, points
  that double, and keys with special coordinates (`WycheproofEcdsaP256.h`).
- **This suite's own**: r and s at 0, at n and all ones; s and n − s both accepted; a compressed
  key, a key at p, off the curve and all zeros; one bit changed every seventh bit of a signature;
  a changed message; and `VerifySignature` under number 3, with a hash of another kind, a short
  signature and another algorithm's number.

In a Linux container only:

- 3,000 random keys and digests signed by OpenSSL (through Python's `cryptography`): each signature
  and its negated s accepted, a changed bit and a changed digest refused, and the key valid.
- The Renes–Costello–Batina formula against plain affine arithmetic in Python, on 200 random pairs,
  each also as P + P, P + (−P) and with the point at infinity on either side.
- **Mutations**: with the on-curve check, the range check of r and s, the reduction of x modulo n
  or the key's prefix check removed, the suite fails. With the check for the point at infinity
  removed it still passes: that point's x comes out as 0, and r is never 0. The check stays,
  because it is what FIPS 186-5 says.
- The suite under g++ and clang with AddressSanitizer and UndefinedBehaviorSanitizer.

RFC 6979's deterministic signatures were not used. The RFC is an independent submission, and its
copyright notice does not grant a licence for its code components the way an IETF-stream RFC does.

**Not shown:** anything about real hardware, which is P36. The suite runs in Release on x64 and on
ARM64 in CI ([ADR-139](ADR-139-arm64-is-built-and-run.md)). **Nobody but the author has reviewed
this code** (R15). There is no fuzz target, for ADR-030's reason: every length is fixed and checked
first.

## What this forecloses

- **A signature as an identifier**, because a signature under number 3 has two forms.
- **Signing with P-256 in software.** Only hardware makes these signatures.
