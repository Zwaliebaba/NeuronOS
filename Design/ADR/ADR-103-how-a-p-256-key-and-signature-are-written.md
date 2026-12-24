# ADR-103 — How a P-256 key and signature are written

**Status:** accepted. The build plan's package P35 ([BuildPlan.md](../BuildPlan.md)), with
[ADR-102](ADR-102-checking-ecdsa-on-p-256.md). The owner asked for the design to be built without
stopping for each choice (2026-12-22).

## Context

A P-256 key and signature can each be written several ways. SEC 1 has a compressed and an
uncompressed point. A TPM gives its coordinates as two `TPM2B` buffers. Windows' key storage gives
`BCRYPT_ECCPUBLIC_BLOB`, and COSE gives two map entries. A signature is DER's `ECDSA-Sig-Value`
from a security key, two `TPM2B` buffers from a TPM, or IEEE P1363's r and s from Windows. A key or
signature is hashed and signed inside other things (R21: one canonical encoding per type), so one
form is fixed for each, and every other form is converted at one place: where the bytes leave the
hardware, in the port (P36).

## Decision

Under algorithm number 3, `EcdsaP256`:

- **A public key is SEC 1's uncompressed point, 65 bytes**: 0x04, then x and y, each 32 bytes
  big-endian. The compressed form is refused: it would be a second spelling of one key, and it
  saves 32 bytes in a log that holds a few keys. Windows, a TPM and COSE each give x and y, so
  nothing has to decompress.
- **A signature is r then s, 64 bytes**, each 32 bytes big-endian (IEEE P1363). It is never DER: a
  DER reader is a parser of bytes from outside, and every device would have to agree on its corner
  cases, which is where verifiers have differed for years. A fixed length is checked by one
  comparison.
- **What is signed is the `Hash256`, as ECDSA's digest.** Number 3 is for a signer that is handed a
  digest and signs it as given: a TPM, through Windows or directly.

**Converting a TPM's output** (TPM 2.0 Library, part 2, *Structures*):

- A key is a `TPMT_PUBLIC` of type `TPM_ALG_ECC`, `curveID` `TPM_ECC_NIST_P256`, scheme
  `TPM_ALG_ECDSA` with `TPM_ALG_SHA256`, made with `sign` and without `restricted`. A restricted key
  refuses a digest that the TPM did not hash itself. Its `unique.ecc` holds `x` and `y`, each a
  `TPM2B_ECC_PARAMETER`. Each is left-padded with zeros to 32 bytes, and a key with one longer than 32
  is refused before it is stored.
- A signature comes from `TPM2_Sign`, handed the 32-byte hash as its `digest`, scheme ECDSA with
  SHA-256, and a null `TPMT_TK_HASHCHECK`. The result is a `TPMT_SIGNATURE` with `sigAlg`
  `TPM_ALG_ECDSA`, whose `signatureR` and `signatureS` are padded the same way to make r and s. A
  `sigAlg`, `hash` or length other than these is refused, not converted.
- **Through Windows**, with the Microsoft Platform Crypto Provider and no other
  ([ADR-105](ADR-105-reaching-the-tpm-through-windows.md)), `NCryptSignHash` on an
  `ECDSA_P256` key with the 32 bytes gives r and s as 64 bytes already. `NCryptExportKey` with
  `BCRYPT_ECCPUBLIC_BLOB` gives a `BCRYPT_ECCKEY_BLOB` header, whose `dwMagic` is
  `BCRYPT_ECDSA_PUBLIC_P256_MAGIC` and `cbKey` is 32, and then x and y. 0x04 goes in front. The port
  checks the header and refuses anything else.

**Converting a security key's output** (CTAP 2.1, COSE as RFC 9053 has it):

Since [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md) the port passes these bytes on unread, and the
broker converts them, with the two readers of `Crypto/SecurityKeyAnswer.h`. The reader of a new credential takes the one
spelling that CTAP's canonical CBOR leaves a P-256 key, 77 bytes. It refuses a point that is not on the curve, an ID
over 255 bytes, another name's hash, any byte that the flags don't announce, and a credential that was made without the
touch or the PIN or that can be copied. It doesn't read what an extension says, the counter, the model's number or the
two reserved flags. Nobody has signed any of this, so the broker keeps a credential only once it has signed something
fresh with the PIN, and compares its ID and key with all that it holds.

- A credential's key is a COSE_Key with `kty` 2 (EC2), `alg` −7 (ES256), `crv` 1 (P-256), and `x`
  and `y` of 32 bytes each. That becomes 0x04 ‖ x ‖ y. Any other `kty`, `alg`, `crv` or length is
  refused.
- An assertion's signature is DER's `ECDSA-Sig-Value`: a SEQUENCE of two INTEGERs. It is converted
  only from strict DER. The SEQUENCE tag is 0x30 with a one-byte length that covers exactly the
  rest. Each INTEGER is tag 0x02 with a one-byte length. Its value is positive and minimal: a
  leading 0x00 is there only when the next byte's top bit is set, and it is the only leading 0x00.
  After that byte, each value is at most 32 bytes, left-padded to 32. Nothing may follow. Anything
  else is refused and not repaired, so that the port never chooses which of two readings is meant.
- **What a security key signs is not the `Hash256`.** It signs SHA-256 of its authenticator data
  followed by the client-data hash. Through Windows' WebAuthn API, the client-data hash is itself
  SHA-256 of a JSON text (which the caller hands to Windows, and Windows hashes; corrected with
  ADR-104). So a root key's signature is not one of number 3. It
  goes under a number of its own, whose signature carries the authenticator data too, and is checked
  by recomputing the digest and calling the same `VerifyEcdsaP256`. That is number 4,
  [ADR-104](ADR-104-what-a-security-key-signs.md).

## Alternatives

| | Why not |
|---|---|
| **DER signatures**, as X.509 and WebAuthn have them | A parser in every verifier, with known disagreements (BER, extra zeros, trailing bytes). Converted once in the port instead |
| **Compressed keys** | Two spellings of one key, or a square root on every device that reads one |
| **64-byte keys** (x ‖ y with no prefix) | As unique, but no other format writes it that way, and the prefix costs one byte |
| **Low s on conversion** | See ADR-102: it rewrites what the hardware signed |

## What this forecloses

- **Storing what the hardware gave as it gave it.** The conversion is lossless, but a log holds the
  converted form. To show the original, convert back.
- **A security key under number 3**, as above.
