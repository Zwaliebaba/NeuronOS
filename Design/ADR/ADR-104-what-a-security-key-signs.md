# ADR-104 — What a security key signs

**Status:** accepted as the build plan's package P36 allows ([BuildPlan.md](../BuildPlan.md)), and
**not yet reviewed by the owner**. It is the part of P36 that needs no hardware. **No real security
key has signed anything in this format yet.** Until one has, no real identity may be made with it.

## Context

A root key lives in a security key. ADR-041 (a touch for sensitive approvals) has the same key approve
some things with a touch alone, and says that a key event signed without the PIN counts for nothing. The
first key event records the root key with its algorithm's number, so the number and the format have to
be fixed before the first real identity.

A security key doesn't sign the digest it is handed, so number 3
([ADR-103](ADR-103-how-a-p-256-key-and-signature-are-written.md)) doesn't fit it. As W3C's Web
Authentication specifies it (read in the `w3c/webauthn` repository on 2026-12-23, sections
"Authenticator Data", "Client Data Used in WebAuthn Signatures" and "Verifying an Authentication
Assertion"), it signs

```
authenticator data ‖ SHA-256(client data)
```

- **The authenticator data** is the key's own word: SHA-256 of the name the key was made for (the *RP
  ID*), a byte of flags, a counter, and sometimes extensions. The flags say whether somebody touched it
  (UP), whether it checked who (UV), and whether its private key can be copied (BE).
- **The client data** is a text in JSON that holds the *challenge*, which is what it was asked to sign.

## Decision

**Algorithm number 4, `SecurityKeyP256`**, checked only, in `Crypto/SecurityKeySignature.h`.

**A public key is 97 bytes**: the 65 of ADR-103, then the 32 of SHA-256 of the RP ID it was made for.

**A signature is**, in this order:

| Bytes | What |
|---|---|
| 64 | r and s, as ADR-103 writes them. The port converts them from DER, under ADR-103's strict rules |
| 4 | The size of the authenticator data, little-endian |
| 37 to 1,024 | The authenticator data, as the key gave it |
| 1 to 1,024, to the end | The client data, as it was hashed |

Typically that is about 240 bytes. The two ceilings are chosen, not measured.

**It is genuine when all of this holds.** None of it ever changes under number 4:

1. The bytes have the form above. The authenticator data is 37 bytes exactly when its extensions flag is
   clear, and longer when it is set. It holds no new key (AT is clear), and doesn't say it is
   copied while it can't be (BS without BE).
2. It begins with the 32 bytes that end the public key.
3. The client data begins with `{"type":"webauthn.get","challenge":"`, then the `Hash256` in
   base64url without padding, 43 characters, then `"`. WebAuthn fixes that order and spelling so that a
   verifier can compare and needs no reader of JSON.
4. ECDSA on P-256 (ADR-102) holds for SHA-256 of the authenticator data followed by SHA-256 of the
   client data.

What is signed and not judged: the counter, the reserved flags, what an extension says, and the client
data behind the challenge, its origin included.

**Two functions answer, and the ordinary one is the strict one.**

- **`VerifySignature` accepts number 4 only with the touch and the PIN.** Code that knows nothing of
  security keys, the key-event log's included, therefore can't take a signature made without the PIN
  for a key event. Its answers for numbers 1 to 3 are as they were.
- **`VerifySecurityKeySignature` reports and doesn't judge.** It says whether the signature is genuine,
  and in `SecurityKeyUse` whether the key was touched, whether it checked who touched it, and whether
  it can be copied. A signature made with no touch at all is genuine here: a security key can be asked
  for one. An approval that takes a touch alone is checked with this function, and its caller has to
  look at `isTouched`.

So whether a touch without the PIN is enough for an approval changes which function a caller asks and
nothing that is stored. The owner has since decided that it is
([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)).

## What to know about it

- **"The PIN" may be a fingerprint.** WebAuthn has one flag for both. A key with a fingerprint reader
  sets it without a PIN, and nobody can tell from the signature. If a PIN and nothing else must do,
  that is settled by which keys are supported.
