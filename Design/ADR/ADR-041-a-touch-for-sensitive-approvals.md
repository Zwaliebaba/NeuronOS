# ADR-041 — A touch for sensitive approvals

**Status:** that a sensitive approval needs a security key, and every other one a click, is the
owner's decision, 2026-12-23. So are the list of which approvals are sensitive, that a touch is enough
without the PIN, and that removing a key ends the approvals it gave. What is marked *(proposed)* was
chosen while recording it, and is for the owner to confirm: that renewing takes no touch until an
approval's end date or its withdrawal, that there is no way around a missing key, and that having one
key left is shown.

## Context

One confined process owns the window, the keys and the pointer, and no app's process does. If it is
taken over, it can press any button in your place. A security key asks for a physical touch, which no
software can give. The owner was asked whether approving something sensitive must take more than a
click, and chose *security key when sensitive*. The question named one example, removing a device.

That example already needed one. Every event that changes which devices are yours, or gives authority
back, is signed by a root key, and a root key is a security key used with its PIN
([Identity.md](../Identity.md#device-lifecycle)). So the decision changes nothing there. What it adds
is for approvals that a device of yours signs by itself today.

## Decision

### What needs the key

| | Why | |
|---|---|---|
| **Every root-key event**: adding, removing or replacing, naming an heir, lifting a suspension, accepting held work, lowering the time floor, the accepted algorithms, rotating the recovery key, the switch, recovery | It already does, with the PIN | As it was |
| **Marking a task not sensitive** | It releases everything the task ever held, and can't be undone once something has left | Owner |
| **Letting a node host an active object of a sensitive task** | The node is handed keys, and can't be made to forget them | Owner |
| **An approval that lets an agent spend money**, once for the approval and not for each payment under it | Money does not come back | Owner |
| **Publishing or countersigning an app** | Its code then runs on your devices | Owner |

**Everything else takes a click** *(owner)*. That includes letting an agent send what is not
sensitive, book without paying, or message somebody. These can do harm too. They are left out because
they are frequent, and someone who touches a key many times a day stops reading what for.

**What only takes authority away never needs the key** *(follows)*: suspending a device, withdrawing
an approval, marking a task sensitive, taking a machine out of a hosting set, switching off a revoker.
These are what you do when something was stolen, and the key may be in the same bag. The price is the
one [Identity.md](../Identity.md#held-for-review) already states: a thief can do them too.

**Renewing takes no touch while the approval lasts** *(proposed)*. A renewed hosting decision names the
approval it rests on, and the object, the host and the task must be the same. Anything else is a new
approval. That alone would let a deciding device that was taken over renew for ever, and put back a
machine you had taken out by naming the old approval. So an approval to host ends in two ways:

- **On its end date**, which the key signs with the rest. P27 sets how long that is. Longer means fewer
  touches, and longer use of an approval you no longer want.
- **When you withdraw it.** Taking a machine out of a hosting set ends the approval, and hosting
  there again takes a new touch. A device that has not heard of the withdrawal still takes the old
  approval, which is why the end date is needed as well.

### What the touch signs

- **The key signs the hash of the exact approval**, as it does for a root-key event, and the approval
  is recorded with that signature. The device that acts on it checks the signature, so a click with
  nothing behind it is refused there and not only on the screen.
- **It is one of your two root keys, touched, without its PIN** *(owner)*. The keys are in your log
  already, so there is no new kind of key and no new event. A security key's signature says whether the PIN was given. **A key event signed without it
  counts for nothing**, so a touch can approve and can never change which devices are yours.
- **An approval's hash has a kind of its own**, apart from the one for key events. A touch given for an
  approval then can't be passed off as a key event, even if the check on the PIN has a fault.
- **This is the one exception to "every use of a root key needs its PIN"**
  ([Identity.md](../Identity.md#principals)).
- The approval is signed by a device of yours as well. A found key is therefore no use without one of
  your unlocked devices.

Three alternatives. **The PIN every time** is safer against someone who has both your unlocked device
and your key. It also has you type the PIN far more often, each time through the process this decision
distrusts. **A key of its own for approvals** keeps the root keys in the drawer, at the price of a third
thing to buy and lose and a new event in the log. **A second credential on the same security key** needs
the event too, and gains little over checking whether the PIN was given.

### Replacing a key ends the approvals it gave

*(owner)* Once a root key is removed, nothing it approved counts any more. An app it approved does
not start, hosting it approved is not renewed, spending it approved stops, and a task it marked not
sensitive is sensitive again, until the other key or the new one approves it. What has already left or
been paid does not come back. The
request to replace a key lists what will stop, before you sign, and what is waiting afterwards
([ADR-107](ADR-107-how-neuroncore-asks-you.md), "Replacing a root key"). An app is not on that list, since no
app is approved by a root key yet. If the
key is broken or in your hand, approve those again with the other key first and nothing stops but
the money, for which the next order asks you ([ADR-107](ADR-107-how-neuroncore-asks-you.md)). If it
may have been stolen, remove it first.

The alternative is to let approvals from before the removal stand. The approval would then have to say
where in the log it was given, and somebody with the stolen key and one of your devices could name an
old place. An app that stops until you touch a key is the smaller harm.

### Without a key

- **There is no fallback to a click** *(proposed)*. Whoever had taken over the screen would choose it.
  The approval waits, nothing is sent, and it is shown as waiting for a security key.
- **One key is lost.** The other approves, removes the lost one and adds a replacement. If the other is
  at home and you are not, sensitive approvals wait until you are back. Suspending and withdrawing go
  on working.
- **Both are lost, or the only one you had left.** Your devices go on with what they hold and with
  everything that takes a click. No sensitive approval and no root-key event is possible again: no
  device can be added or removed, and the fallback key can't help, because it switches only together
  with a security key. The recovery key can't be unlocked either, so if the devices go too, so does the
  data. The way out is a new identity, with the content moved to it while a device still works, and
  nothing is designed for that. All of this but the sensitive approvals was so before this decision.
- **So having one key left is a state that is shown until it is mended** *(proposed)*, on every device
  with a screen. NeuronCore knows of a loss only when you say so.

### What it does not defend against

**A screen that has been taken over can still show you one thing and have you approve another.** A
security key has no display. The touch proves that you were there and wanted something, not that you
saw what it was. The touch stops approvals while nobody is at the key, and limits the rest to one for
each touch.

A PIN that is typed into such a screen is known to it. With the key plugged in and one touch, it could
then have a root-key event signed that you did not see. Where the PIN is typed is therefore for the
security-key profile to settle, and the best place is not NeuronCore's own window.

## Until hardware keys are built

P36 brings the security key, and P22 and P28 come before it. Until then:

- **P22** has its root-key events signed by software root keys, which say that they are. They are
  fixture keys and protect nothing. The broker takes an event that is already signed and never holds a
  root key. No click stands in for a root key.
- **P28** puts the place for the key's signature into the approval's record from the start, and refuses
  a sensitive approval without one. In tests a software key signs, so that the format does not change
  when P36 arrives.
- **P27** does the same for the two that are not in the journal: marking a task not sensitive, and a
  hosting decision for a sensitive task. The record of signatures beside a hosting decision
  ([ADR-043](ADR-043-the-canonical-encodings.md)) has room for a second key's, but the broker refuses
  more than one. What the decision itself lacked was the name of the approval it rests on. P27 added that name and
  the end date, has the broker take the root key's signature, and has the approval handed over with each renewal.
  This changes a stored format, so it comes before real data.
- **Publishing an app** keeps its present check, a home device you sit at (ADR-096), and gains the key
  with P36. The key's signature can't go beside the version's change, because the store keeps only the
  latest signatures of a chain, and not in the publisher's place, because those keys are not checked
  against your log. The publication gets an optional approval of its own. It covers the app, the
  versions this one follows and the manifest's hash: without the first two, an old approved version could
  be published again without a touch. The runtime asks the broker whether it holds. A newest version
  without approval stops the app until one with approval is published, and apps published before P36
  are published again with a touch.
- **P36's algorithm number and signature format are fixed before the first real identity**, because
  the first key event records the number with the root key. The check of a signature also has to say
  whether the PIN was given, which changes nothing that is stored.
- No build that accepts software root keys takes a real identity.

A device that is removed in the second stage is therefore removed with a software key. That shows the
rules at work, and nothing about a touch.

The formats in this section were proposed from reading the code. P27's part is built as
[ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md) says, with a software key in tests. A touch without
the PIN is enough there, and an approval ends with its key. Each is one function in `BrokerCore/ApprovalRules.h`.
What a security key signs, and the check of it, are built as [ADR-104](ADR-104-what-a-security-key-signs.md) says,
and no real key has signed yet. The rest has not been built or tested.

## What this forecloses

An approval of the kinds above can't be given from a device that no security key can be used with.
Whether a phone can is part of the security-key profile.
