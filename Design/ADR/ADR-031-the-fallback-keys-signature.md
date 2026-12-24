# ADR-031 — SLH-DSA for the fallback key

**Status:** accepted. The design left the scheme to an ADR ([Identity.md](../Identity.md#deferred)),
and the owner asked for the design to be built without stopping for each choice (2026-12-22).

## Context

The inception event of an identity holds the hash of the **fallback key's** public key
([Identity.md](../Identity.md#the-fallback-key)). A remedy that is not in that event can never be
added, so the scheme is chosen before the first identity is made. The design asks for:

- **Security that rests on a hash function alone**, against a quantum computer too.
- **A secret a person can write down.** No device keeps it, so it remembers nothing between uses.
- **Survive being used twice.** The design means the key to sign one switch. But the rules harness
  found that it can sign two ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md), finding
  6). Two root keys that are apart can each sign a switch that contradicts the other, and rule 7 sorts
  them out in the log only once both signatures exist. Finding 1 there also makes the switch the only
  way out of more situations than the design expected, so it is used more often.

It signs once in years, so speed and the size of a signature hardly matter.

## Decision

**SLH-DSA as FIPS 205 specifies it, with the parameter set SLH-DSA-SHA2-128s.** It is algorithm
number 2 in `Crypto/Signature.h`. A public key has 32 bytes and a signature 7,856. It signs the 32
bytes of `HashOf(KeyEvent, event)` with `slh_sign`, with an empty context and without hashing first.

- **It is stateless and signs many times**: up to 2^64 signatures per key at its security level.
  Two signatures on two different switches give a forger nothing.
- **What is written down is 48 bytes**: SK.seed, SK.prf and PK.seed. The rest of both keys follows
  from them. How 48 bytes are put on paper, with a check against mistyping, belongs to identity.
- **Signing is the deterministic variant**, which FIPS 205 allows: PK.seed takes the place of the
  fresh randomness. Signing one event twice, after a crash or on a second machine, gives the same
  bytes. The hedged variant guards against fault attacks on the signing machine; that machine is a
  person's own computer, on the one occasion they type the key in, so it does not weigh much here.
- **The context is empty.** What is signed is a hash that already says its kind (AGENTS.md R28).
- **The "s" parameter set** has the smallest signature at this level and the slowest signing: about
  0.6 seconds on a laptop core, built for speed. That is nothing for a switch.

**It brings a second hash function, SHA-256.** Identity.md had expected a scheme on BLAKE2b, which
is already here. No published signature scheme is specified on BLAKE2b, so there would be no
published answers, and R15 rules that out. SHA-256 is small, and checking a hardware key's signature
on P-256 will need it anyway. To forge a switch, somebody has to break SHA-256 in this construction,
or find a second event with the same BLAKE2b hash, which would break the whole key-event log.

## Alternatives

| | Signature (bytes) | Why not |
|---|---|---|
| **LM-OTS** (RFC 8554), LMOTS_SHA256_N32_W8 | 1,124 | Was the first choice of this ADR, and built. One-time: two signatures by one key let whoever sees both forge a third. Measured on this parameter set, with two random messages, a forgery took a median of about 2^33 hashes, and the luckiest tenth of pairs about 2^28: an afternoon on a laptop. Finding 6 rules it out |
| **LM-OTS or WOTS+ on BLAKE2b** | about 1,100 | One-time, as above, and no specification and no published answers |
| **A whole LMS or XMSS tree** | about 1,300 to 2,800 | Signs many times, but has to remember which leaves are used. A key on paper remembers nothing, and two machines typing it in would pick the same leaf |
| **SLH-DSA-SHA2-128f** | 17,088 | Signs about twenty times faster and is more than twice the size. Speed does not matter here |
| **SLH-DSA-SHAKE** | as above | As sound. It brings SHA-3 rather than SHA-256, which P-256 will need anyway |
| **SLH-DSA at category 3 or 5** | 16,224 and up | Category 1 matches the rest of the design, whose hashes are 256 bits |
| **ML-DSA** (FIPS 204) | 2,420 and up | Rests on lattices, and the design asks for a hash alone |

## Replacing it

Until the fallback key is used, only the hash of its public key is anywhere. A **switch** names a new
commitment, which may be to a key of any algorithm the log accepts by then, so moving to another
scheme takes one switch and one new number. The verifier for number 2 stays for as long as a log
holds such a switch. A flaw found in the scheme before then is handled the same way: spend the key
on purpose, together with a root key.

Number 2 was briefly LM-OTS on a branch that never merged, so no format holds it with that meaning.

## How it was tested

In the suite, from NIST's validation protocol (ACVP), whose cases for SLH-DSA-SHA2-128s are in
`Tests/CryptoTests/NistSlhDsa.h` with their terms in `VectorLicenses.md`:

- **Key generation**: four of NIST's ten cases.
- **Signing**: one deterministic case through `slh_sign` with a context, and one with additional
  randomness through `slh_sign_internal`, each to NIST's signature, held by its SHA-256.
- **Checking**: seven of NIST's cases, two genuine and five that are not: a changed R, a changed FORS
  part, a changed hypertree part, a changed message and a signature a byte short.
- **Tampering**: a changed bit in R, in FORS, and at both ends of each of the seven XMSS layers; a
  changed or shortened message; another, a shorter or a too-long context; the internal function on an
  external signature; refused inputs to signing.
- **The key class**, through `VerifySignature`: genuine on its hash alone, the same key from the same
  48 bytes, another key, another algorithm number, wrong lengths.

In a Linux container only:

- **Every one of NIST's cases for this parameter set** that is not pre-hashed: all 10 keys, all 28
  signatures, deterministic and with randomness, internal and external, and all 28 checks.
- The suite under g++ and clang with AddressSanitizer and UndefinedBehaviorSanitizer, and clang's
  integer checks.
- **Constant time**: with SK.seed and SK.prf marked as uninitialized, valgrind reports no branch and
  no address that depends on them in making the public key (g++ 13, `-O1` to `-O3`). In signing, the
  secrets go only into SHA-256 and into copies. Every branch and index depends on R and the message's
  digest, which the signature publishes; valgrind can't be told that R is public, so that part is
  argued and not measured.

**Not shown:** that signing takes constant time in what MSVC makes of it
([ADR-101](ADR-101-secrets-and-the-optimized-build.md)). The known answers pass there in Release, on
x64 and on ARM64 ([ADR-139](ADR-139-arm64-is-built-and-run.md)). **Nobody but the author has reviewed
this code** (R15). There is no fuzz target, for ADR-030's reason: every length is fixed and checked
first. The suite was slow in Debug, about 20 seconds a signature, until
[ADR-141](ADR-141-crypto-is-optimized-in-debug-and-asan.md) had `Crypto` optimized there.

## What this forecloses

- **A small fallback signature.** A switch carries 7,856 bytes of signature, once in years.
- **A fallback key in a tree of keys.**
