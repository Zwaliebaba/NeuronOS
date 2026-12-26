# ADR-076 — The owner's door

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P22). What is under [What this forecloses](#what-this-forecloses) should be looked at before a screen is built
on it.

## Context

[Identity.md](../Identity.md#device-lifecycle) lists what you do with your devices: add one, suspend one, lift a
suspension, remove one and name its heir, accept held work, lower the time floor. Until now the identity broker took
key events only from its object store, which had them from another device. Nothing let the person at this machine ask
for one. The same is true of tasks, sensitivity and approvals, which another package builds
([ADR-041](ADR-041-a-touch-for-sensitive-approvals.md)).

Three things were fixed before this decision:

- **The broker holds no root key**, and no click stands in for one (ADR-041).
- **The screen has one channel, to the runtime** ([ADR-123](ADR-123-who-holds-the-window.md)), and no app can reach
  what the owner alone may ask.
- **The runtime and the screen hold no key and are not trusted with authority** ([Platform.md](../Platform.md)).

## Decision

### The path

**The runtime makes a request from what the person does on the screen** ([ADR-107](ADR-107-how-neuroncore-asks-you.md)),
**and the broker believes nothing of it unchecked.** It is call 10 of the runtime to the broker, `OwnerAsks`, whose
answer `OwnerAnswered` carries the broker's answer back the same way
([ADR-111](ADR-111-the-calls-between-the-services.md)). The call's own outcome says only that it was carried.

| Record (`Encoding/OwnerRequest.h`) | Fields |
|---|---|
| `OwnerRequest` | version; desk (1 identity, 2 tasks, 4 pairing, 5 backup; 3 is kept); body, 1 byte to 4 MiB, the desk's own record |
| `OwnerAnswer` | version; outcome, one of the fixed ones; detail; body, up to 4 MiB, there when the effect is done |

A desk is a part of the broker that reads its own body. The identity's desk is `BrokerCore/IdentityDesk`. The desk for
tasks is `BrokerCore/TaskDecisions` ([ADR-087](ADR-087-the-workspace-as-merge-objects.md)).

### The door gives no authority

**Nothing in a request is believed, because the screen or the runtime may have been taken over.** Three rules follow,
and every desk keeps them:

1. **A request is carried out only if any device of yours may do it alone, or if it carries the signature of a root
   key, which the broker checks.** What a device may do alone only takes authority away: it suspends another device.
   Everything else is an event that a root key signed, and the broker checks it exactly as it checks an event that
   another device sent.
2. **Nothing in a request says who asks.** The asker is the device the broker runs on.
3. **A request may arrive twice, and carrying it out again changes nothing.**

So a runtime that was taken over can do through this door what the device's broker could already be made to do by an
attacker on that machine: suspend other devices, which costs you a lift, and hand in events it could also have sent
from elsewhere.

### Events that a root key signs are made in two steps

Only the broker knows what an event has to say beside your wish: what it rests on and what its signer had seen
([ADR-033](ADR-033-frontiers-in-layers.md)), where a removed device's chain is cut, where an heir starts. Only the
holder of a root key can sign. So:

1. **Prepare.** The request names the root key that will sign and the wish. The broker answers with the event's bytes.
   It fills the lists with `KeyLog::WithLists`, the one function that does. Nothing is changed by it.
2. **Sign.** Whoever holds the root key signs the hash of those bytes, taken as a key event.
3. **Submit.** The event comes back with its signature. The broker takes it into its key log, has the store keep it,
   and it spreads by sync.

| Request of the identity's desk | Answer | Who may |
|---|---|---|
| 1 prepare: root key, wish | the event's bytes | anyone: it changes nothing |
| 2 submit: event, signatures | the verdict, and whether the event counts as the log stands | whoever has a root key's signature |
| 3 suspend: device | the suspension's name | a device you sit at |
| 4 devices | every device of yours with its role, standing, chain end and heir; the root keys; whether the identity is contested | anyone |

The wishes are: add a device, lift a suspension, remove a device, name an heir, accept held work, lower the time floor,
replace a root key. The switch to new root keys, with requests 5 and 6, is in
[ADR-078](ADR-078-the-switch-through-the-owners-door.md), and the accepted algorithms are in
[ADR-079](ADR-079-stating-the-accepted-algorithms.md). The recovery key is another package's.

**A device is suspended by the device that is asked, and only one you sit at does it.** The suspension is the only item
of its commit, so it is the last link of the signer's chain when it is durable, and it is in force here from that
moment. Asked again, the broker answers with the suspension of its own that stands.

**An heir is always the device that prepares the event.** Where an heir starts is the last link up to which the heir
holds every item, and only a device itself knows what it holds
([ADR-077](ADR-077-who-decides-after-a-removal.md)). To make another device the heir, prepare the event on that
device.

**An event that the store will not keep ends the broker.** The key log acts on a submitted event at once, as it does
on one from another device. If the commit that would make it durable is refused, the broker would know something its
next start would not, so it ends with the status it has for a lost commit and starts again from the store. The asker
is answered *needs checking*.

### A lifted device makes a new working key and starts again

**A device that learns of a lift of its own suspension, one that does not accept everything, makes a new working
key.** Such a lift counts the device's later work only under a working key whose certificate names the lift
([ADR-033](ADR-033-frontiers-in-layers.md)). The broker draws the new key from the platform's generator, signs its
certificate with the device key, and has the store keep the new keys and the certificate in one commit
(`BrokerCore/KeyRenewal`). The certificate names every such lift of the device and is in force for as long as the one
before it was. The old working key is not kept.

**The broker then ends with status 3, and the launcher starts it again.** A started broker reads its keys once and
everything it holds follows from them: its signer, the proof it shows a peer, the epochs it writes under. Starting
again is the one way that leaves none of that on the old key. Between the lift and the new start the device signs
nothing, as while it was suspended.

The device key is read from the store for this and is held only while it signs. With software keys, a thief who copied
the device key can do the same. That is what a device key in hardware is for, which another package builds.

### While the identity is contested, no root key is asked to sign

**The broker prepares no event while its log shows the identity as contested, except a removal.** Nothing that rests on
root authority counts then (Design/Identity.md, "Root keys"), so an event prepared now would be signed for nothing. A
removal stays in force for what it voids, so that one is prepared and taken. The refusal is *rejected* with detail 210,
*the identity is contested*. An event that was signed elsewhere is still taken when it is handed in, and the answer says
that it does not count. What needs no root key carries on: the person at a device still suspends another.

### Pairing by code

*Design/Identity.md, "Pairing a headless device". The rules are `BrokerCore/Pairing`. The approving device's side is
`BrokerCore/PairingDesk`, the joining machine's is `BrokerCore/Joiner`
([ADR-125](ADR-125-a-broker-without-an-identity.md)), and the session between them is of a kind of its own
([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)). Changed by package P46 after the attack review, whose
findings 9 and 10 are closed here.*

**What you do.** There are two numbers and a code, because each of the two machines has to learn something that only you
can tell it.

1. At a device you sit at, you open a pairing. It shows **a number of eight digits**, and is open for five minutes.
2. At the new machine, you type that device's address and the number.
3. The new machine shows **a code of six digits** on its console. You type it at the device. A code that matches shows
   the device that the keys it was sent are those of the machine in front of you.
4. The device shows the keys by name and **a second number of six digits**. You type that one at the new machine. It
   shows the machine that the device it reached is the one you sat at.
5. A root key signs the event that adds the keys, as it signs any other. The new machine is then handed the key events,
   judges them, and starts again as a device.

A screen reads no console. The new machine answers at any time how its asking stands (`AskJoinState`): nothing asked,
asking, a code shown and the code, the second number was right and it waits for the root key, or ended.

A root key may have signed and the five minutes ended before the machine took the log. Begun again, the code matches
the same keys, and the device says with them which accepted device has exactly these keys already
(`AdmittedKeys.device`). Then nothing is signed a second time, and the second number is all the machine waits for.

The keys may also be those of a device that is suspended or was removed. Then this is no new machine, and the device
says so: `AdmittedKeys.standing` is new, yours, suspended or removed, and `device` names the device for all but new. For
a suspended or a removed device one of the two key groups is enough, and a device this one was only told is suspended
counts as suspended. The identity desk prepares no event that adds such keys again (detail 244, *device is suspended*,
or 76, *device was removed*), and none for signing keys that an accepted device has (detail 245, *device has these
keys*): of two accepted devices with the same keys, removing one would leave the machine in as the other. Signed for
again they would be a second device with the same keys: a suspension would end without the lift that says which of the
device's work counts, and a removal would be undone for whoever holds a copy of the keys. A suspension ends by a lift.
The machine of a removed device comes back with new keys: at a machine that is no device and serves nobody, `AskNewKeys`
makes them, keeps them in place of the old ones and ends the broker, which starts again as another machine. It is
refused while a recovery or an introduction is under way there, and once the second number of a join was right. A join
that has not come that far ends with it. A root key may have signed for the old keys by then, because the device offers
the adding as soon as the code matches. Then a device stays in the list with keys that nobody has. It harms nothing, and
the person should remove it.

The refusal is at the door only: the rules still let an event count that adds such keys, if a root key signs one made
elsewhere, or if two were prepared before either was submitted. And a device that dropped the removed device's adding
event as spent no longer knows its keys.

**Three messages go between the two before there is a code**, and one kind after:

1. The joining machine sends the number and a **commitment**: the hash (kind 24) of the names of its signing keys and
   of its unwrapping keys and of 32 random bytes it keeps to itself.
2. The approving device answers with **the identity it is of**, which is the name of its inception event, and with 32
   random bytes of its own.
3. The joining machine **opens** the commitment: its keys and its random bytes. The approving device checks them against
   the commitment, and ends the pairing where they differ.
4. The joining machine **asks for the key events**. It is answered *not yet* until the code matched and an event that
   counts adds a device with exactly the keys it opened. Then it is handed the events as the device's store holds
   them, 64 at a time. The device reads its store once for the pairing and hands the parts over from that reading. The
   store drops spent events and moves the later ones up, so each part it is asked for begins with the last event of
   the part before; where it does not, the reading begins again (`BrokerCore/StoredKeyEvents`, finding 16).

**The code** is the hash (kind 25) of the commitment, the identity, the name of the approving device's signing keys and
both devices' random bytes, its first eight bytes taken as a number modulo one million. **The second number** is the
hash of the same five parts under a kind of its own (26), so the one says nothing about the other.

**The keys in the code are those the session showed** (finding 13). The approving device puts in its own. The joining
machine puts in the keys of whoever answered it. So somebody who stands between with two sessions of its own, and
passes every message on unchanged, gives the two ends different codes. And the joining machine holds on to those keys:
from the first answer until the asking ends, nobody who shows other keys is its peer, at that address or any other.
Without this, whoever answered the last question handed over the log, and could leave a removal out of it.

**Who may send these messages.** A stranger is a peer of the approving device only while a pairing is open, only when
it dials, and only as a peer of the kind *pairing*, which takes these messages and no other
([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)). The session shows that it holds the signing keys it
is named by.

- **Without the number a stranger is told nothing**, and its connection is ended: not that a pairing is open, and not
  that the number was wrong. The first commitment that comes with the number is the pairing's, and there is no second.
  So a stranger can't take the one attempt, which is what the number is for. It is no secret from whoever stands between
  the two machines, and nothing rests on it being one.
- **Nobody opens a pairing for keys it does not hold.** The keys in the opening have to be those the session is named
  by. So whoever stands between can't pass the joining machine's messages on in a session of its own.
- A pairing ends five minutes after it was opened, or after three wrong codes. Then nothing of it is answered, a code
  that matched admits nothing any more (finding 10), and nobody is a peer of the kind. A code typed before the opening
  has arrived is answered *waiting* and uses no attempt.
- Only a device that is yours, is not suspended and is one you sit at opens a pairing. It is asked again each time
  the pairing is touched: a device that was suspended or removed meanwhile ends its pairing, shows no second number
  and hands no log over (finding 15).

**What the joining machine takes** (finding 9).

- **It begins only when a person asks at it**, and never by itself or again after a restart. A machine that dialled by
  itself would show its keys to whoever answers.
- **It asks for no key events before you have brought it the second number.** Whoever answered it may be anybody. An
  attacker that answers in the device's place names an identity of its own and can hand over a log that truly adds the
  machine's keys to it. But then the five parts differ from those at your device, so the number your device shows is
  not the one the machine expects. And where no code matched, there is no number to bring. Three wrong numbers end it.
- **It takes the log of the identity that the code was of, and no other.** It judges the events itself, from the
  inception event of that name, and takes them only if an event that counts adds a device with its own keys.

**How many guesses an attacker gets: one for each pairing you begin, with one chance in a million.** Whoever stands
between the two has to send the approving device its commitment before it sees that device's random bytes, and can't
open it differently afterwards. It has to send the joining machine random bytes before that machine opens, and the
machine takes them once. So when both codes exist, neither can be changed any more, and the attacker has chosen both
without knowing either. They are alike with a chance of one in a million, however much it computes. Were the code
taken from the keys and from bytes known beforehand, an attacker would try a million keys in a second and find one with
your code. The second number is guarded in the same way and by the same chance.

**Why that is few enough.** A guess costs the attacker a pairing that *you* begin, at the approving device's screen,
and that you see fail. The three wrong codes are for your typing. After ten failed pairings in a row, which nobody
carries on with, the chance is one in a hundred thousand. And an attacker who wins has its key shown to you by name and
put before a root key, which is the step that adds a device.

**Decided by the owner, 2026-12-23: the second number stays.** It is one more thing to type than Design/Identity.md
described, and that document now describes it. The rest of this record is still not reviewed. Without it the joining machine becomes a device of whoever answers it first, with nothing typed anywhere: you would see
the pairing fail at your device while the new machine says it has joined. The alternatives were to accept that, since
the machine holds nothing yet and you can erase it, or to replace both numbers and the code by a password-authenticated
key exchange over one typed number, which needs cryptography that is not built and not reviewed.

**Limits.**

- Never run on two real machines, and never against the real object store: the simulation plays the store. A whole
  installation can't be driven through a pairing until a screen asks the runtime live, because a pairing does not
  outlast the stop that the stand-in below needs.
- The approving device hands over, and the joining machine takes, at most 4,096 key events of 64 MiB together, the
  same at both ends. An identity with a longer log can't be joined by a code yet, and the device says so when you ask
  it to open a pairing (detail 243, *log too long to join*): it reads its store first, and leaves room for the event
  that adds the machine. So no root key signs for a machine that could not take the log.
- A flood of strangers can hold all eight connections of the kind. The one that has held a place longest then makes
  way for a newcomer, and the machine that sent the number makes way for nobody. A stranger that completes handshakes
  faster than the joining machine sends its first message can still delay it; the joining machine tries again for the
  five minutes.
- The address is typed. Nothing finds the device by itself.

### The stand-in until there is a screen

**A development tool leaves requests in the store while the installation is stopped, and the broker carries each out
once when it starts.** The screen sends requests since P37 ([ADR-106](ADR-106-the-screens-process.md)). This way in was
built before it, to test the device lifecycle between two installations, and stays for what a root key signs, since
nothing in the product can sign with one yet.

- The tool writes the broker's kept value 3, the inbox: requests with rising numbers. It replaces the whole inbox.
- The broker carries out each request whose number is above the last one it carried out, in order, and after each
  writes kept value 4, the outbox: that number, and the latest answers that fit in one kept value.
- A crash between a request's effect and the outbox carries the request out again, which rule 3 allows.
- **The broker looks at the inbox only where its device keys lie open in the store**, which is so for fixture keys and
  for nothing else. Since [ADR-144](ADR-144-unlocking-a-device.md) that is: or where the device's own lock is a
  stand-in's. A build that holds a real identity seals its keys and never reads it.
- A root key's signature needs a stop and a start on each side: prepare, stop, the tool signs with the fixture's
  software root key and leaves the submit, start.

The tool's part is `Tools/FixtureCore/OwnerBox.h`. Its root keys are the fixture's, which are not secrets.

### What the attack review changed

An attack review of this package (`/review/p22-findings.md` in the project's files, 2026-12-23) found eleven things.
These are the choices made in answer. None is reviewed by the owner yet.

- **A certificate is taken whoever else holds one for the same working key.** Before, the first device to show a
  certificate for a key barred every other, so a device that was taken over could claim the key a device of yours was
  about to use. Which device signed something is settled by the device a certificate names, and the signature of that
  device's own device key.
- **Each device has room for 64 certificates of its own. The first ones taken stay, and none makes way.** Before,
  4,096 were shared by all, and one device could fill them. A second version kept the 64 issued last; then whoever
  copied a device key could issue 64 later ones, and what the device had signed under an earlier one, a suspension
  among it, was given up at the next start without a root key.
- **What finds no place is set aside, and so is what names a certificate that can no longer come.** A certificate of a
  device whose room is full is answered *spent*, unverified. A suspension that names, as its signer's, a certificate
  that is not held, of a device whose room is full, is answered *spent* too: it is read for this before its signature
  is checked, which is safe because it is only left aside. The store sets what is *spent* aside and does not wait for
  it, so it keeps no round from counting as a sync (ADR-050). `KeyLog::CanCertificateCome` says which it is, for
  whatever else names a signer.
- **Tokens, hosting decisions, approvals and withdrawals follow the same rule.** The credential book reads the signer an
  item names before any signature is checked, and answers *spent* when that certificate can no longer come.
- **A credential whose device or root key the log does not know is set aside too.** A round of sync reads the key
  events first, so such a device is one the log has no use for as it stands: one that a replaced root key had added,
  whose addition every device drops, while a store that took its certificate before goes on offering it. Sync looks
  at every credential of a device again when this log gains an event that can change that, and a start tries them
  again after the events. An approval under a root key that the log does not hold is treated alike.
- **A device whose room for certificates is full ends everything it may end.** A withdrawal it signs under its next
  certificate is set aside, so an approval would go on counting although the device took it back. The rule for a device
  whose room for withdrawals is full ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)) therefore holds for this
  room as well: whatever does not name that device's removal is ended, and nothing new can be given until it is
  removed. Whoever copies a home device's key can so make every task sensitive again and stop hosting on nodes, and
  can release nothing.
- **Devices may differ about a device that issued more than 64 certificates**, since each holds the first 64 it was
  shown. That is a device to remove. An honest device does not come near it: a certificate is in force for weeks. Its
  own next certificate finds no place either, so **such a device, added again, needs new keys.**
- **A certificate's position may name events this device does not hold.** A lift that later became void, and was
  dropped as spent, kept a certificate from ever being taken, and the broker from starting.
- **A device that is suspended again after a lift makes a new suspension.** `FindOwnSuspension` answered *done* with
  the old one, which the lift had reached.
- **A device added again with the keys it had is found by the event that counts:** of several additions that hold the
  same unwrapping key, the lowest name that is yours and not removed.
- **A suspension that is taken again is not dropped.** Its name leaves the list of what the store is to drop.
- **A suspension that waits at the start is given up.** A suspension rests on the certificate of the device that signed
  it. Where the store kept the suspension and not the certificate, the log did not hold and the broker did not start.
  The store is told to drop it. Whoever still holds it offers it again.
- **A root key's cut decides between two branches of a chain.** A broker keeps the first branch it heard. When a
  removal in force, an acceptance of held work or a lift that accepts up to a link names a link of the other branch,
  at or above the fork, and that branch is signed that far, the first branch is given up from the fork on. A suspension
  never does this: any device of yours can sign one. **The store still holds the first branch**, so the links
  themselves reach this broker only when a store offers them; that is the object store's part and not built.
- **The time floor can be lowered more than once.** The last word is the lowering that counts and that no other
  lowering had seen, and of several such the one that states the latest time. It is carried out once, whichever way it
  moves the time, so a lowering signed while the clock was still wrong is put right by the next. What is kept beside
  the floor is the time it states, not the event's name
  ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md)).

