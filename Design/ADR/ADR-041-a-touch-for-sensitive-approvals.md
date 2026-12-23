# ADR-041 — A touch for sensitive approvals

**Status:** that a sensitive approval needs a security key, and every other one a click, is the
owner's decision, 2026-12-23. What is marked *(proposed)* was chosen while recording it, and is for
the owner to confirm: the list, that a touch is enough without the PIN, and that there is no way
around a missing key.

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
| **Marking a task not sensitive** | It releases everything the task ever held, and can't be undone once something has left | *(proposed)* |
| **Letting a node host an active object of a sensitive task** | The node is handed keys, and can't be made to forget them | *(proposed)* |
| **An approval that lets an agent spend money**, once for the approval and not for each payment under it | Money does not come back | *(proposed)* |
| **Publishing or countersigning an app** | Its code then runs on your devices | *(proposed)* |

**Everything else takes a click** *(proposed)*. That includes letting an agent send what is not
sensitive, book without paying, or message somebody. These can do harm too. They are left out because
they are frequent, and someone who touches a key many times a day stops reading what for.

**What only takes authority away never needs the key** *(proposed)*: suspending a device, withdrawing
an approval, marking a task sensitive, taking a machine out of a hosting set, switching off a revoker.
These are what you do when something was stolen, and the key may be in the same bag. The price is the
one [Identity.md](../Identity.md#held-for-review) already states: a thief can do them too.

**Renewing takes nothing new** *(proposed)*. A hosting decision that is renewed unchanged rests on the
approval it was first given. A wider one is a new approval.

### What the touch signs

- **The key signs the hash of the exact approval**, as it does for a root-key event, and the approval
  is recorded with that signature. The device that acts on it checks the signature, so a click with
  nothing behind it is refused there and not only on the screen.
- **It is one of your two root keys, touched, without its PIN** *(proposed)*. The keys are in your log
  already, so there is no new kind of key and no new event, and replacing a lost key ends its approvals
  too. A security key's signature says whether the PIN was given. **A key event signed without it
  counts for nothing**, so a touch can approve and can never change which devices are yours.
- **This is an exception to "every use of a root key needs its PIN"**, and that rule stands as it is
  until the owner confirms it.
- The approval is signed by a device of yours as well. A found key is therefore no use without one of
  your unlocked devices.

Three alternatives. **The PIN every time** is safer against someone who has both your unlocked device
and your key. It also has you type the PIN far more often, each time through the process this decision
distrusts. **A key of its own for approvals** keeps the root keys in the drawer, at the price of a third
thing to buy and lose and a new event in the log. **A second credential on the same security key** needs
the event too, and gains little over checking whether the PIN was given.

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
  hosting decision for a sensitive task, whose record in
  [ADR-043](ADR-043-the-canonical-encodings.md) has no such place today.
- **Publishing an app** keeps its present check, a home device you sit at (ADR-096), and gains the key
  with P36.
- No build that accepts software root keys takes a real identity.

A device that is removed in the second stage is therefore removed with a software key. That shows the
rules at work, and nothing about a touch.

## What this forecloses

An approval of the kinds above can't be given from a device that no security key can be used with.
Whether a phone can is part of the security-key profile.
