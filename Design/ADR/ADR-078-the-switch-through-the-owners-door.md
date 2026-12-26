# ADR-078 — The switch through the owner's door

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P23). What is under [What this forecloses](#what-this-forecloses) and [Limits](#limits) should be looked at
before a screen is built on it.

## Context

[Identity.md](../Identity.md#the-fallback-key) says what a switch is: the fallback key and a root key together name
the root keys from then on, and every event that rests on root authority and is not in the past the switch names is
void. The rules judge one ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md),
[ADR-033](ADR-033-frontiers-in-layers.md), rule 7), the encoding has its record, and the key log checks its two
signatures. Nothing made one. The owner's door ([ADR-076](ADR-076-the-owners-door.md)) prepares and takes every other
event a root key signs, and refuses all but a removal while the identity is contested.

A switch differs from those events in three ways that the door has to answer:

- **It is the one event that takes things away from you by what it leaves out.** A switch signed from the wrong past
  voids devices of yours.
- **It is the one event whose signer is not a root key as the log stands.** After a forged replacement, the root key
  you still hold is none any more.
- **It is the one event the door must take while the identity is contested**, because it is what ends the contest.

## Decision

### The wish, and which past a switch names

**A switch is prepared like every other event, from a wish.** The wish holds what only the person can say:

| Record (`Encoding/OwnerRequest.h`) | Fields |
|---|---|
| `SwitchWish`, wish 8 | the fallback key's public half, a key group; the two root keys from then on, in the order of their names; the next commitment; `notYours`, up to 2,048 names of events, in ascending order |
| `SwitchPrepared`, result 5 | the event's bytes; whether this device's view of the log is fresh; whether the switch ends a contest; the root keys after it; the root keys that end; the devices lost; the devices that come back; the events that become void |
| `AskSubmitSwitch`, request 5 | the event with its signatures; `shown`, a signature record, which may be empty |
| `AskEvents`, request 6, and `EventsKnown`, result 6 | every event this device holds: its name, kind, signer, subject, whether it counts, whether it is only kept; and whether the identity is contested |

**The switch names everything this device holds except the events the person says are not theirs.** The person does
not pick a point in time: the log is no line. They pick the events they did not sign, from the list `AskEvents`
gives, and the device writes the switch's lists from its log judged without those events
(`KeyLog::WithLists` with `_notYours`). What rests on an event that was left out is left out with it, because without
it that event is not complete. `notYours` may name any held event but the inception and a suspension, which no root
key signs.

**The fallback key's public half is in the wish, and its secret half never reaches the broker.** The commitment in the
log is a hash, so the device can't write the event without the public key, and can check the one it was given against
the commitment.

### What a switch would void is shown before anything is signed

**Preparing a switch judges the log twice: as it stands, and with the switch in it.** `KeyLog::JudgedWith` copies the
held events, adds the prepared event as if it were signed by the root key named, and judges until nothing more is
spent, the way the log itself does. `SwitchPrepared` is the difference between the two judgments. Preparing changes
nothing in the broker or in the store.

**A switch that would not count is not prepared**, with detail 222 `SwitchWouldNotCount`: the fallback key is not the
one committed to, the root key named was none in the past the switch names, or the switch would be void for another
reason. The person learns that before they take a key out of a safe.

**Approvals are not listed apart.** An approval is given by a root key and is in force only while that key is a root
key ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)). The answer lists the root keys that end, which
says which approvals go: every one that such a key gave. They are kept for each task by the device that decides it,
so no one device can list them all.

**The preview is this device's view, and says how old it is.** `isViewFresh` is false when the device has not read
another device's log to its end lately ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)). An event this device does not
hold is not named by the switch and is void with it, whoever signed it. Whoever is at the screen should sync first
where they can, and the screen should say so when the view is not fresh. A switch is still prepared then: the device
that is left after a theft may be the only one.

### A switch is taken only when its root keys have shown themselves

**The door takes a switch only through `AskSubmitSwitch`, and only when every root key the switch names has signed the
event's name.** The signature is in the event's own record, as it is for the root key that signs the switch, or in
`shown`. Otherwise the answer is detail 223 `RootKeyNotShown`, and a plain submit of a switch gets the same.

A switch that names a root key nobody holds leaves an identity with one root key, or none, and no way back: the
fallback key is spent and the next one is only a commitment. A typing error in a public key would do it. The rule is
this door's own, like its refusal while the identity is contested: it is not in the stored event, not checked by
another device, and no rule of the log. A switch that arrives by sync is judged by the rules alone.

**The new root keys therefore have to be at hand when the switch is signed.** A root key that stays, as when the
fallback key is spent on purpose, has shown itself if it is the one that signs the switch.

### While the identity is contested

**A switch is prepared and taken while the identity is contested.** The desk handles it before it asks whether the
identity is contested. The answer says `endsContest`.

**What was only kept is settled by the switch, and the answer says how.** While the identity is contested a removal
is kept ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md)). After the switch the rules judge it like any
other event:

- A removal that a root key of the past the switch names signed, and that the switch names, counts from then on.
  Nothing has to be done again.
- A removal that the switch leaves out, or whose signer was replaced in the past the switch names, is void. The
  device is yours again. `devicesBack` lists these devices, and the person removes them again with a new root key.