Limits that the review states and that stay:

- **A device that was taken over keeps its own rounds from counting**, by offering what waits for ever. A view is
  fresh by a round with any other device. That alone would not be enough: it can also show one of your devices a
  certificate and another one 64 others, and give the first a token under the one. The first takes it and hands it on in
  good faith, and the second could never check it. So the credential book sets such an item aside as the log does a
  suspension (below), and no round between the two honest devices waits for it.
- **Whoever holds a root key signs what *prepare* gave.** A screen or runtime that was taken over can show one wish and
  hand over another event, or an heir's start that is too low. Whatever signs has to show the event as it reads it from
  the bytes. This is a requirement on the security key's package (P36) and the screen's (P37).
- **A store put back to a state before a removal** accepts the removed device's ordinary calls until it has synced with
  a device that knows better. Only the calls that ask for a fresh view are refused meanwhile.
- **More than 256 lifts of one device** do not fit in a certificate's position, and the device would renew its key at
  every start. It takes that many root signatures.
- **Tokens and hosting decisions** no longer share one room: each device has its own
  ([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)).
- ***Devices known* does not say that a device's chain forked**, which Identity.md says is shown.
- **Pairing:** the two findings on it are closed with package P46.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, through the stand-in test framework; MSVC
has not built it when this is written.