- **It is the key's word.** A program that imitates a security key can set every flag. What prevents
  that is which public key gets into the log, not this format.
- **`isCopyable` is for the moment a root key is added.** [Identity.md](../Identity.md#principals) rests
  on a root key that can't leave its hardware, and a synchronized passkey can. The flag never changes
  for a key, so the port or the broker can refuse such a key then. Nothing does so yet.
- **The RP ID keeps other people's questions apart.** A web site can ask your key to sign too. The key
  signs those with the site's own name, which differs from the one in the public key. So the name matters:
  whoever runs a site under the RP ID NeuronCore chooses could have a visitor's touch count here. P36
  chooses it, and it goes into each key when the key is made. A name no web site can have is safest,
  and phones and browsers may accept only a real domain. The owner of that domain would then have to be
  the owner of NeuronCore.
- **To ask a key for a signature, a machine may need the key's credential ID**, which isn't in these
  97 bytes, because no verifier needs it. Either the root keys are made *discoverable*, which needs no
  ID, or the ID is kept beside them. Decided in
  [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md#signing-without-an-id): the one that signs is
  discoverable, and its ID is kept too.
- **An extension's answer would be stored with the signature.** The recovery secret (`hmac-secret`) is
  asked for in a use of its own, and never together with an event's signature.
- **A security key that signs with Ed25519** would be another number.

## Alternatives

| | Why not |
|---|---|
| **Leaving the client data out**, and having each verifier write the text again | About 130 bytes smaller. But then one text is fixed for ever: a phone or a browser writes its own, and so might a later Windows, and a root key made under this number could never sign there |
| **Reading the JSON** | A parser of a stranger's bytes in every verifier, for members nothing here acts on |
| **The hash as the client data's hash**, by raw CTAP | Windows' WebAuthn takes the text and hashes it itself. Raw CTAP can still be used: whoever speaks it writes the same text |
| **Fixing the RP ID in the code** | The name isn't chosen yet, and could then never change without a new number |
| **`VerifySignature` accepting a touch alone** | Every caller would have to remember the PIN, and the one that forgets is a key event signed with a found key |
| **Three numbers**, for a touch, a PIN and neither | The number is the key's, and one key does all three |
| **DER for r and s**, as the hardware gives them | ADR-103's reasons |

## How it was tested

In the suite (`SecurityKeySignatureTests`), with signatures the tests make themselves:

- One signature that another program made: python-fido2 wrote the texts and OpenSSL signed.
- Each flag alone and together, in both functions. A flag changed after signing. Another hash, another
  name, a key too short and too long. Client data with another type, another challenge, padding, another
  order or a space, each of them signed by the key. Extensions with and without their flag. Both
  ceilings at the edge and one beyond. Every shorter length up to the end of the challenge. Sizes that
  don't fit. Number 3's key and signature under number 4, and the other way.

In a Linux container only:

- 1,500 signatures by random keys from python-fido2 and OpenSSL, with every mix of flags, with and
  without an extension: each genuine, with the right report, and refused with one bit changed.
- The suite under g++ with AddressSanitizer and UndefinedBehaviorSanitizer.
- 4.2 million mutated inputs through `EncodingFuzz`'s entry for this record in 30 seconds, under the same
  sanitizers, with no failure. That was a simple mutator, not libFuzzer.

`EncodingFuzz` has the reader as one of its records, with two seeds, and holds it to writing back what
it read. W3C's own examples were not used: the owner approved NIST's, the IETF's and Wycheproof's
vectors only.

**Not shown:** that a real key's output, or the text Windows is handed, passes. That is the first thing
P36 does with the hardware. Nobody but the author has reviewed it (AGENTS.md R15).

## What this forecloses

- **A root key's signature without its client data**, and so the smaller form.
- **Changing what `VerifySignature` asks of number 4.** Accepting a touch alone there would be a new
  number.
- **Using one key under two names.** The name is part of the public key.
