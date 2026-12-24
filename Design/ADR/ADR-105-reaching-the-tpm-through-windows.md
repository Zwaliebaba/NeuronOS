# ADR-105 — Reaching the TPM through Windows

**Status:** the exception and its limit are the owner's decision of 2026-12-23. How P36 holds to them,
below, is an engineering decision and **not yet reviewed by the owner**. Nothing here is built.

## Context

A device's two keys belong in its TPM ([Identity.md](../Identity.md#principals)). Until they are there, they lie
open in the broker's store ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)).

The owner decided on 2026-12-22 that the product uses none of Windows's own cryptography (AGENTS.md R15). Windows
reaches a TPM through its key storage functions (`NCrypt…`), which belong to that same library. The chip does the
work, but the calls and the names are the ones the rule keeps out, so the owner was asked.

## Decision

**A port may use Windows's key store for a key that was made inside the TPM and stays there, and for no other** *(owner,
2026-12-23)*. A key that Windows holds in software is never used. The owner later made a second exception, for security
keys ([ADR-145](ADR-145-reaching-a-security-key-through-windows.md)). Everything else stays written here: hashing,
ciphers, key derivation, ML-KEM, and checking the TPM's own signatures.

P36 holds to that as follows.

- **The provider is named.** The port opens `MS_PLATFORM_CRYPTO_PROVIDER` and no other. It never passes a null
  name, because that opens the machine's default provider, and `MS_KEY_STORAGE_PROVIDER` is the software one.
- **What was opened is checked.** The port reads `NCRYPT_IMPL_TYPE_PROPERTY` and goes on only if it says hardware
  and does not say software. A value that can't be read is a refusal.
- **The key is made in the chip.** The port has no way to import a private key. An imported key was outside once,
  and a copy can still be. A key's export policy has to be empty. This is read each time the key is opened, not
  only when it is made.
- **There is no way back to software that nobody sees.** If the TPM is missing, refuses or has lost the key, the
  port returns that as an error. Whether a machine without key hardware may be a device at all, and what it then
  says about itself, is P36's to design. It never says that a chip holds its keys.
- **Two operations use the key**: signing a 32-byte digest with ECDSA on P-256
  ([ADR-103](ADR-103-how-a-p-256-key-and-signature-are-written.md)), and P-256's key agreement, for unwrapping.
- **The derivation after a key agreement is ours.** Windows can derive a key from the agreed secret itself, and
  that would be its cryptography. P36 needs the secret as the chip gives it. **Whether this provider hands it out
  has not been tried.** If it doesn't, unwrapping doesn't fit the exception as given, and the owner is asked again.
- **Only the port includes `<ncrypt.h>`**, as it does every platform header.

## Alternatives rejected

| Alternative | Why not |
|---|---|
| **Speaking the TPM's own protocol**, through Windows's TPM Base Services | It keeps the rule whole. But sessions, authorization and parsing the chip's answers would be new security code to write and review, for the same chip doing the same work. The owner chose against it |
| **The software provider where there is no TPM** | It is Windows's cryptography, which the owner keeps out |
| **Keys kept by Windows's virtualization-based security** | Those are held in software, behind the hypervisor. They are not inside the chip |

## What this doesn't give

- **Windows is trusted to say what it opened.** The checks above catch a wrong provider and a mistake here. They
  don't catch a Windows that lies, which [Platform.md](../Platform.md#what-is-trusted) already trusts.
- **A virtual machine's TPM is software of its host** and looks like any other here. Whoever runs the host can copy
  it. Telling the two apart needs the TPM's attestation, which is not designed.
- **A key in the chip can be used by whoever starts the machine**, unless it has a secret of its own
  ([Platform.md](../Platform.md#deferred)). It can't be copied, which is a different protection.
- **Nothing else moves into the chip.** Working keys, and the ML-KEM half beside the unwrapping key, stay in
  software, and are sealed by the chip at best ([Identity.md](../Identity.md#keys-signatures-and-algorithms)).

## How it is checked

CI has no TPM to rely on. There it is tested that the port refuses the software provider, a provider that doesn't
say it is hardware, a key that can be exported, and a machine without a TPM, each with an error of its own. That the
keys work, and that the secret of a key agreement comes out as it is, is shown on the owner's machine
([BuildPlan.md](../BuildPlan.md), H2).

What the providers and properties mean was read in Microsoft's documentation on 2026-12-23 (*NCryptOpenStorageProvider*,
*Key Storage Property Identifiers*, *How Windows uses the Trusted Platform Module*). None of it was run.
