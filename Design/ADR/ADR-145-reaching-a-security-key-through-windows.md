# ADR-145 — Reaching a security key through Windows

**Status:** the exception and its limit are the owner's decision of 2026-12-24. How P36 holds to them, below, is an
engineering decision and **not yet reviewed by the owner**. Nothing here is built, and no security key was used.

## Context

A security key is asked for two things: a signature by a root key or on a sensitive approval
([ADR-104](ADR-104-what-a-security-key-signs.md)), and the secret that opens the recovery key after every device is lost
([ADR-136](ADR-136-the-locked-recovery-key.md)).

A program on Windows can reach a security key in two ways. It can speak the key's own protocol, CTAP, over USB, and
Windows lets only an administrator do that. Or it can ask Windows, through its WebAuthn functions. Then Windows speaks to
the key, and its own cryptography protects what goes over the cable: the PIN on the way there and the secret on the way
back. The owner's rule keeps Windows's cryptography out of the product (AGENTS.md R15), and its one exception was for keys
inside the TPM ([ADR-105](ADR-105-reaching-the-tpm-through-windows.md)). So he was asked.

## Decision

**A port may reach a security key through Windows's WebAuthn functions, and Windows's cryptography may carry the recovery
secret from the key to the PC** *(owner, 2026-12-24)*. This is for security keys only. It is the second exception to R15,
beside the TPM's, and everything else stays written here: hashing, key derivation, opening the recovery key's lock, and
checking every signature a security key makes.

P36 holds to that as follows.

- **A security key and nothing else answers.** The same functions also offer Windows Hello, a phone, and passkey
  managers that a person installed. The port asks for a key that is attached to the PC from outside, and then reads
  which way the answer came. Anything but USB or NFC is refused, and so is a Windows that doesn't say. A key made in
  software or in the PC would be Windows's own cryptography under another name.
- **The recovery secret is asked for with the PIN required**, and used only if the answer's signature holds and says that
  the PIN was checked. A security key has another secret that it gives without the PIN, and that one is never used.
- **A secret never comes with an event's signature.** A security key gives its secret for a key that exists only as
  part of a signature. So the request for a secret has a challenge of its own, a hash of a kind that no rule accepts
  for an event or an approval. Once checked, that signature is thrown away.
- **What the key is given is our own hash** of the identity, the recovery key, the root key and the salt (ADR-136).
  Windows would hash it once more, as the web does, unless it is told not to. P36 fixes one of the two, since a lock
  made one way doesn't open the other way.
- **The secret goes into our own key derivation at once**, and the port wipes its copy and the one Windows gave it.
- **A version of Windows that can't do this is an error that says so.** The secret needs version 4 of the functions,
  saying which way the answer came needs version 6, and Microsoft says that they take elliptic-curve keys from Windows
  11 22H2. The oldest Windows that a port supports is older ([Platform.md](../Platform.md#building-for-a-platform)).
  There is no way back to another path that nobody sees.
- **Only the port includes `<webauthn.h>`**, as it does every platform header.

## Alternatives rejected

| Alternative | Why not |
|---|---|
| **Speaking CTAP over USB ourselves** | It keeps the rule whole. But NeuronCore would need administrator rights whenever a root key is used, and the protocol of the PIN would be new security code to write and review. The owner chose against it |
| **WebAuthn for signatures, and a printed code for recovery** | The owner chose the security key over a code on paper (D13) |
| **Windows Hello as a root key** | It is inside the PC, so it is lost with it, and a fingerprint or a face would count as the PIN |

## What this doesn't give

- **Windows sees the recovery secret.** It could keep it, and whoever controls Windows at that moment has it. The design
  trusts the platform of a PC you are working on already ([Platform.md](../Platform.md#what-is-trusted)), and that PC is
  about to hold the opened recovery key anyway.
- **Windows asks for the PIN and the touch in a window of its own.** NeuronCore draws everything else itself (D3), and
  here it can't. It never sees the PIN, which is good. But Windows's window says nothing of the event being signed, so
  the screen has to show that before it.
- **"The PIN" may be a fingerprint** on a key that has a reader (ADR-104).
- **Which process asks is open.** The functions want a window to belong to, and the broker has none. Whether they work at
  all from a confined process has not been tried.

## How it is checked

CI has no security key. There it is tested that an answer from anything but USB or NFC, an answer without the PIN and a
Windows without the functions are each refused, with an error of its own. That a real key signs in ADR-104's format, and
that it gives the same secret twice and another one for another salt, is shown on the owner's machine
([BuildPlan.md](../BuildPlan.md), H2).

What the functions do was read in Microsoft's documentation and its published `webauthn.h` on 2026-12-24. That raw CTAP
needs administrator rights is from Yubico's technical manual. None of it was run.
