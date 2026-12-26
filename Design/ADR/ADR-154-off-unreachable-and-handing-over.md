# ADR-154 — A device that is off, one that can't be reached, and handing work over

**Status:** proposed, 2026-12-26. A design only: nothing of it is built. Not yet reviewed by the owner, and its second
half changes a decision that is the owner's (D26). Packages P66 and P67.

**Reviewed for security once, 2026-12-26, and changed for it.** The goodbye (P66) may be built. **The handover (P67)
did not pass and may not be built.** What it still needs is under "What the handover still needs", and it waits for
the fix to the rules as well.

## Context

The owner, 2026-12-26: *"when my PC is switching off, the 'network' should know that and refer tasks to my phone when
that is switched on."*

What the design has today:

- **Work is not tied to a machine.** No state lives only in an instance. When a task's work can't be reached, the
  device you are on starts its own, and the task's objects are there already
  ([Execution.md](../Execution.md#instances)). So opening a task on the phone while the PC is off works by design.
- **A device that is away costs next to nothing**, and the others stop asking for it after a few tries
  ([ADR-140](ADR-140-where-your-devices-are.md)). But they can't tell why it is away.
- **What one device decides stays with that device**: a task's sensitivity, what may leave, its effects journal, and
  every object decided by one device. **It changes hands only when a root key removes the device**
  ([Objects.md](../Objects.md#the-deciding-device-is-fixed)): *"This is not failover."* So while the PC is off, the
  phone can edit a task, and can't send its mail: that ends *not committed*.

**So two things are missing.** The others can't know that a device went off. And nothing that a device decides can
follow you to another device, short of removing the first.

## Decision

### Only the device itself can say that it is off

**Off is something a device says. Unreachable is everything else, and nobody ever concludes off from silence.** A PC
that crashed, lost its network or stands behind a router that forgot it looks the same from outside as one that was
switched off, and it may still be working.

- **A goodbye.** A device that is stopped, shut down or put to sleep in the ordinary way tells each device it has a
  session with, and leaves its place ([ADR-152](ADR-152-finding-a-device-without-an-address.md)). The goodbye says
  why (stopped, shut down, asleep) and, for each of its chains, **where that chain ends**.
- **It is signed by the working key of the device it is about**, and names the certificate of that key and a count,
  so that last week's goodbye can't be said again. That is one signature, and it has to fit in the time below.
- **It is a hint, as an address is.** It is replicated nowhere, gives no right and takes none. A device that said
  goodbye and is there again a second later is simply there. Devices pass a goodbye on, one step, as they do with
  addresses, and whoever is passed one checks the signature. Without it a device that was taken over could say of
  any device of yours that it was shut down and that all its work is here, and that is the sentence a person reads
  before removing a device and naming an heir.
- **A removal's cut is never taken from a goodbye.** A device that lies in its own goodbye can only make you trust it
  too much.
- **What the others do with it.** They stop trying at once, where they would have tried for some minutes. Placement
  leaves the device out without waiting for a call to fail. And the screen tells the two apart:
  *PC: shut down at 19:02, everything it wrote is here*, or *PC: not reached since 19:02. It may still be working,
  and may hold work that is not here yet.* **"Everything it wrote is here" is this device's own finding**: it holds
  each chain up to the end that the goodbye states. Where it does not, the screen says how much is missing.
- **A locked device says so too** (P61 tells placement already). Locked is neither off nor unreachable: it stores what
  it is sent and runs nothing (D20).
- **What a stolen device can do with it:** say goodbye and stay. The others then try it less, which harms nobody. It
  can't say another device's goodbye, which is taken only from a session that proves the device it is about.

**The platform gives little time.** Windows gives a program some seconds at a shutdown and about two when a laptop's
lid is closed. So a goodbye is one small message, and nothing that has to finish first. A device syncs as it goes, and
the goodbye only says how far that got. None of these times was measured.

### What happens to work when a device goes

| What | The device said goodbye | The device is unreachable |
|---|---|---|
| **Work on a task** (an app's instances) | The device you are on starts its own, at once | The same, after the tries of ADR-140. As today |
| **An active object** it hosted | Another machine of its hosting set serves it, at once | The same, after a call ended *unreachable*. As today |
| **What it wrote and did not sync** | The screen says that there is none, or how much | Unknown, and the screen says so |
| **What it decides** | Handed over before it goes, where that fitted (below) | **Stays. Nothing moves by itself** |

### Handing over what a device decides

**Proposed, and the owner's to decide (D26), because it changes "the deciding device is fixed". Not cleared by the
security review: read it with "What the handover still needs".**

**A deciding device may hand the role to another device of yours, by a statement that it puts into the order itself.**
The reason the role is fixed is that two devices must never both put writes in order. A device that is only cut off
could go on deciding while another began. That can't happen when the device that decides says, as the last thing it
decides, who decides from there on:

1. **The receiver is there and holds the order** up to the giver's last entry, and signs a statement that it does and
   that it takes the role. **That statement is part of the handover entry.** Without it nothing is handed over, so
   a giver that was taken over can't hand what it decides to a device that never agreed and holds nothing.
2. **The giver writes the handover as its own next entry:** *from here, that device decides*. From that write on it
   decides nothing for that object, also after a restart, and also when the entry reached nobody.
3. **The receiver begins when it holds the order up to and including the handover**, and not before. The entry is
   signed, so any device may carry it.
4. **Nothing is ever taken back.** The role returns only by a handover from the device that holds it.

- **If the giver goes down between 2 and 3**, the object is frozen until the entry reaches the receiver. That is no
  worse than today, where it is frozen whenever its deciding device is off.
- **It is judged from the log and the object's own order** and from no clock (AGENTS.md R25). Two devices that hold
  the same entries agree on who decides.
- **A removal still wins.** A root key that removes the device that holds the role names an heir, as now. A handover
  that the removed device signed above its cut is held for review like anything else it decided there.
- **A receiver that is removed** passes the role to its heir, also for what was handed to it above its cut. **A
  receiver that is suspended** leaves the object frozen until the lift or a removal.
- **What was under way.** An effect that the giver began to send, and whose outcome it had not written, can't be
  written by it any more. The receiver finds a beginning without an end, reads it as *needs checking*, and never
  sends it. An intent that the giver had taken and not answered is answered as the heir of a removal answers it
  ([Objects.md](../Objects.md#the-deciding-device-is-fixed), step 3). Where time allows, a giver hands over between
  effects.
- **A store that was put back to an earlier state** forgets that it handed over. See below: this is what stops the
  handover as it stands.

**When a device hands over.**

- **When you say so:** *Hand this PC's tasks to …*, on the page of your devices. This is the sure way, and it is
  offered when you shut the device down from within NeuronCore.
- **By itself at an orderly shutdown**, as far as the time allows, to the device you named for it. At a closed lid
  it will often not fit. Then the goodbye says so, and the screen of the other device does.
- **Never because a device went quiet.**

**To whom.** Only to a home device that is there, is unlocked and is not suspended. Only *suspended* can be judged
from the log. The rest is the receiver's signed word in step 1. A locked device decides nothing (D20), so a phone in
a pocket takes nothing over until you unlock it. The page proposes the device you are
most likely to use next, and you choose.

**It does not come back by itself.** The role stays where it is until that device goes or you move it. Otherwise two
devices would pass it to and fro every evening and morning.

### After a crash

**Nothing changes hands.** What that device decides waits for it, and says *not committed* meanwhile. An effect it may
already have sent is *needs checking*, and is never sent again by itself ([Failure.md](../Failure.md)). You then have:

- **Wait** for the device.
- **Remove it with a root key** and name an heir, as today. It is final: the machine comes back only as a new device.
- **Later, and not designed here: take the role with a root key and keep the device.** It would be the cut and the
  heir of a removal without the removal. It is a change to the rules of authority, which are being repaired
  (ADR-149, and the fix that ADR-151 is kept for), so it waits for them.

## What the handover still needs

The security review of 2026-12-26 did not clear it. Before P67 is built, a new version of this record answers these,
and is reviewed again:

- **A store that is put back.** Today a deciding device whose store was put back decides a place twice in its own
  chain: one device, two entries, held until a cut names one. With a handover the second branch is a live and honest
  device. The PC hands over to the phone, the PC is put back from last week's backup, and both decide and both send
  effects. With a handover every evening and coming back from a backup as an ordinary thing, that is not rare. The
  directions the review names: **a device that starts decides nothing for an object until another device of yours
  has told it, in a session, that it knows of no handover of it**, so a device that is alone stays frozen; or
  handovers are counted in something that a store put back can't forget. And an effect names the handover it was
  decided under, so that two effects of one intent under two holders are read as *needs checking*, and never as two
  to send.
- **Who decides when two entries stand at one place** must not depend on the order in which devices heard of them.
  That belongs to the fix the rules are waiting for, and the handover is built on the rules as they are after it.
- **The harness has to show more** than that no two devices decide the same position: that all devices which hold the
  same entries name the same deciding device.
- **How long the history of the role is kept.** An entry under an earlier holder can arrive late, and a device has to
  know who held the role then. With a handover every evening that is a long list, and dropping old versions (P49)
  has to know of it.

## Limits

- **A phone is a poor place for work that runs while you are away.** Its platform stops programs in the background,
  and a locked device runs nothing. *Refer tasks to my phone* therefore means: the work is there when you pick the
  phone up, and what needs your yes can be sent from it. Work that goes on unattended wants a machine that stays on.
- **The handover needs the receiver to be on at that moment.** A PC that is shut down while the phone is off hands
  nothing over.
- An object with several hosts, or a deciding device that moves by a vote of the others, stays deferred with quorum
  consensus.
- Whether one statement can hand over everything a device decides, in place of one for each object, is to be settled
  by the package. Two seconds are not enough for many.

## Alternatives

- **A lease:** the role lapses when its holder was silent for a stated time, and another takes it. It needs clocks
  that agree, and NeuronCore's clock is the platform's and can be set by anybody there. Where it fails, two devices
  decide, and a payment is sent twice.
- **Let the others vote** that a device is gone. That is quorum consensus, which the first design leaves out, and with
  two devices there is nothing to vote with.
- **Conclude off from a missing heartbeat.** It is the lease without saying so.
- **Leave it as it is.** Then the work follows you and the effects don't, which is what the owner asked to change.

## How it is to be tested

The rule goes into the harness that runs every ordering ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md)):
with handovers, removals, restarts and a store put back, no two devices ever both decide the same position. Between
whole simulated installations: a goodbye, a shutdown that is cut off at every step, and a device that says goodbye and
stays.
