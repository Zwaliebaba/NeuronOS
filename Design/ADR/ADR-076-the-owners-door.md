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

**The screen hands a request to the runtime, and the runtime carries it to the broker unread.** It is call 10 of the
runtime to the broker, `OwnerAsks`, whose answer `OwnerAnswered` carries the broker's answer back the same way
([ADR-111](ADR-111-the-calls-between-the-services.md)). The call's own outcome says only that it was carried.

| Record (`Encoding/OwnerRequest.h`) | Fields |
|---|---|
| `OwnerRequest` | version; desk (1 identity, 2 tasks); body, 1 byte to 4 MiB, the desk's own record |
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
replace a root key. The switch, the accepted algorithms and the recovery key are other packages'.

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

*Design/Identity.md, "Pairing a headless device". The rules are built and tested (`BrokerCore/Pairing`). Nothing carries
their messages yet: see below.*

A headless device that asks to join shows six digits on its console, and you type them at the device that approves.
Three messages go between the two first:

1. The joining device sends a **commitment**: the hash (kind 24) of the names of its signing keys and of its unwrapping
   keys and of 32 random bytes it keeps to itself.
2. The approving device answers with 32 random bytes of its own.
3. The joining device **opens** the commitment: its keys and its random bytes. The approving device checks them against
   the commitment, and ends the pairing where they differ.

**The code** is the hash (kind 25) of the commitment and of both devices' random bytes, its first eight bytes taken as a
number modulo one million. So it is of these keys and of this pairing and of no other.

- The joining device takes one answer and no second, and shows no code before it has one.
- The approving device takes one opening. A pairing ends five minutes after it answered, or after three wrong codes.
- A code that matches admits nothing by itself. The screen shows the name of the keys, they go into an event that adds
  a device, and a root key signs that event as it signs any other.

**How many guesses an attacker gets: one for each pairing you begin, with one chance in a million.** Whoever stands
between the two devices wants the approving device to take its keys for those of the machine in front of you. It has
to send the approving device its commitment before it sees that device's random bytes, and it can't open the
commitment differently afterwards. It has to send the joining device random bytes before that device opens, and the
joining device takes them once. So when both codes exist, neither can be changed any more, and the attacker has chosen
both without knowing either. They are alike with a chance of one in a million, however much it computes. Were the code
taken from the keys and from bytes that are known beforehand, an attacker would try a million keys in a second and
find one with your code.

**Why that is few enough.** A guess costs the attacker a pairing that *you* begin, at the approving device's screen,
and that you see fail. The three wrong codes are for your typing: the codes are fixed, so typing again gives the
attacker nothing. After ten failed pairings in a row, which nobody carries on with, the chance is one in a hundred
thousand. And an attacker who wins has its key shown to you by name and put before a root key, which is the step that
adds a device. It has no session and no authority before that signature.

**What is not built: what carries the three messages.** A session between machines needs proof that each end is a device
of yours ([ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)), and a joining device is not one yet. Its broker also
does not start without an identity. Both belong to other packages: a way for a stranger to reach the broker during a
pairing the person began, bounded like the handshakes of strangers, and a broker that starts in order to join. Until
then a device is added as the fixture tool does it, with keys that are known beforehand.

### The stand-in until there is a screen

**A development tool leaves requests in the store while the installation is stopped, and the broker carries each out
once when it starts.** The screen that will send these requests is a later package (P37), and the device lifecycle has
to be tested between two installations before that.

- The tool writes the broker's kept value 3, the inbox: requests with rising numbers. It replaces the whole inbox.
- The broker carries out each request whose number is above the last one it carried out, in order, and after each
  writes kept value 4, the outbox: that number, and the latest answers that fit in one kept value.
- A crash between a request's effect and the outbox carries the request out again, which rule 3 allows.
- **The broker looks at the inbox only where its device keys lie open in the store**, which is so for fixture keys and
  for nothing else. A build that holds a real identity seals its keys and never reads it.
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
- **Tokens and hosting decisions still share one room** (`CREDENTIALS_HELD_MAX`), as certificates did.
- ***Devices known* does not say that a device's chain forked**, which Identity.md says is shown.
- **Pairing:** the two findings on it are with the package that carries its messages (P46).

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
  *open* arrives, or earlier when the screen can send requests.
- **Requests are not queued durably.** A request the broker had not finished when the power went is asked again by
  whoever asked it.
