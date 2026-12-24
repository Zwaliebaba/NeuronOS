# ADR-100 — Comparing with the platform's cryptography

**Status:** proposed, 2026-12-22. That nothing that ships uses Windows's own cryptography is the owner's
decision of the same day ([BuildPlan.md](../BuildPlan.md), D4). The rest is an engineering decision, waiting
for a review.

## Context

AGENTS.md R14 and R15 have the cryptography written here, and R15 holds it to published answers. Those
cover the cases somebody thought of. A second implementation, given the same inputs, covers the others:
a carry that happens once in a million field elements is in nobody's list.

R14 binds what ships, and R13 lets a test suite use the platform. So a suite may ask Windows the same
question and compare, with no library brought in and none shipped.

## Decision

- **`CryptoTests` compares each primitive that Windows has with Windows's own** (CNG), in
  `PlatformComparisonTests.cpp`. All of it that calls Windows is in `PlatformCrypto.cpp`. Nothing outside
  `Tests/CryptoTests` includes it, and `Build/CheckProjectFiles.py` already refuses `<bcrypt.h>` in
  anything that ships but a port, which takes its random numbers from there (R15).
- **The inputs are new in every run.** A run draws a seed from the platform, and a check that fails says
  which. Putting that number in `REPEATED_SEED` (`RandomInputs.h`) runs the same inputs again. A red build
  on code that nobody changed is then a defect found late, not noise.
- **Wrong inputs are compared too**: a changed message, signature or ciphertext has to be refused by both.
  For ML-KEM, which refuses by giving another secret, both have to give the same one.
- **A primitive that this Windows lacks fails its test** and is not skipped, because a comparison that did
  not run would look like one that passed. The suite therefore needs Windows 11, version 24H2, or Windows
  Server 2025, with the updates that brought ML-KEM. That is newer than the oldest Windows NeuronCore runs
  on ([Platform.md](../Platform.md)): it is asked of a developer's machine and of CI, not of a user's.

## What is compared, and what Windows lacks

| Ours | Windows's |
|---|---|
| SHA-256, SHA-512 | The same |
| SHA3-256, SHA3-512 | The same |
| SHAKE128, SHAKE256 | cSHAKE with no name and no customization, which SP 800-185 defines to be SHAKE |
| ChaCha20-Poly1305 | The same, sealing and opening |
| HChaCha20, XChaCha20 | Worked out from a block of ChaCha20's key stream: HChaCha20 is its rounds without the last addition. Only for inputs whose first four bytes are a number from 1 to 4, because those bytes stand where ChaCha20 counts its blocks |
| X25519 | The same, for public keys that belong to a private key. Points on the twist and other odd ones are Project Wycheproof's cases |
| ML-KEM-768 | The same: the public key made from a seed, a secret sent each way, and what a changed ciphertext gives |
| X-Wing | Put together from Windows's ML-KEM, X25519, SHAKE256 and SHA3-256 |
| ECDSA on P-256 | Windows signs and both check |
| Agreement on P-256, and its blinding | Windows makes the keys, and the public key and the secret are compared. Then Windows agrees with a blinded point, and what is unblinded is compared with its own agreement ([ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md)) |
| Ed25519 | **The public key only.** Windows has no Ed25519. Its curve is X25519's in other coordinates, so Windows can hash the seed and multiply its own base point, and RFC 7748 gives the way from one point to the other |

**Windows has none of these**, so nothing here holds them to it:

| Ours | What holds it to somebody else's |
|---|---|
| BLAKE2b, with HMAC and HKDF over it | RFC 7693's answer and CPython's `hashlib`, in the suite. On 2026-12-22, 5,000 random inputs of each also agreed with CPython's `hashlib` and `hmac`, by hand and in the container |
| Ed25519's signatures | RFC 8032 and Wycheproof, in the suite. On the same day 2,000 random messages under random keys got the same signature from Python's `cryptography` |
| SLH-DSA | NIST's cases ([ADR-031](ADR-031-the-fallback-keys-signature.md)). Microsoft lists its name and says that its provider doesn't implement it. The SHA-256 below it is compared |
| The content cipher's construction | Known answers from a second implementation in Python ([ADR-038](ADR-038-encrypting-what-is-stored.md)). Its cipher is compared, and its MAC is BLAKE2b |
| HPKE's key schedule, in key wrapping | Python's `cryptography` ([ADR-039](ADR-039-wrapping-a-key.md)) |
| The handshake | A second implementation in Python ([ADR-040](ADR-040-the-session-handshake.md)) |

## What it showed

On CI's Windows Server 2025, build 26100, in Debug, Asan and Release, every comparison agreed. Nothing
in our code had to change. A run makes 300 comparisons of each fast primitive and 40 of each slow one, in
well under a second in Release.

## What this forecloses

- **Agreement is not correctness.** Two implementations can share a misreading, though these two share no
  author and no code. It doesn't replace the independent review that comes before any real secret
  (AGENTS.md R15; BuildPlan.md, H4).
- **Random inputs rarely reach an edge** that takes a particular value. The published cases aim at those,
  and stay.
- **The suite's comparisons don't run on an older Windows, nor under Wine.** The rest of the suite does.
