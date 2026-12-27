# ADR-158 — The fallback key on paper and at the screen

**Status:** chosen by the owner on 2026-12-26, from a proposal: eight lines of twelve signs, typed and signed in the
process that holds the window, and the next key typed back in full. The text is not yet reviewed by the owner. It is
built, and run with fixture keys on Linux alone: nobody has typed a key into the window on Windows. Decision 6 differs
from the proposal that the owner chose from, and says how.

## Context

The fallback key is 48 bytes that a person writes down and no device keeps
([ADR-031](ADR-031-the-fallback-keys-signature.md)). [ADR-078](ADR-078-the-switch-through-the-owners-door.md) decided
that it is typed at the screen of a home device and goes no further than the process that holds the window. Three things
were open: how 48 bytes stand on paper, what the sitting at the screen is, and what becomes of the key after its one use.
A person also holds recovery numbers ([ADR-131](ADR-131-introducing-a-storage-node.md)), which are no secret, and the two
papers must not be taken for each other.

## Decision

**1. On paper the key is eight numbered lines of twelve signs, in three groups of four.** The signs are those of the
recovery numbers: the digits and the capitals without I, L, O and U, five bits each. A line holds six bytes of the key in
ten signs, of which the two last bits are zero, and two signs that check (`Encoding/FallbackKeyText`).

**2. A line checks itself, its place and its kind.** The signs of a line are taken as elements of the field of 32. Each
times the power of x of its place sums to the line's number, and each times the square of that power sums to a constant
of the fallback key. One wrong sign changes both sums. Two wrong signs can't leave both as they were, so one or two
wrong signs, and two signs that changed places, are never taken for the line. A line that is typed in another's place is
told with its own number. A recovery number has 20 or 25 signs and a check of its own, and is told by its name.

**3. No check covers the whole key, because the log does.** The identity commits to the hash of the fallback key's
public key. The broker tells the runtime every such commitment that could still count: the one of the inception and the
one of each switch that it holds, at most 16 (`KeyLog::FallbackCommitments`). There can be more than one, because after
a thief's switch the owner's key is the one that an older event committed to. After eight good lines `Screen` makes the
public key and says whether any of them commits to it, before anything is signed. That is help for the person and no
check: the runtime hands the list to `Screen`, and the broker judges the switch whatever `Screen` said.

**4. The key is typed, and signs, in `Screen`.** Whatever is typed into a window passes the process that holds it, so a
second process would only be a second reader. [ADR-123](ADR-123-who-holds-the-window.md) says that a `Screen` that was
taken over can't sign. From this decision on it can sign one thing: a switch, with a fallback key that a person typed
into it, which counts only together with a root security key.

**5. One sitting has one next key.** The next fallback key is made once, shown to be written down, and typed back in
full before its commitment leaves `Screen`. However often the switch is prepared again in that sitting, the next key
stays the same.

**6. The root keys sign first and the fallback key last. It signs once and is wiped, and `Screen` keeps the signature.**
A root key that is not at hand so costs no typing. The signature is no secret. Asked again for the same switch, `Screen`
gives the kept one, so a try that the broker did not take needs no key and no second signature. The proposal had the
broker check every root signature before the fallback key is asked. That is not built: it would be a second call to the
broker's desk for what the kept signature already gives, which is that a switch that fails for another reason does not
have the person type 96 signs again. What it does not give is in the limits.

**6a. Between the pages of a sitting the window is the runtime's again.** While a typed key is held and nothing is asked,
`Screen` shows what the runtime sends, so the person reads the switch they are about to sign. What is typed then goes
to the runtime as always, and the key takes no typing until `Screen` shows its own page again.

**6b. While `Screen` holds a key, it reads no app's list.** `Screen` is the process that reads what strangers made
([ADR-123](ADR-123-who-holds-the-window.md)), and one fault in that reader would hand an open app the key. So from the
first line typed until nothing is held, an app's frame stays empty, and the app is not told that it broke a rule. While
the sitting's own page is up, `Screen` reads no list at all, the runtime's neither: it keeps the newest picture as it
came and makes it when the page goes.

