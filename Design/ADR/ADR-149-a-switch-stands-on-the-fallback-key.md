# ADR-149 — A switch stands on the fallback key

**Status:** the owner chose this way on 2026-12-26, of the three under [The three ways](#the-three-ways). The text
is not yet reviewed by the owner. Written for a finding of the security review of
[ADR-078](ADR-078-the-switch-through-the-owners-door.md)'s limit, in the rules as they were first built.

## Context

A switch is signed by the fallback key and by a root key
([Identity.md](../Identity.md#the-fallback-key)). The rules ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md))
treat it like every other event a root key signs: its authority comes from the event that made the signing key a
root key, and by rule 4 it is void when that event is void.

That gives whoever holds an older root key a say over the switch. Take a household whose second key replaced the
first by a third. The owner holds the third key and the fallback key.

- **A rival.** The holder of the second key signs another replacement of the first key, from the inception alone,
  with a lower hash. By ADR-032, choice 2, it stands and the owner's replacement is void. The owner's switch, signed
  by the third key, leaves the rival out and so voids it; the rival voids the replacement; the replacement is where
  the switch's authority comes from. That is a circle. The rules void all three and call the identity contested.
- **The removed key.** The holder of the first key, which was replaced, removes the second from the inception. This
  is finding 1 of ADR-032, and no pair of replacements of one key is in it. The two replacements remove each other's
  signer, the switch by the third key voids the one and rests on the other, and it is the same circle.

So the switch does not do what Identity.md says of it. ADR-032 settled finding 1 with "the fallback switch stays the
only way out". For a switch signed by a key that a replacement brought in, there was no way out. Three cases as the
rules judged them before this change, each a test that failed then and that the rules now decide for the switch:

| Case | Before this change |
|---|---|
| The switch counted, and ended the second key. The rival arrives later. | The switch is void, the device the third key added is void, the identity is contested, and no later switch by the third key counts. An ended key contests for ever. |
| The rival is known first. The switch leaves it out. | The switch is void and the identity is contested. |
| Both keys of the inception were replaced over the years, the ordinary way. Either old key signs one event. | The identity is contested, and no switch that the owner can sign counts: both keys they hold rest on a replacement. |

The third row is wider than the review's wording. An identity that has replaced both root keys has no working switch
against anyone who finds either old security key and its PIN.

No real identity existed when this was found, so the change needed no migration.

## Decision

**A switch stands on the fallback key and on nothing a root key signs later.**

1. **Whether a switch has authority is judged once, in what it rests on.** As today: the fallback key is the one that
   was committed to, and the root key that signed beside it is a root key, both in the log made of the events the
   switch rests on, all the way down. Nobody but the signer chooses those events, and nothing that arrives later is
   among them.
2. **From then on its authority comes from the event that committed to the fallback key**: the inception, or the
   switch before it. Rule 4 reaches a switch from that event and from no other. It no longer reaches it from the
   event that made the signing key a root key.
3. **Only a switch voids a switch.** Rule 7 is unchanged: two switches of which neither names the other or rests on
   it are contradictory. Rule 3 already left a switch alone (ADR-032, choice 5).

Everything else follows from the rules as they are. A switch that counts voids every event of a root key that it
does not name and that does not rest on it, the rival and the removed key's event among them, whenever they arrive.
With those void, the owner's replacement counts, and so does what the third key signed that the switch names.

**Why this is the owner's side.** The circle exists because an event without the fallback key's signature can take
away what an event with it rests on. Under this rule it can't, so the holder of the fallback key wins the circle,
and the forger does not have that key. The root key beside it stays what Identity.md calls it: the thing that makes
a found copy of the fallback key useless. It is checked where the signer stood, not where the log has come to.

### In the code

`Rules/KeyEventLog.cpp`, nine lines. `FoldRoots` remembers which event committed to the fallback key, and
`IsAuthorized` gives a switch that event as its source instead of the event that made its signing key a root key.
`JudgeWithin` is untouched: spreading void, circles, the contest and what can be dropped all go by the source.

No encoding, no stored format and no number changes. `BrokerCore` needs no change for this rule: the desk's preview
(`KeyLog::JudgedWith`) calls the same rules.

### In the texts

[Identity.md](../Identity.md#concurrent-identity-events) says it in rules 4 and 7 and under
[The fallback key](../Identity.md#the-fallback-key), where the first accepted limit is wider (see
[Limits](#limits)). [ADR-032](ADR-032-the-rules-for-authority-and-commitment.md) points here from choice 5 and from
finding 1, and lists the harness's new checks. Rule 6's advice stays: a removed security key is destroyed, not put
away. ADR-078's limits stay as they are.

## What was checked

On Linux with g++ 13, before the first build by MSVC, which is CI's.

**Known answers**, `Tests/RulesTests/KeyEventLogTests.cpp`, seven new tests. Four are the cases above and failed
before the change. `ASwitchThatNamesTheRivalStandsAndTakesTheRivalWithIt` fixes what the rule does with a made-up switch (see
Limits). `ASwitchFallsWithTheSwitchThatCommittedToItsFallbackKey` passes before and after: rule 4 still holds
between switches.

**The harness**, `Tests/RulesTests/LogHarnessTests.cpp`. It had never signed a switch with a key that a replacement
brought in, which is why it did not find this. The root-key menu has one more event, "key 3 switches to keys 3 and
4", and three more checks for every ordering:

- an event without the fallback key changes the standing of no switch, whatever it says it had seen;
- after a switch whose root keys are still the root keys, a key that is not one of them changes nothing at all and
  does not contest the identity;
- a switch that counts in the log of what it rests on counts in the whole log, with its root keys and commitment in
  force, as long as the log holds no other switch; and one that does not count there never counts.

Each of the three was run alone against the rules as they were and fails there at depth 3, the first after 55 logs:

```
a switch with the fallback key and a root key of what it rests on does not count.
  0: key 1 replaces key 2 by key 3, names the household
  1: key 1 replaces key 2 by key 3, names the household
  2: key 3 switches to keys 3 and 4, names the household and 1
```

The old check "an event counts that no root key signed" now asks of a switch that the event that committed to its
fallback key counts, and no longer that the event that made its signing key a root key does.

| Run | Logs judged | Result |
|---|---|---|
| Depth 3, device menu, `-O2` | 111,768 | passes |
| Depth 3, root-key menu, `-O2` | 217,830 (177,212 before the new event) | passes |
| Depth 2, both, AddressSanitizer and UndefinedBehaviorSanitizer | whole suite, 102 tests | passes |
| Depth 3, both, every event rests on every maker (`NEURON_LOG_HARNESS_RESTS_ON_EVERY_MAKER`) | 329,598 | passes |
| Depth 4, device menu, by hand, `-O2`, 10.5 minutes | 21,345,432 | passes |
| Depth 4, root-key menu, by hand, `-O2`, 23 minutes | 52,057,830 | passes |

**The services**, at `-O2`: `BrokerCoreTests` (632 tests), `ObjectStoreCoreTests` (190) and the switch between two
simulated installations in `SystemTests` pass. No test outside `RulesTests` had to change, and `BrokerCore` did not:
`ASwitchByAReplacedInKeyEndsTheContestOfTheKeyItReplacedThroughTheDoor`, from the security review, takes the third
case through the owner's door.

The security review added two menus of its own at depth 4, one with a switch on a second fallback key and one with
a switch by a key whose replacement lost: 2,480,982 and 4,227,600 logs, which pass. The menus on the build server
have no switch on a second fallback key; `ASwitchOnTheNextFallbackKeyStandsAgainstARivalToo` is the known answer for
it. The second check stops asking once a root key is replaced after the switch.

This is a bounded search and not a proof.

## Limits

- **The rules judge a switch only when every event it rests on is held.** A store may have dropped such an event
  ([ADR-033](ADR-033-frontiers-in-layers.md)). A device's own broker keeps what a root key's event took away
  ([ADR-148](ADR-148-what-a-switch-brings-back.md)), up to the bounds of its shelf, and offers it again when a switch
  is taken that rests on it. Beyond those bounds, and on a machine that keeps no shelf, such a switch waits.
- **The fallback key now switches with a few more keys.** Identity.md accepts that the fallback key and any security
  key that was ever a root key can switch. Under this rule the same holds for every key that a replacement ever
  named which was authorized in its own past, whether or not it came to count. Three kinds of people hold one. You,
  with the security key of a replacement that lost. Whoever holds a root key or a removed one, who gains nothing:
  that key and the fallback key could switch before. And whoever had a root key in hand for a while and signed a
  replacement that names a key of their own: before, once that root key was replaced, their key and the fallback
  key only contested the identity, and now they switch. That is the one real widening. In every case the fallback
  key is needed. Without it nobody gains anything: the first two harness checks say so for every ordering.
- **A made-up switch can name the rival and still stand.** It rests on the owner's replacement, names the rival,
  and counts. The rival then counts up to the switch, and what the replaced-in key signed before is void. Only
  whoever holds the fallback key can write that, and it gives them less than leaving the rival out. A device never
  writes it: it rests a switch on a key that is a root key as it judges what the switch names.
- **A wrong switch is as final as before.** A switch that names a root key you did not mean is undone only by the
  next fallback key.
- **A spent fallback key is still dangerous**, as before: with an old root key it signs a second switch that
  contradicts the first. Not changed here.

## The three ways

**A. A switch stands on the fallback key** (this ADR). Nine lines in `Rules`, no format, three harness checks that
hold for every ordering. It also closes the third case, which the other two leave open. Its cost is the widened
limit above, and that it changes rule 4, which every device must judge alike: it had to be in before a real
identity existed.

**B. Keep the rules, and write into Identity.md: after you replace a root key, switch.** No rule changes. But:

- the switch has to be signed by the key that did the replacing, not by the new key, or it rests on the replacement
  and is caught the same way. The door would have to enforce that;
- every replacement then spends a fallback key: the paper comes out of the safe, and a new one is written down;
- it protects only those who did it. Whoever replaced a key and did not switch finds out when the old key turns up,
  and then nothing they can sign helps;
- nothing can then give back what the old key's event took away in that case.

**C. Replace "the lower hash stands" for two replacements of one key** (ADR-032, choice 2). It does not close the
flaw. The second and third cases need no rival: the removed key's own replacement makes the same circle
(`ASwitchByAKeyThatAReplacementBroughtInEndsTheContestOfTheKeyItReplaced` failed with no two replacements of one
key in the log). And every other tie-break I can find is worse for honest devices: calling the two
contradictory makes two devices of yours that replace the same lost key while apart need the fallback key, and
nothing in the log says which came first (R25). C can be taken beside A, and A does not need it.

A variant of A was weighed: keep rule 4 and only settle a circle that holds a switch for the switch, as the review
suggests. It gives the same answer in every case but the made-up switch above, which it voids. It needs the circle
logic of `JudgeWithin` changed, and the third harness check no longer holds as stated. A is smaller and its
invariants are plainer.

## Which keys a switch names

This rule changes who may sign a switch, not which keys a switch may name. The rules have always let a switch name
any two keys, so a switch that names a key you did not mean is as final as before, and the door's check of the
named keys ([ADR-078](ADR-078-the-switch-through-the-owners-door.md)) stays the only guard there.

## What this forecloses

- An event of a root key that undoes a switch. After a switch, a security key that is no root key any more is
  harmless without the fallback key.
- A harness check that asks, of a switch that counts, that the event which made its signing key a root key counts.