So the person says which side of the contest was theirs by what they put in `notYours`, and reads in the answer what
that costs.

### After a switch

Nothing here is new machinery. The broker already acts on every change of the log
(`ServingParts::OnKeyLogChanged`), and a switch is one:

- **A device whose addition is void is no device of yours.** Sessions are made with accepted devices only, so it gets
  none, and the egress check refuses it. Its working key's certificate counts for nothing, because every check goes
  through its device's standing.
- **Epochs with a reader that is gone end**, and the next write starts a new one without it
  ([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)).
- **What the store holds of void events is dropped** once the switch is durable, as after any event that spends
  others (ADR-033).

**A device whose own addition is void says so.** It writes one line on its console each time its log changes while
that is so, and answers a request to prepare any event but a switch with detail 225 `DeviceNotYours`. It keeps
running: it holds your data, and the person may want to add it again.

**Such a device still prepares and takes a switch.** A forgery can leave you no other: whoever holds one root key
replaces the other and names nothing that key signed, and every device the replaced key added is void for good
(rule 3). The switch that ends the forger's key then has to be made on a device that is none of yours. Preparing
gives away nothing and changes nothing, and taking needs the fallback key and a root key, as everywhere. The
security review of this package found the refusal in front of the switch, and moved it behind (2026-12-25). When it starts the next time its signer does not open, because
the log names no such device, and the broker ends. It is added again with a new root key, as a new device with a new
name.

### Where the fallback key is typed in

**At the screen of a home device you sit at, and it goes no further than the process that holds the window.** That
process ([ADR-123](ADR-123-who-holds-the-window.md)) already is where a security key is asked for its signature. It
takes the written-down key, makes the one signature over the event's name, wipes the key, and hands the signature to
the broker with the rest. The runtime, the broker, the store, an app and another machine never see it. The new
fallback key is made there too, before the switch is prepared, and shown to be written down; only its commitment
goes into the wish.

**In this package that place is the fixture tool.** `Tools/FixtureCore/OwnerBox` plays the holder of the fallback
key as it plays the holder of a root key. Every fixture identity commits to one fallback key, whose two halves are
written out in `Tools/FixtureCore/FixtureKeys.h`: making a hash-based key took 2.7 s in an unoptimized build
(g++ 13 `-O0`, one run) and 0.17 s optimized, and a fixture is made in most tests. A signature took 17.8 s and 1.0 s.
A fixture's switch commits to a next key nobody has, so a fixture identity switches once.

### Numbers

`ServiceDetail` 222 `SwitchWouldNotCount`, 223 `RootKeyNotShown`, 224 `AlgorithmsLockOut`
([ADR-079](ADR-079-stating-the-accepted-algorithms.md)), 225 `DeviceNotYours`. No hash kind was needed: 34 and 35
stay free.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, not yet by MSVC:

- `Tests/BrokerCoreTests/SwitchTests.cpp`: a forged device and a forged replacement of a root key are undone, the
  second by the key it replaced; what is refused; the contest and what comes back; two switches that did not know
  each other leave the identity contested with both in the store; a reader that is gone gets no new epoch; a device
  whose addition is void says so; and the power fails after every third step of taking a switch, after which the
  store holds the log before the switch or the log with it, and a restarted broker ends where an uninterrupted one
  does. A device that a forged replacement made void prepares and takes the switch that ends the forger's key.
- `Tests/RulesTests`: a switch written the way the desk writes it undoes a forged replacement and what rests on it.
  The harness already orders switches with every other event of a root key.
- `Tests/SystemTests/RootKeySwitchTests.cpp`: between two simulated installations, a forged node reaches both, the
  center switches with the fixture's SLH-DSA fallback key, the edge hears of it by sync, and both end with the same
  devices and root keys.

## Limits

- **What a forged event had already made void for good stays void.** A forged replacement or removal voids what its
  key signed that it had not seen, and a store drops what is spent (ADR-033). A device that no longer holds such an
  event can't name it in the switch, so the switch does not bring it back. A device added that way is added again.
- **After a forgery that voids every device, the switch ends the forger's root key and gives no device back.** The
  additions are dropped, so the switch can't name them. The device that made the switch is still none of yours: it
  prepares no addition, makes no session, so the switch does not leave it by sync, and it does not start again. How
  a first device is added to an identity that has root keys and no device is not built. The owner left it to coming
  back from a total loss (P50) on 2026-12-26. [ADR-148](ADR-148-what-a-switch-brings-back.md) says how the devices themselves
  come back, and is not built.
- **An event this device has not heard of is void after the switch**, yours or not. The preview can't list it.
- **`notYours` holds 2,048 names.** A forger who adds more events than that is undone by leaving out the event their
  authority rests on, not each event.
- **The preview trusts the broker that makes it.** A broker that was taken over can show a preview that is not true.
  The screen can't check it without the rules, which it does not have.
- **The door's rule on shown root keys binds this door only.** Whoever builds a switch by hand and syncs it in has
  the fallback key and a root key, and is the owner as far as the rules can tell.

## What this forecloses

- A switch that is prepared on one device and taken on another without the new root keys present.
- A fallback key that is typed into, or kept by, any process but the one that holds the window.
- A preview that lists approvals by name. It lists the root keys whose approvals end.
