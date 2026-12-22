# ADR-032 — The rules for authority and commitment, and what the harness found

**Status:** not yet reviewed by the owner. Taken while carrying out the build the owner asked for, 2026-12-22. The
findings in the last section are for the owner to settle: each is a place where the design as written does not hold.

## Context

[Vision.md](../Vision.md#open-topics) names the next design step: write the rules that decide authority and commitment
as code and run them against every ordering. This ADR records that step. The rules are in the project `Rules`, their
tests and the harness in `Tests/RulesTests`.

The six design documents state the rules in prose. Writing them as functions forced a choice wherever the prose
leaves one open, and running them against every ordering showed where the prose is wrong. Both are listed here so that
the services built on the rules ([BuildPlan.md](../BuildPlan.md), P08, P11, P14, P15, P22) know what they rest on.

## Decision

### Shape

The rules are free functions in `Neuron::Rules` that keep no state, take no clock and do no I/O. Time is an argument.
Vision.md says "C functions". That sentence predates the tree's move to C++23, and the rules are C++23 like everything
else native: functions over plain structs, `noexcept`, with no class that holds anything between calls.

`Rules` references `Crypto` for the type of a hash, and `CoreLibrary`. It does not reference `Encoding`: a rule reads
a key event that is already decoded and whose signature the caller has already checked. Checking signatures and
decoding are the caller's job and a precondition of every function here. So is the chain: an entry of a device's
signing chain says which item an item follows, and the rules believe it. A caller that holds a chain without its items
must be able to check each entry by other means, or a relay can admit held work by lying about one entry
(`AChainEntryThatWasNotCheckedAdmitsHeldWork` shows the lie working). The encodings have to give that means.

| File | What it decides | From |
|---|---|---|
| `KeyEventLog` | Which key events count, who the root keys and devices are, heirs, *contested* | [Identity.md](../Identity.md#concurrent-identity-events), rules 1 to 7 |
| `Admission` | Whether a device's signed item is admitted, held or refused | [Identity.md](../Identity.md#device-lifecycle), cuts, lifts and held work |
| `DecidedOrder` | The status of a write to an object one device decides, through removal and heirs | [Objects.md](../Objects.md#the-deciding-device-is-fixed) |
| `Freshness` | A device's time and floor, expiry, whether its view of the log is fresh enough | [Identity.md](../Identity.md#when-a-suspension-bites) |
| `KeyEpoch` | Whether a device may write under a key epoch | [Objects.md](../Objects.md#encryption-and-keys) |
| `Intent` | What a receiver does with a request under an intent, and what the caller does next | [Failure.md](../Failure.md#intents-and-safe-retries) |

A log is judged whole, from the set of events, by `JudgeLog`. An event's authority is judged from its own past, which
is itself judged as a log. The ceiling is 512 key events (R16).

### Choices the design leaves open

1. **Which events are contradictory (rule 6).** Two replacements of a root key that remove each other's signer, in
   any circle, and two switches that had not seen each other. Nothing else contests an identity.
2. **Two replacements of the same root key that had not seen each other are not contradictory.** Both remove the same
   key and each adds its own. The one with the lower event hash stands, and the other is void.
3. **While the identity is contested, nothing that rests on root authority counts unless every contesting event had
   seen it.** Rule 6 says that both contradictory events are void and stops there. Read literally, that lets a removed
   root key add devices (finding 1 gives the ordering). So everything signed with root authority after the point the
   two sides share is void until a switch. A suspension rests on one device and still works while contested.
4. **An event signed with root authority is not authorized when its own past is contested.** A switch is the exception.
5. **A switch is not voided by rule 3.** A removal of the root key that signed a switch does not void the switch: the
   switch voids the removal, as rule 7 says of everything it had not seen.
6. **A suspended device may still suspend another, and a device may suspend itself.** Rule 3 says a suspension takes
   nothing from the suspended device's own key events, and a suspension is the only key event a device signs.
7. **A lift or an acceptance of held work changes only the cuts it had seen.** A suspension or removal made while
   apart stays in force. Where several cuts apply, an item is admitted when each cut either has it at or below its
   link, or was answered by an event that had seen that cut and accepts the item.
8. **After a lift, a device's work counts again** from the first item that cites a log position containing the lift
   and is signed under a working key whose certificate cites such a position too.
9. **An heir** must be a device of yours, not removed, and not the device it takes over from, and its start is never
   above the cut. `Name an heir` is accepted only for a removed device that has no heir standing: an heir is not
   replaced by naming another. Of two heirs named while apart, the lower start wins, then the lower event hash.
10. **Only the heir's entries that cite the event naming it are decisions.** What it signed before it could know that
    it is the heir is not put in order.
11. **A fork in the deciding device's own chain at one place holds both entries** until a cut names one branch.
12. **A replacement root key** must never have been a root key of this identity before.
13. **Key epochs: two checks.** The text rule of Objects.md (the epoch cites every withdrawal this device knows of),
    and a second check that every reader the epoch lists is a device of yours and not removed. Finding 4 is why.
14. **Intents: a receiver remembers the latest end it has forgotten**, and starts nothing it has no record of whose
    end is at or below that mark. An heir takes the mark over with the object's state. Finding 5 is why.
15. **Freshness:** a sync counts as evidence only if the other device is yours, not removed and not suspended, and
    its time is not ahead of now. With two devices in the identity, the caller is the only witness there is.

Left to the encodings (ADR-043, which is not merged yet): how an intent ID is derived from its parent,
and the contents of `State the accepted algorithms`, which the rules treat as an event that needs root authority and
nothing more. What the rules need from an item that is not in the key-event list: the log position it cites, and the
position its working key's certificate cites.

### What the harness checks

The harness is five tests in `LogHarnessTests` and `IntentHarnessTests`, beside 67 known-answer tests.

**Key-event logs.** Every log that is a household (two root keys, a laptop, a phone, a headless node) plus up to *n*
more events from a menu, where each new event had seen any closed set of the earlier ones and was signed either after
the household or with only the inception in view, which is what a back-dated event looks like. Two menus are run: 12
device events, and 14 root-key events. For every log:

- the judgment is the same for the events in another order of arrival (rule 1);
- there are exactly two distinct root keys;
- every event that counts was signed by a root key or a device whose own source counts and that it had seen (rules 2
  and 4), and no event counts that a removal or a switch that counts would void (rules 3 and 7);
- the last event, if a device signed it, changed no other event's standing, made no device yours, resumed none,
  admitted no item, put no entry in order and changed no heir; and if that device was removed, it changed nothing;
- the last event, if signed by a key that is not a root key, made no device yours, and changed nothing at all unless
  it contested the identity;
- in the order of an object the laptop decides, the entries in order form one line with one head, each by a device
  in the line of heirs, each admitted, none above its heir's start, and the same for any order of handing them over.

| Added events | Logs judged | Where |
|---|---|---|
| 2 | 2,432 | the build server, under the address sanitizer |
| 3 | 181,312 | the build server, on every change |
| 4 | 21,298,576 | by hand, about six minutes with clang 23 at `-O2` |

**Intents.** One intent, its caller, the receiver it is bound to and the device that becomes that receiver's heir.
Every state reachable by any interleaving of: the caller sends, is told nothing left, restarts, learns of the heir;
the network delivers any request any number of times, to either device, or never; each clock moves on, the receivers'
within the allowed skew; a receiver forgets a record; a time floor is lowered; the heir takes over from a start with
or without the receiver's work. That is 118,144 states. In each, the effect is in the object's order at most once,
has run a second time outside the order only where the heir ran an unmarked request meant for the removed receiver,
and what the caller was told is true.

**Time.** Every floor, clock, signed time and period over a small range: 20,736 cases.

Each check was tried against a deliberately broken rule to see that it fails. This is a bounded search and not a
proof, as Vision.md says.

## What this forecloses

The services call these functions and do not restate a rule. A rule changes here, with its test, or not at all. The
choices above are now what the code does, and several of them (3, 7, 9, 14) are visible to you as behaviour, so they
need the owner's review before the identity broker is built on them.

## Findings: where the design as written does not hold

Each has a test that fails if the behaviour changes, named `Finding…`.

**1. A removed root key can still contest the identity.** Identity.md, rule 6: "A root key that has been removed
can't cause it afterwards: by rule 3, whatever it signs that its removal had not seen is void." The ordering:

1. Inception with root keys 1 and 2.
2. Key 1 replaces key 2 by key 3. Every later event had seen this.
3. Much later, whoever holds the old key 2 and its PIN signs "key 2 replaces key 1 by key 4" and states that it had
   seen only the inception.

Events 2 and 3 had not seen each other and each removes the other's signer. That is rule 6's own case. Rule 3 does
not help: it voids event 3 only if event 2 counts, and event 3 voids event 2 in the same way. No function of the log
can tell "afterwards" from "while apart", because what an event had seen is whatever its signer states. So a root key
that leaks after its removal lets the thief contest the identity at any time. Under the literal rule the thief also
gains authority: with event 2 void, a device that key 2 adds from the old past counts. Choice 3 reduces this to
denial: every device added after the shared past stops being yours until the fallback key is used.

It also undoes removals. With a stolen laptop: (2) key 1 replaces key 2, (2b) key 1 removes the laptop, (3) as above
but having seen the household. The removal is void with everything else after the shared past, and the stolen laptop
is a device of yours again, with its work admitted, until a switch or until any interactive device suspends it. That
holds whichever root key signed the removal.

A fix needs something the log does not have today: for example, a removal of a root key that takes effect only once
a device-signed item has cited it for some period, or removed root keys that are destroyed rather than trusted to be
gone. This is for the owner. Until then the fallback switch is the only way out, which makes the fallback key more
exposed to use than the design assumes.

**2. Two removals that name each other's device as heir leave nobody to decide.** While apart, key 1 removes the
laptop with the phone as heir, and key 2 removes the phone with the laptop as heir. Each event is in order by its own
past. Together, every object either device decided is frozen, and `Name an heir` does not apply because each device
has an heir. The rules freeze the line. A way out, for the owner: let a later event name an heir for a device whose
heir is itself removed without one.

**3. Other answers of *done* can be taken back.** Objects.md: "A done from a removed deciding device, above its
heir's start, is the one done that can be taken back." Two more:

- A deciding device whose store is put back to an earlier state (a platform backup, a copied disk) numbers its next
  item as before and decides one place twice, with *done* both times. Nothing was removed. The rules hold both
  entries until a cut names one branch, so one *done* is taken back.
- Where two heirs were named while apart, what the losing heir decided as heir is held, and it had answered *done*.

**4. Citing every withdrawal does not cover a reader that stopped being yours without one.** A device stops being
yours with no withdrawal event when the event that added it becomes void. Ordering: key 2 adds a tablet; apart from
it, key 1 switches to the fallback key. The switch voids the addition. An epoch made by a device that had seen only
the addition lists the tablet. A device that holds both finds no withdrawal the epoch fails to cite, and by the text
rule keeps writing under a key the tablet holds. Choice 13 closes it.

**5. Lowering the time floor runs a forgotten intent a second time.** Failure.md: "an intent is never forgotten while
a request for it could still be started." The steps the harness prints: the caller sends; the request arrives and
runs; the receiver's clock passes the end and the skew, and it forgets the record; its time floor is lowered; a second
copy of the request arrives, inside its end again, and runs. The same happens across a handover, where the heir's
clock is behind. Choice 14 closes it.

**6. Two contradictory switches use the one-time fallback key twice.** Rule 7 handles them in the log. The fallback
key's signature scheme must survive two signatures by the same key, or the second switch leaks it. This is a note for
the signature work (ADR-030 and ADR-031, which are not merged yet).
