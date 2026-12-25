# ADR-145 — Reaching a security key through Windows

**Status:** the exception and its limit are the owner's decision of 2026-12-24. How P36 holds to them, below, is an
engineering decision and **not yet reviewed by the owner**. The port can ask since then, from a process of its own
([ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md)). No security key was used.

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
  part of a signature. So the request for a secret has a challenge of its own, that no rule accepts for an event or an
  approval: a fixed text, by [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md). Once checked, that
  signature is thrown away.
- **What the key is given is our own hash** of the identity, the recovery key, the root key and the salt (ADR-136).
  Windows would hash it once more, as the web does, unless it is told not to. **It is told not to**: the salt reaches the
  key as we made it. A browser's extra hash keeps web sites apart from other programs that use the key, and a name of our
  own does that here. A lock made one way doesn't open the other way, so this never changes after the first real lock.
- **The secret goes into our own key derivation at once**, and the port wipes its copy and the one Windows gave it.
- **A version of Windows that can't do this is an error that says so.** The secret needs version 4 of the functions, and
  saying which way the answer came needs version 6. *Which Windows can*, below, says who has them. There is no way back
  to another path that nobody sees.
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
- **A confined process can't ask**, whatever capability it is given.
  [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md) proposes a process for it that isn't confined, and
  has what was tried.

## Which Windows can

Tried on 2026-12-24 on GitHub's machines, with no security key:

| Windows | Version of the functions | What a security key needs |
|---|---|---|
| Windows Server 2022, build 20348.6019 | 2 | Missing |
| Windows Server 2025, build 26100.34034 | 7 | There |
| Windows 11 25H2 on ARM64, build 26200.10251 | 9 | There |

So a security key can't be used at a machine with Windows Server 2022, though that machine had this month's updates.
On Windows 11 the oldest version that Microsoft still updates is 24H2, which has the same build number as Windows
Server 2025. Older ones were not tried. The port asks the functions for their version, and doesn't guess it from the
build.

On all three, a question from a process that isn't confined brought up Windows's window, and one that named no window
was refused. The window was still up long after the time given with the question, so the port has to cancel it itself.

## How it is checked

CI has no security key. There it is tested that an answer from anything but USB or NFC, an answer without the PIN and a
Windows without the functions are each refused, with an error of its own. That a real key signs in ADR-104's format, and
that it gives the same secret twice and another one for another salt, is shown on the owner's machine
([BuildPlan.md](../BuildPlan.md), H2).

**Before the first real lock, a real key has to show that the salt reaches it raw.** Nothing else would notice if it
didn't, until another version of Windows or another program had to open a lock. A secret asked for raw, with
SHA-256("WebAuthn PRF", a zero byte, *s*) for the salt, must be the one that Windows gives for *s* when it hashes. Asked
for raw with *s* itself, it must be another.

What the functions do was read in Microsoft's documentation and its published `webauthn.h` on 2026-12-24. That raw CTAP
needs administrator rights is from Yubico's technical manual. What was run is under *Which Windows can*.