- `BrokerCoreTests`, `OwnerDoorTests`: nine tests. A device you sit at suspends another, once, and that holds over a
  power cut; a node suspends none; a prepared removal is signed by a root key and taken, and spreads no further if a
  stranger or nobody signed it; a store that refuses the event ends the broker; the inbox is carried out once.
- `EncodingTests`: every record has samples from the second writer, `Build/EncodingSamples.py`, and is in
  `EncodingFuzz`'s table (six readers, 31 to 36).
- `FixtureCoreTests`: the tool leaves requests and numbers them on, and signs with a fixture's root key.

## What this forecloses

- **The screen can't be given more authority later without a key.** Anything that should need a person, such as
  removing a device, needs a root key's signature on the event, and a security key's touch where ADR-041 asks for one
  (P36). A confirmation dialog adds nothing here.
- **Suspending needs no key, so an attacker on a machine you sit at can suspend your other devices.** That is the
  design's choice ([Identity.md](../Identity.md#device-lifecycle)): a suspension is cheap to undo and has to be quick to
  make. The limit of 64 suspensions in force for each device (ADR-033) bounds the flood.
- **Naming a device other than the asked one as heir is not offered.**
- **The inbox is a second way in for as long as keys are fixture keys.** It goes when the first sealing other than
  *open* arrives, or earlier when the screen can also have a root key sign.
- **Requests are not queued durably.** A request the broker had not finished when the power went is asked again by
  whoever asked it.
