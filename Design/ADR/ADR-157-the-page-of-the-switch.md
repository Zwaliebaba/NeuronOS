# ADR-157 — The page of the switch to new root keys

**Status:** not yet reviewed by the owner. It builds the page that [ADR-078](ADR-078-the-switch-through-the-owners-door.md)
and [ADR-148](ADR-148-what-a-switch-brings-back.md) left open. The owner chose on 2026-12-26 that the person names the
root key that was stolen. How the page asks is decided here, by the package.

## Context

A switch could be made by a test and by the fixture's tool, and by nothing a person can press. ADR-148 added three things
that only a person can say: which root keys were not theirs, which events were not theirs, and which devices come back
although something held them. The broker told the screen of events, and of root keys only those that count, so a key that
a forged replacement had put out of the log could not be chosen again.

## Decision

**1. The broker tells of every root key it has heard of.** `EventsKnown::rootKeys` lists up to 64, with whether each
counts, and with the replacement that named it and the root key that signed that. Those that count come first where there
are more.

**2. The steps are in the runtime, in `RuntimeServiceCore/Switching`.** The page shows what `Switching` holds and sends
wishes. The broker stays the one that says what a switch does: every change to what the person said takes back what was
prepared, and it is prepared anew.

**3. No key is chosen for the person.** No root key is one of theirs afterwards until they press so. A key that a forger
put in place is in the list like any other, and a preselected one would be signed in by a person who reads quickly.

**4. A key that was not yours takes with it what it brought in, and nothing else.** The replacement by such a key, the
key it named and everything that key signed are none of yours either, and so on. What the key itself signed is not left
out with it: a stolen key was the person's own before, so they say event by event what was not theirs. An inception and
a suspension can't be left out (ADR-078).

**5. A key that was replaced and is chosen again is said to come back**, in the words "the switch makes it a root key
again", since the broker can't tell it from a key that was replaced for a reason
([ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md), Limits).

**6. A device that is held stays out unless the person brings it back**, one press for each, and can be left out again.
The page names each one. The question that is signed counts them.

**7. The fallback key is behind `RuntimeServiceCore/FallbackKeys`**: open the one on paper, make the next one, sign once.
The root keys sign first and the fallback key last, so that a root key that is not at hand costs no fallback key. The
signer's signature and the fallback key's go with the event, the other named keys' only show that they are held.

**8. The question is `Views::TextOfSwitch`.** The keys in it are read from the bytes that are signed. What happens to the
devices is the broker's word, and stands below the warning that no root key undoes a switch.

**9. Which keys a switch may name is asked of the past it is written from.** The broker's check from ADR-146 asked the
log alone. It asks `KeyLog::RootKeysOfPast` now, the past with what the shelf gives back: a key that only a kept
replacement names stood there and can be chosen again, and one that a kept replacement put out did not.

## What this forecloses

Nothing in the rules or in what is kept. `EventsKnown` has one more list, so a screen and a broker of different builds do
not read each other, as with every change to these records before the first release.

## Limits

- **Nothing takes a real fallback key yet.** The only `FallbackKeys` is the fixture's, in `Tools/FixtureCore`, whose next
  key nobody has. A runtime without one says that a switch can't be made at this screen. Typing the key in the process
  that holds the window (ADR-078) needs decisions of the owner: how the key stands on paper, and where it signs.
- **The page lists 300 events.** More are counted, and can only be left out through their key.
- **Buttons of the same words stand below each key and each event.** A screen reader hears them apart only by what is
  read before them.
- **The page believes the runtime.** A runtime that is taken over can show other keys than it sends. The question
  that is signed shows the keys from the signed bytes, and that is the only place where they are sure.
- **Nobody has made a switch at the screen on Windows.** The tests press through it on the simulated platform.
