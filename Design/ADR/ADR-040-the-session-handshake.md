# ADR-040 — The session handshake

**Status:** accepted, under the owner's instruction of 2026-12-22 to build the design without
waiting for a review of each choice. What a session has to give is in
[Vision.md](../Vision.md#open-topics), "Networking and peer sessions", which records it as a starting
point and not as decided. This ADR settles the agreement of keys and the encryption of datagrams, and
nothing else of that topic.

## Context

Two machines that know each other from the key-event log need keys that both schemes protect, one of
today's and one that holds against a quantum computer, because traffic recorded now can be opened
later. A device stolen tomorrow must not open what was recorded yesterday. QUIC and TLS are ruled
out. Vision.md names WireGuard and the Noise framework as the closer pattern.

## Decision

- **The handshake is `Noise_XXhfs_25519+MLKEM768_ChaChaPoly_BLAKE2b`**: the Noise Protocol Framework,
  revision 34, pattern XX, with its extension for hybrid forward secrecy. `Crypto/Handshake.h` is
  this one pattern and not a framework. Noise allows no hyphen in the name of an algorithm, so
  ML-KEM-768 is written `MLKEM768`.

  | Message | Tokens | Bytes, without a payload |
  | --- | --- | --- |
  | hello | e, e1 | 1,216 |
  | reply | e, ee, ekem1, s, es | 1,200 |
  | finish | s, se | 64 |

- **Session keys are X25519 keys of their own.** A device signs with one key, unwraps with another
  and holds sessions with a third. The handshake shows that the other end holds the private half of
  the session key it sent, and each end's payload is the certificate that ties that key to a device.
  `Crypto` carries the payload and does not read it.
- **The starter checks the answerer before it sends the finish**, and the answerer checks the starter
  before it believes anything the session carries. `PeerKey` is known from exactly those moments on.
- **Every failure ends the handshake.** A message that is not authentic, a size that does not fit, a
  step out of order and an X25519 result of zeros all wipe the secrets, and nothing continues from
  there. So a forged reply that arrives before the real one costs the starter a new handshake. Whoever
  can do that can also drop the reply. *Amended by
  [ADR-074](ADR-074-who-is-at-each-end-of-a-session.md): that holds in `Crypto`. The session reads
  each message on a copy of the handshake, and still takes the real one.*
- **The prologue is the version.** Both ends hash what they believe they agreed on. If a datagram was
  changed to make them agree on something older, the reply does not open.
- **A datagram has a number, and the number is the nonce** (`Crypto/SessionCipher.h`). It is counted in
  memory. That does not break the rule that no nonce rests on a remembered counter
  ([Objects.md](../Objects.md#what-the-algorithms-must-give)), because the key is not remembered either:
  after a restart there is a new handshake and a new key. The datagram's header is authenticated with it.
  **A virtual machine that is set back to a snapshot with a session open is the exception:** key and number
  come back together, so numbers are used twice with other contents, and whoever recorded both can read
  the difference of the two and forge datagrams of that session. Nothing here can notice it. Don't take such
  a machine back to a snapshot that holds its memory. One that holds only its disk is no danger to a session.
- **The receiver keeps a window of 2,048 numbers**, in the ring of RFC 6479. A number is marked only
  after its datagram proved authentic, so a forger can't move the window. One key opens nothing more
  after 2^36 forgeries, which is the limit RFC 9001 gives for this cipher, and encrypts at most 2^60
  datagrams.
- **New keys come from a new handshake**, not from a ratchet: only a new exchange also locks out
  somebody who copied the current keys. When to do it is in
  [ADR-075](ADR-075-new-keys-and-a-new-address.md).

### What was weighed and not chosen

- **IK, which WireGuard uses.** The starter knows the answerer's key from the log, so IK would save half
  a round trip and hide the answerer from strangers. But its first message, the starter's identity
  included, opens for whoever steals the answerer's key later, and it can be sent again. The cookie's
  round trip comes first in any case, so there is little to save.
- **PQNoise**, which replaces every agreement by an encapsulation. It would protect the proof of who is
  there against a quantum computer too. It needs a post-quantum session key in every certificate and a
  message more. See below for what that leaves open.
- **SHA-256 in place of BLAKE2b.** This pattern has published answers with SHA-256 and none with
  BLAKE2b. It would have brought a second hash for that reason alone.

## What this gives, and what it does not

- **What was said stays secret if either X25519 or ML-KEM-768 holds.** Both keys are made for one session
  and wiped after it.
- **Who is there is proved with X25519 alone.** Whoever has a quantum computer *while the session is
  being made* can pose as a device. Recording today does not help them, and that is why it can wait for
  a later version. It has to change before such a computer exists.
- **The answerer shows its certificate to whoever sends a hello.** The starter's certificate is seen only
  by an answerer that the starter accepted.
- **The finish is what proves the starter.** Until then the answerer has done two X25519
  agreements and an encapsulation for a stranger, and holds its state. The cookie that has to come
  first is the session's, and is not here.

Also not here, and since decided: the header and its connection ID, splitting the two large messages
over datagrams, timers and retransmission ([ADR-052](ADR-052-datagrams-and-the-session.md)), and the
certificate's format ([ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)). The reply is 1,200 bytes before its certificate, so it
never fits in one datagram that gets through everywhere.

## How it was tested

- **There is no published answer for this exact suite.** So a second implementation was written in Python
  from the framework's text, generic over the hash and over the extension. It gives all five published
  answers for `XXhfs` with ML-KEM-768 and SHA-256, and both published ones for
  `Noise_XX_25519_ChaChaPoly_BLAKE2b` (cacophony and snow), transport messages included. The answers in
  `HandshakeTests` are what it gives for the suite here. **It is not independent**: the same author
  wrote both. X25519, the cipher, HMAC and BLAKE2b are those of Python's `cryptography` and `hashlib`, and
  the ML-KEM secret in the answers is what `cryptography` decapsulates too. The published answers were used
  in the container and are not in the tree.
- **Negative tests**: a changed byte in every part of the reply and at every place of the finish, a changed
  hello, another prologue, points of small order, an ML-KEM key with a number above the modulus, wrong
  sizes, and steps out of order.
- **The window** against a set that forgets nothing, over 20,000 numbers with jumps around a word and
  around the window.

Built and run in the container under clang, and under g++ with AddressSanitizer and
UndefinedBehaviorSanitizer. MSVC builds it in CI only. The rest of what
[ADR-039](ADR-039-wrapping-a-key.md#how-it-was-tested) says about timing, the Release build and review holds
here too, but the handshake was not recorded as a whole
([ADR-101](ADR-101-secrets-and-the-optimized-build.md)). Noise's published proofs are of the framework's
patterns and not of this code. **The extension for hybrid forward secrecy marks itself unofficial and
unstable**, and has less analysis behind it than XX. What it adds is one more secret mixed into the chaining
key, so if it adds nothing, what is left is XX.