**7. What is spent is what the log says.** A sitting that stops before the signature leaves the old paper as it was, and
the page says to destroy the new one. A switch that was signed and not taken does too. Once the switch counts, the page
says to destroy the old paper: with a security key that was a root key before, it could still sign a rival switch
([Identity.md](../Identity.md#the-fallback-key), accepted limits).

**8. A stand-in is always named.** Where the fallback key is a key in software, as in the test tools, the question that
the person approves says so. A build for real use has none.

## Alternatives that were not chosen

- **36 words from a list of 2,048.** Easier to write. It needs a word list in one language, does not say where a slip
  is, and looks like the phrase of a wallet, which people have learned to type into other software.
- **One block of 80 signs in groups of five.** Shorter. It looks like a long recovery number and does not say where a
  slip is.
- **A process of its own for the key.** An app that took over `Screen` would not see the typing. But a `Screen` that was
  taken over draws what it likes, also a page that asks for the key, so the gain is small for a second process with a
  window.
- **32 bytes on paper, stretched to 48.** A third less to write, for a derivation of our own in front of the standard's
  key making.
- **Printing the key, or a picture of it.** A printer and its queue keep a copy, and so does a camera.

## What was checked

On Linux with g++ 13, in `Tests/EncodingTests/FallbackKeyTextTests.cpp`: every line reads back in every place; each of
the 372 single wrong signs of a line is a slip, on all eight lines; of the 63,426 pairs of wrong signs of one line none
is taken for the line; no two signs that changed places are; a line in another place is told with its number; both
recovery numbers are told by name; and the two spare bits must be zero.

Also on Linux: the sitting by itself (`Tests/ScreenCoreTests/KeySittingTests.cpp`); that nothing of a typed key reaches
the runtime, and that a sitting that is given up leaves nothing (`ScreenProgramTests.cpp`); what the runtime makes of
what the screen says (`Tests/RuntimeServiceCoreTests/ScreenFallbackKeysTests.cpp`); which commitments the broker tells
(`Tests/BrokerCoreTests/SwitchTests.cpp`); and one whole switch that a root key and a typed fallback key sign, with the
next key written and typed back, through runtime, broker and screen (`Tests/SystemTests/ScreenTests.cpp`).

## Limits

- **A runtime that was taken over can read the key as it is typed.** It can have `Screen` ask for the key at any time,
  and it needs not even that: it raises the same band and edge for its own questions, and all that is typed outside a
  sitting goes to it. So it can draw a page that looks like the sitting's, word for word. Typing in `Screen` keeps the
  key from an honest runtime's memory and from apps, not from a runtime that lies, and nothing on the screen lets the
  person tell the two pages apart. The sentence on the page that no other part of NeuronCore sees the key is true of
  the real page only. With the key such a runtime still needs a root security key and its PIN, and a stolen root key is
  the very case that a switch is for. Closing this takes something that only `Screen` can draw and no picture of the
  runtime can reach, which is not decided.
- **A held key has no end of its own.** After the eight lines it stays in `Screen` until it signs, the runtime gives it
  up, the person stops the switch, or the runtime goes away. Who sits down at a PC that was left so can sign one switch
  with it, and needs a root security key and its PIN for that.
- **`Screen` signs a name that it can't read.** It is handed the hash of the switch, not the switch. What the person
  approved is shown by the runtime, as for every approval ([ADR-123](ADR-123-who-holds-the-window.md)).
- **A switch that changed after the fallback key signed needs the key typed again.** The kept signature is for one name.
  The broker does not check the root keys' signatures before the fallback key is asked.
- **What is shown and typed lies in `Screen`'s memory unwiped**: the next key as text and as a picture while it is
  shown, and each line of the old key while it is typed, in strings, draw commands, glyphs and a bitmap, and in what
  Windows queued of the keys. The key's bytes themselves are held in memory that is wiped (`Crypto::SecretBytes`).
- **`Screen` does not answer while it makes a key or signs**: about a second each, and many in a build for debugging.
  The page says *Working* first.
- **Not tried on Windows.** The checks ran on Linux with keys from the fixtures. Typing through the real window,
  the look of the page, and how long a person needs are not known.
- **Windows can read along.** `Screen` is confined, but other programs in the person's session can watch the keyboard
  and capture the screen. Whether Windows can be kept from it during a sitting has not been tried. On a PC that runs
  somebody else's program, the fallback key and the next one can be read, and what is left is that neither is of use
  without a root security key and its PIN.
- **Two wrong signs can make a line look like another of the eight**, in fewer than one of a hundred such pairs. It is
  refused either way, with the wrong reason.
- **Turning bytes into signs is not written to take the same time for every key.** The signs go to the screen and come
  from the keyboard.
- **About 300 signs of careful work in one sitting**: the old key typed, the new one written and typed back.
- **The first fallback key of a new identity** uses the same paper and the same typing back, and is not built.
