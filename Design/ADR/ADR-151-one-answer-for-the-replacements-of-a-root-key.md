# ADR-151 — One answer for the replacements of a root key, however they arrive

**Status:** the owner chose this way on 2026-12-26 ("Change the rules, three parts"), of those under
[The other ways](#the-other-ways). The text is not yet reviewed by the owner. It changes
[ADR-032](ADR-032-the-rules-for-authority-and-commitment.md), choice 2, and
[ADR-033](ADR-033-frontiers-in-layers.md), third revision, point 4 and "What can be left out".

## Context

`JudgeLog` is a function of the events it is given (R21, R25). A device does not keep every event: it drops what the
judgment marks as one that can be left out, and takes it again when it is offered and would then not be marked
(ADR-033). So two devices agree only if they also end with the same events, whatever the order of arrival. The
harness checks that, and it passed. It should not have, in two cases.

**Three replacements of one root key.** The first root key signs three replacements of the second, each resting on
the inception: A; B, with a lower hash than A; and C, with a lower hash than B, which names A. Then

- B stood against A, by the lower hash (ADR-032, choice 2);
- C stood against B, by the lower hash;
- A stood against C, because C names A and so "was signed knowing the key was gone" (ADR-033, third revision, 4).

A replacement that lost to one that counts could be left out, and a name that is not held is not there. So a device
that held two of the three dropped one and forgot that it mattered:

| Held | Judged before this change | Second root key |
|---|---|---|
| A | A counts | A's |
| A, B | B counts, A dropped | B's |
| B, C | C counts, B dropped | C's |
| A, C | A counts, C dropped | A's |
| A, B and C, given at once | a circle: all void, the identity contested, all three kept | the old one again |

With the broker's own key log, real hashes and real signatures, four logs that were given the same three events
ended with four different pairs of root keys. Two whole installations that reach each other did agree again, because
a device that newly takes an event a root key signed asks its peers for everything once more. But what they agreed
on was decided by which machine was off when, and after that, handing one of the old events in again moved both
machines to that event's key, with no new signature. What the displaced key had signed went with it.

**An event that rests on a refused event.** A root key signs an event that nobody had the authority to sign, and
then a second event whose rests-on list names the first beside what its authority really comes from. No device
writes such a list. A key log that was given the two in one call held both, because what a remaining event rests on
is not dropped, and the second counted. A key log that was given them apart refused the first, which is for good,
and the second waited for ever.

Both need the signature of a root key that counts, and whoever has one can already replace the other key. What they
gained here was different: root keys that depend on the machine, and a way to change them later that needs no key.
Neither happens by accident. No real identity existed when this was found, so the change needed no migration.

**Why the harness passed.** It gave each added event a higher hash than the ones before it, and an event can only
name earlier ones. So no log in it had an event with a lower hash than an event it names, which real hashes give
half the time, and C above is such an event. The second case needs a made-up list, which its menus did not make.

## Decision

1. **A replacement of a root key is never left out because another replacement voids it.** It is left out when it
   never had authority, when a switch voids it, or when what it rests on is left out. Which replacement stands is
   worked out among the replacements, and a device that had dropped one would work it out from fewer. This is the
   sentence of ADR-033's first draft, "each layer is judged from the layers above it", kept for the layer of
   replacements: what a device drops there is decided by a switch or by nothing.
2. **Of two replacements of one root key the one with the lower hash stands, whatever either names.** The sentence
   "the one that names the other is void" is gone. The replacements of one key, as one event made it a root key, are
   then in one order, so the replacements that one key signs of another make no circle among themselves. Whoever
   holds a root key holds more than that key, and can still contest the identity alone: see
   [What it costs](#what-it-costs).
3. **An event that rests on an event nobody had the authority to sign has no authority either.** Whether an event
   has authority is a function of what it rests on, all the way down, and never changes, so this is the same for
   every holder in every order.

What a losing replacement's key signed is left out as before. Such an event rests on the losing replacement, it is
of the layer below, and whether the replacement lost is the same for every holder by point 1. Without this the key
of a losing replacement could fill the layer of ordinary root-key events.

Point 2 alone does not do it. With it and without point 1 the harness finds a circle through rule 3: the first key
replaces the second; the second replaces the first and names that replacement; the first replaces the second again,
with a lower hash, and names the second key's event. Point 1 alone does do it, but then the three replacements
above are a circle for every holder, and one root key contests the identity with three events of its own.

## What it costs

- **A replacement that knows of another can take its place**, when its hash is lower. Before, it was void. That
  protection was thin: a signer who leaves the name out got the same effect before this change. But a person who
  replaces a key that is already replaced can now undo the first replacement and what its key signed. So the broker
  prepares no replacement of a key that is no root key as this device judges, and answers with detail 226
  `KeyIsNoRootKey` *(owner, 2026-12-27)*. It answers the same when one is handed in that was prepared before the
  other replacement arrived. That keeps a person from undoing their own replacement on a device that has heard of it.
  It does not hold a device that has not heard of the first, nor whoever signs without the desk: between those the
  rules decide, by the lower hash. Nor is it asked of a replacement that another device hands over, by sync or with
  the lift of a suspension: the one that stands may come to a device that holds another.
- **Losing replacements stay in the log**, and count toward the 512 of their layer. One root key can fill the layer
  by itself with 512 plain replacements of the other key, after which no replacement is taken until a switch empties
  it. **At that ceiling the order of arrival decides again**: which 512 a device holds is first come, first held, so
  a device that is given the lowest hash after its layer is full never takes it, and stands on another key than a
  device that was given it first. Neither is contested, and only a switch ends it. Before this change a loser was
  dropped on arrival, and filling the layer took a chain of 512 replacements that all count. Keeping the same
  512 on every device, by a fixed order, was tried in the harness and is worse: whoever signs replacements then
  chooses which ones go, also the owner's on a device that holds it. So this stays as it is *(owner, 2026-12-27)*.
- **Whoever holds one root key can still contest the identity alone.** They sign two replacements of the other key,
  and with the key that the losing one named they replace their own key, without naming the winner. That was so
  before this change and is not changed by it.
- **A circle that both keys make is still a contest**, as rule 6 of Identity.md says, and only the fallback key ends
  it.
- **An older replacement with a lower hash still displaces the one that stands**, whenever it arrives. That is
  ADR-032's choice 2 and is not changed. What is changed is that, below the ceiling of the layer, every device then
  comes to the same answer, and that the answer does not move again when an event that is already known is handed
  in once more.

## The other ways

- **Point 1 alone.** The smallest change. One root key can then contest the identity alone with three events, and a
  person's slip (two replacements while apart, and a third of the same key) costs the fallback key.
- **Only the broker refuses to prepare the third replacement.** No rule changes. It stops the slip and nothing else:
  whoever signs with a root key does not go through the desk's preparing. The refusal was built later beside the
  rule change, for the cost named above.
- **Leave the rules and write the limit down.** R25 and `KeyEventLog.h` would then say what the code does not do.

## What the harness checks now

- **Both orders of hashes.** Every menu is run twice: with a later event having the higher hash, as before, and with
  a later event having the lower hash.
- **A menu of replacements with the holders checked to the end.** Four replacements and two additions by the keys
  they bring in, three events deep, holders checked at every depth. The two larger menus stop checking holders one
  event short of their depth, because that check costs some sixty judgments a log, and three events are what the
  circle takes. This menu fails on the rules as they were, with the three replacements above.
- Known answers: `ThreeReplacementsOfOneRootKeyGiveOneAnswerHoweverTheyArrive`,
  `OfTwoReplacementsOfOneRootKeyTheLowerHashStandsAlsoWhenItNamesTheOther`,
  `WhatTheKeyOfALosingReplacementSignedCanBeLeftOutAndTheReplacementCannot` and
  `AnEventThatRestsOnAnEventNobodyCouldSignHasNoAuthority` in the rules' tests, each of which fails on the rules as
  they were; `ThreeReplacementsOfOneRootKeyLeaveEveryLogWithTheSameRootKeys` and
  `AnEventThatRestsOnARefusedEventIsNotTakenHoweverItArrives` in the broker's, with real hashes and signatures; and
  `ThreeReplacementsOfOneRootKeyLeaveBothMachinesOnTheSameRootKeys` between two simulated installations.

**What was run**, all on Linux with g++ 13 and a stand-in for the test framework, since the container has no MSVC;
the Windows jobs of CI are the first real build. The rules' suite at `-O2`: 108 tests, none failed, in 35 s, of which
the harness is 34 s: 111,768 device logs, 217,830 root-key logs and 14,124 logs of the replacement menu, each in both
orders of hashes. Judging every log twice doubles the harness's time, and the replacement menu adds 12 s to the 23 s
of the other two. Under AddressSanitizer: the broker's suite, 715 tests, the
object store's, 223, the runtime service's, 250, and the system tests without the real installations, 80; none
failed. By hand, with `NEURON_LOG_HARNESS_DEPTH` at 4: 21,345,432 device logs in 35 minutes and 52,057,830 root-key
logs in 78 minutes, each in both orders of hashes and with the holders checked three events deep; none failed.

The harness runs two of the orders that hashes can have, rising and falling with the order of making; three events
have six. The security review of this change ran every order of hashes, every order of arrival and every way to cut
the arrival into calls, on menus of its own: 64 million logs at depth 4, none failed. That explorer is not in the
tree.

This is a bounded search and not a proof, as before, and this ADR exists because the bound had a blind side. The
argument beside it: within the layer of replacements nothing is dropped because of that layer, below its ceiling, so
devices that were offered the same replacements hold the same ones, and a function of the same events gives the same
answer.

## Beside ADR-148 and ADR-149

[ADR-149](ADR-149-a-switch-stands-on-the-fallback-key.md) is unchanged: a switch by a key that a replacement brought
in stands although that replacement was made void. What changes is where that replacement is. Under
[ADR-148](ADR-148-what-a-switch-brings-back.md) a device that had dropped it kept it on the shelf, in the room of a
kept key, and took it from there with the switch. A replacement that lost to another replacement is now held in the
log, so for it that way round is not needed; it is still needed for a replacement that a switch made void. This
change leaves ADR-148's code as it is. Two of its tests said where a losing replacement is, and now say that it is in
the log and not on the shelf; the others pass as they were. What of it has become unnecessary is taken out in
a change of its own.

## What this forecloses

"Had seen" no longer decides anything between two replacements of one key. A device keeps every replacement that
had authority until a switch voids it, so the layer of replacements only shrinks by a switch.

## Limits

- Point 3 closes resting on a refused event. An event may still rest on one that is void for now, which is
  legitimate, and there the answer hangs on the holder asking again for what a waiting event rests on (ADR-033).
  The harness checks that with made-up lists, by hand.
- A device that got an event of case 2 in one call before this change holds it. No real identity exists, so nothing
  is written for that.
