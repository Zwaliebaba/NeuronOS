# ADR-079 — Stating the accepted algorithms

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P23).

## Context

[Identity.md](../Identity.md#keys-signatures-and-algorithms) says that which algorithms count comes from the
key-event log: an event that a root key signs states the algorithms your devices accept for signing and for wrapping
keys. The record exists (`SetAlgorithms`), the rules carry it, and the key log answers `IsAlgorithmAccepted`,
`AreAlgorithmsAccepted` and `IsWrappingAccepted` from every list that no later list had seen, taken together. Nothing
made such an event, and nothing said what a device does when the list leaves out the only algorithm it has.

## Decision

### The wish

**A list of algorithms is prepared and submitted like every other event a root key signs**
([ADR-076](ADR-076-the-owners-door.md)): wish 9 of `AskPrepare` is the `SetAlgorithms` record itself, and the event is
handed in with a plain submit.

### What the list governs, and what it does not

**The list governs everything that is signed outside the key-event log, and how keys are wrapped for a device.** What
a device's working key signs — a token, a call, a change — the device key in a session's proof, and what a root key
signs that is no key event — an approval, a backup's permit — are checked against it where they are checked today, and
so is the wrapping of an epoch's key.

**It does not govern the signatures on key events.** A root key's algorithm, a device key's and the fallback key's
are fixed by the event that named the key, and an event's standing must not depend on a list that another event can
change: two devices with the same log would otherwise have to agree on the order of a list and a signature, which
the rules avoid everywhere else (R25). The fallback key in particular is checked against its commitment and nothing
else. A root key of an algorithm that no longer holds is replaced, or switched away from
([ADR-078](ADR-078-the-switch-through-the-owners-door.md)); it is not turned off by a list.

### A list that locks out is not prepared

**The desk refuses to prepare a list under which this device could sign nothing, or under which a root key that
stands could approve nothing**, with detail 224 `AlgorithmsLockOut`. It prepares a list only when all three hold:

- every key of this device's working key group and of its device key group is of a signing algorithm in the list;
- every key of this device's unwrapping key group is of a wrapping algorithm in the list;
- every root key, as the log stands, has every key of its group in the list's signing algorithms.

The third is there because a root key outside the list still signs key events, and nothing it approves counts: it
marks no task, approves no node to host, and no storage node takes its permit, so a total loss could not be undone
with it. One root key inside the list is not enough, because the other may be the one that is left. Whoever means to
stop trusting a root key's algorithm replaces the key first, and states the list after.

**Like the door's other refusals, this binds this door only.** It is not a rule of the log. A list that arrives by
sync is judged by the rules alone and takes effect.

### A device that knows only an algorithm that was withdrawn

**It stays a device of yours, and what it signs from then on counts for nothing.** Its membership is its addition,
which no list touches. Its tokens, calls and session proofs are refused by every device that holds the list, itself
included, and no key is wrapped for it once its wrapping algorithm is out. What it signed before the list is judged
from the log as before: a change that was admitted stays admitted.

**It says so.** When its log changes and its own working key's algorithms are no longer all accepted, the broker
writes one line on its console (`BrokerCore/KeyRenewal`). It does not make a new working key, because this build has
no other algorithm to make one of. It keeps running and keeps what it holds. When it starts the next time its signer
does not open, and the broker ends with that reason.

**The way back is a build that knows an accepted algorithm, or a list that names the old one again.** A root key can
state such a list from any device that can still sign. Updating a device is not built.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, not yet by MSVC
(`Tests/BrokerCoreTests/SwitchTests.cpp`, `AcceptedAlgorithmsTests`): a wider list is prepared, signed, taken and
counts, and the device signs on; a list without this device's signing algorithm, without its wrapping algorithm, or
for a key that is no root key is refused; a device that hears of a list without its algorithm says so, stays a device
of yours and keeps running.

## Limits

- **Only Ed25519 working keys and one wrapping algorithm are built**, so a list that moves a household to another
  algorithm can't be acted on yet. The check and the refusal are what this package adds.
- **No test has a root key of a second algorithm**, so the refusal is tested only with a list that leaves out both
  root keys.
- **The desk checks this device and the root keys, not the other devices.** A list can lock out another device of
  yours that this one can't speak for. The preview of a switch has no counterpart here.
- **No test has a second signing algorithm for a working key**, because none exists.

## What this forecloses

- Turning off what a root key's or the fallback key's signature does in the key-event log by a list.
- A device that goes on signing under an algorithm its own log no longer accepts.
