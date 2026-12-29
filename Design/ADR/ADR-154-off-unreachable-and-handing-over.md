# ADR-154 — A device that is off, one that can't be reached, and handing work over

**Status:** proposed, 2026-12-26. Second version of the handover, 2026-12-29. A design only: nothing of it is built.
Packages P66 and P67.

**The goodbye (P66)** was reviewed for security on 2026-12-26 and may be built. **The handover (P67)** did not pass
that review. The owner decided on 2026-12-29 that what a device decides may change hands without a removal, once the
design passes review (D26). The handover below is a second version that answers the review. **Its design passed a
second security review on 2026-12-29**, a review by reading. That allows the trial of the count on the owner's
machines, and the rule in the harness. The handover in the product waits for the trial's answer, and each part of
its code is reviewed before it merges.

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
| **What it decides** | Handed over before it goes, where that fitted and the device can hand over (below) | **Stays. Nothing moves by itself** |

### Handing over what a device decides

**Second version, 2026-12-29.** The owner decided D26 on 2026-12-29: *yes, once the design passes review*. The first
version did not pass its security review. This one answers what that review found, and passed a second review on
2026-12-29. What changed is under [What the second version changes](#what-the-second-version-changes).

**A deciding device may hand the role to another device of yours, by a statement that it signs itself.** The reason
the role is fixed is that two devices must never both put writes in order. A device that is only cut off could go on
deciding while another began. That can't happen when the device that decides says, as the last thing it decides, who
decides from there on.

**The handover is one item on the giver's signing chain.** Every place in an object's order is an item on the chain
of the device that decides it ([Objects.md](../Objects.md#consistency)). So one item at link *L* can say *from here,
that device decides*, either for the objects it lists or for everything the giver decides, and for each of them it
stands behind the giver's last entry below *L*. One statement is enough for a shutdown, however many objects there
are.

**Each offer has a number of its own, and the number is the count's.** The count is kept outside the store (below).
The giver raises it before it offers, and the value it then reads is the number. So no two offers of a device ever
carry one number, also across a store that was put back, and at most one taking of a number can exist. An offer that
comes to nothing leaves its number unused for good.

**A handover's bytes follow wholly from its taking and the link it follows.** Nothing fresh is in it, and it is named
by its content without the signature. A handover that is written a second time is then the same item, and no fork.

1. **The giver takes a number.** It raises the count, and its store notes the number.
2. **The giver offers:** the receiver, the number, the link the handover will follow, and what is handed over.
3. **The receiver takes.** It holds the giver's chain, with every item, up to that link. It is there, unlocked and
   not suspended. It signs a *taking*, an item on its own chain that names the giver, the number, the link and what
   is handed over. Without a taking nothing is handed over, so a giver that was taken over can't hand what it
   decides to a device that never agreed and holds nothing.
4. **The giver writes the handover**, with the taking inside it, to its store, and sends it. From that write on it
   decides nothing for those objects, also after a restart, and also when the item reached nobody. A handover that
   exists is never above the count, so it does not matter by which way it leaves the store, by sync or into a
   backup.
5. **The receiver begins when it holds the handover** and the giver's chain up to it, and not before. The item is
   signed, so any device may carry it.
6. **Nothing is ever taken back.** The role returns only by a handover from the device that holds it.

**If the giver goes down between 4 and 5**, the objects are frozen until the item reaches the receiver. That is no
worse than today, where they are frozen whenever their deciding device is off. If it goes down before 4, nothing was
handed over, the number is used up, and it goes on deciding.

### Who decides, read from the chains alone

**The rule looks at the key-event log and at the chains as far as a device holds them, and at nothing else**: no
clock (AGENTS.md R25), and not the order in which anything arrived. For one object:

- **The line begins** with the device that the object named when it was made.
- **A removal that counts** moves the role to the heir it names, from the heir's start, as today.
- **A handover that stands** moves the role to its receiver. A handover stands when all of this holds:
  - it is on the chain of the device that holds the role for that object at that link;
  - that chain is held without a gap up to it, and **has no fork at or below it**, unless a cut has named the
    branch it is on;
  - it carries the receiver's taking, which names this giver, this number and the link the handover follows, and the
    receiver's chain has no fork at or below the taking;
  - it is not above a cut of the giver, and not above the start of the giver's heir.
- **Where a fork stops a handover from standing, nobody decides the object**, the giver included, until a cut names
  one branch. That is the existing rule that a fork holds nothing by itself
  ([Identity.md](../Identity.md#device-lifecycle)), applied to the role. The screen says *held: this device's
  record has two versions*, on every device that holds both.
- **What the receiver had decided under that handover is held** on every device that holds both branches, however
  long ago it was decided. If the cut names the branch with the handover, it is in order again. If the cut names
  the other, all of it stays held for review. That is a fourth case in which a *done* is taken back, beside the
  three in [Objects.md](../Objects.md#the-deciding-device-is-fixed).
- **What the giver signs for the object above its handover is refused**, as from any device that does not decide.
  What the receiver signs for it below its taking is refused too.
- **Where a chain that the answer needs is not held**, the device does not know who decides. It accepts no decision
  for the object and makes none.

So **two devices that hold the same log and the same chains name the same deciding device, or both name nobody.** A
device that holds less may still name the giver. That is true of every rule that is read from what a device holds,
and it harms nobody: a giver that keeps the rules decides nothing after step 3, and a giver that does not has made a
fork, which freezes the object wherever both branches are held.

### A store that is put back

A store can be put back to an earlier state: by the platform's backup, by a snapshot of a virtual machine, by an
image of the disk. Today such a device decides a place a second time in its own chain. That is one device and two
entries, held until a cut names one ([Objects.md](../Objects.md#the-deciding-device-is-fixed)). With a handover it
would be worse: the store forgets that it handed over, the PC decides again, the phone decides too, and both are
live and honest devices that send effects.

**No rule between devices can prevent that.** A device that was put back and meets nobody behaves exactly as it did
before the handover. Asking another device at each start does not help either: the handover may have reached the
receiver alone, the device that was put back no longer knows who that was, and it may not even know of a device
that was added since. Waiting for every other device at each start would be sound, and would mean that a laptop
which is restarted on a train decides nothing until it is home. So the giver has to remember the handover in a
place that putting the store back does not reach.

- **The count.** A port may offer *a count that only rises and that putting the store back does not put back*. The
  giver raises it once for each offer, in step 1, and not for each write. What it takes to raise it is kept where an
  unlocked device's secrets are, so that being on the machine is not enough.
- **A device is one that keeps a count from the day it is added, or never.** The event that adds the device says so,
  and so does its store from its first day. A handover from a device that was not added so does not stand. A device
  that was added without it becomes one only by being added anew. This is what makes a disk image on another
  machine harmless, whatever state it is from: every store of this device says that it keeps a count, that machine
  has none, and the start stops. Were the mark something the device learned later, an image from before that day
  would start on another machine as the PC, and decide while the phone holds the PC's later handover.
- **It does not depend on where the keys are.** The key that signs a chain's items is a working key, and today the
  store keeps it ([ADR-076](ADR-076-the-owners-door.md)). Were every such key in the hardware, an image elsewhere
  could sign nothing and the mark would not be needed. That costs a signature by the chip for every write a device
  decides, and [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md) has not settled it. The mark holds
  either way.
- **At every start, before anything is signed,** a device that keeps a count reads it and compares it with the
  highest number its store has noted. The check is in the program and the mark is in every state of the store, so
  a store put back to before the first handover is caught as well.
  - *Equal:* it goes on, alone and without a network too.
  - *The count is above what the store noted:* the store was put back, or step 1 was cut off before the store
    noted the number. **The store can't tell the two apart, and is not asked to.** A note that said *about to
    raise* would be in an image taken at that moment too, and a store put back to that image, after the number was
    handed over, would read as a step that was cut off. So there is no shortcut, and an honest stop in step 1
    costs one question to your home devices. **The device signs no item on its chain**,
    and so decides nothing, for any object, until every number above its store's has been settled (next point).
    Deciding nothing would not be enough: an approval, a withdrawal or a certificate signed from the old state
    forks its chain below the handover, and that takes the receiver's work out of order.
  - *There is no count:* the count was lost, or this is another machine. The device signs nothing again. You remove
    it and add the machine as a new device.
- **Settling a number.** For each number between the store's and the count, the device needs one of three:
  - *The handover of that number*, and its own chain up to it. They are its own signed items, and it gets them from
    the receiver, which held the chain up to the handover, or from any device that carries them.
  - *The taking of that number, where the handover was lost with the store.* The receiver holds it, and the giver's
    chain up to the link that the handover followed. The giver takes that chain back. Its screen says *this PC
    handed its work to the phone on Tuesday and no longer has the record*, and with your yes it writes the handover
    again. It is the same item as the first, so a first one that turns up after all changes nothing. There is one
    taking of a number at most, so it can name no other receiver. It never does so by itself.
  - *Every home device of yours has answered that it holds no taking and no handover of that number from this
    device*, whoever signed it. Then the offer came to nothing and the number is used up. It asks what a device
    holds and not what it signed, because the receiver may itself have been put back and have forgotten its taking
    while a third device still carries it. **A device that answered no takes no offer of that number afterwards**,
    for one that was still on its way.
  - **Where none of the three is reached, the device stays stopped**, and you remove it and add the machine anew.
    That is also the end when another program on the machine raised the count: the device waits for a handover
    that never was.
- **A device that keeps no count hands nothing over.** It decides as today, and may receive. What it receives
  stays with it until it is removed, and the page says so before you hand anything to it.
- **A copied key is not this case.** Whoever holds a device's key in two places can make a fork today, and can
  after this. A fork freezes, and a removal ends it.

**A second net, for every device.** A device that is shown an item of its own chain that it does not hold knows
that its store was put back or that its key is in two places. It signs no item, and so decides nothing, until it
holds its chain up to that item, and says so on the screen. After a start it asks the devices it can reach for the
end of its own chain before it signs the first time, and waits a few seconds for an answer, never for a device that is
not there. ADR-032 left this to the identity broker. It prevents nothing by itself, and it shortens the time in
which a device that was put back decides, with a handover or without.

**What is not known.** Whether Windows lets a confined process keep such a count in the TPM, and what each use
costs in time. Whether a counter that is deleted and made anew there starts at the highest value any counter of that
chip ever had, as the chip's specification says. What a phone's platform offers, and whether its own backup puts it
back. **P67 begins with that trial on the owner's machines**, and a machine on which it fails does not hand over.

### Removals, suspensions and the handover

- **A removal still wins.** A root key that removes the device that holds the role names an heir, as now.
- **A removal does not take what the device had handed over** at or below the heir's start. Those objects are the
  receiver's.
- **A handover above the cut or above the heir's start is held for review**, like anything else the removed device
  decided there, and so is what the receiver decided under it. Accepting it does not put it back
  ([Objects.md](../Objects.md#the-deciding-device-is-fixed), step 5): the heir hands over anew.
- **A removal asks first, and an heir tells first.** The device that is removed may have handed over to a device
  that the removal's signer has not heard from since. The heir would then decide what that receiver decides
  already. So there are two steps, and both are new:
  - *Before a removal is prepared*, the device that prepares it asks every home device of yours for the end of that
    device's chain. Then the cut and the heir's start lie above the handovers that anybody holds, those handovers
    stand, and nothing of the receiver's is held.
  - *Before an heir decides anything*, every home device of yours has been given the removal. A receiver whose
    handover turns out to be above the heir's start stops there, and what it decided is held.
  - A device that does not answer is named on the screen: *the phone has not answered, and may hold work that the
    PC handed to it*. You wait, or you say that the heir starts. If you say so and the phone did hold a handover,
    two devices decide until they meet. That is the same as removing a device that is still running, which the
    design accepts today, and the rule above then holds the phone's part.
  - It costs a wait at a removal, which is rare and which you do yourself.
  - **Both steps are what a device does, and no rule.** A removal that was signed for an event made elsewhere
    skips them. What has to be safe by itself is the rule: the heir decides from its start, and a receiver whose
    handover is above that start is held.
- **A receiver that is removed** passes the role to its heir, also for what was handed to it above its cut. The
  heir starts those objects at the handover, and what the removed receiver decided for them is held.
- **A receiver that is suspended** leaves the objects frozen until the lift or a removal. A giver sees only the
  suspensions it has heard of, so this can happen to a handover that was made in good faith.
- **A giver that is suspended:** a handover above the suspension's cut is held like its other work there.

### Effects, and what was under way

- **An effect names the holding it was decided under**: the device, and the handover or removal by which that
  device came to decide. Whoever reads the journal treats two effects of one intent under two holdings as *needs
  checking*, and never as two to send. That is for the case that everything above failed.
- **An effect that the giver began to send**, and whose outcome it had not written, can't be written by it any
  more. The receiver finds a beginning without an end, reads it as *needs checking*, and never sends it.
- **An intent that the giver had taken and not answered** is answered as the heir of a removal answers it
  ([Objects.md](../Objects.md#the-deciding-device-is-fixed), step 3).
- **Where time allows, a giver hands over between effects.** At a shutdown it starts no new effect once it has
  offered.

### What is kept

A handover and its taking are items on signing chains, and are kept for as long as the chain is. They are what
tells a device who held the role when an old entry arrives late. One handover is a few hundred bytes, so one each
evening is some hundred kilobytes a year for a device. Dropping old versions (P49) drops versions of objects and
never an item of a chain, and has to say so for these.

**When a device hands over.**

- **When you say so:** *Hand this PC's tasks to …*, on the page of your devices. This is the sure way, and it is
  offered when you shut the device down from within NeuronCore.
- **By itself at an orderly shutdown**, as far as the time allows, to the device you named for it. At a closed lid
  it will often not fit. Then the goodbye says so, and the screen of the other device does.
- **Never because a device went quiet.**

**To whom.** Only to a home device that is there, is unlocked and is not suspended. Only *suspended* can be judged
from the log. The rest is the receiver's signed word in its taking. A locked device decides nothing (D20), so a
phone in a pocket takes nothing over until you unlock it. The page proposes the device you are most likely to use
next, and you choose.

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

## What the second version changes

The security review of 2026-12-26 did not clear the first version. This is what it asked for, and where the answer
is. The second version passed its review on 2026-12-29, after the changes named below.

| What the review found | The answer |
|---|---|
| A store that is put back forgets the handover, and then two live devices decide | [A store that is put back](#a-store-that-is-put-back): a count outside the store, on a device that is marked as keeping one from the day it is added. The review's first direction, asking another device at each start, is not taken, and that section says why |
| An effect has to name the handover it was decided under | [Effects, and what was under way](#effects-and-what-was-under-way) |
| Who decides when two entries stand at one place must not depend on what arrived first | [Who decides, read from the chains alone](#who-decides-read-from-the-chains-alone): a fork at or below a handover freezes the object until a cut |
| The receiver's yes was not in the handover, and the receiver may be suspended or removed by then | The taking, and [Removals, suspensions and the handover](#removals-suspensions-and-the-handover) |
| What was under way at the handover | [Effects, and what was under way](#effects-and-what-was-under-way) |
| How long the history of the role is kept | [What is kept](#what-is-kept) |

**Found while writing it, and not in the review:**

- **An heir and a receiver could both decide.** The PC hands over to the phone, and before the phone has met your
  server you remove the PC there and name the server as heir. The answer is that a removal asks first and an heir
  tells first.
- **A disk image on another machine** has the store and not the count. The answer is that a device keeps a count
  from the day it is added, and that a start without the count stops.

**Changed on 2026-12-29 after a second review of this version:** the number comes from the count and is taken before
the offer; the mark at adding in place of "the signing key in the same hardware"; a device that was put back signs
nothing; what becomes of the receiver's work at a fork; how a number is settled; a handover that is the same item
when written again.

**The price, which the first version did not have.** Handing over needs hardware that keeps a count, and a device
that was added as one that keeps it. A device without it decides as today and hands nothing over. **If a phone's
platform gives no such count, a phone takes the role and can't give it back**: the PC hands over in the evening, and
in the morning the role returns only by removing the phone. That decides whether P67 gives what was asked for, and
it is put to the owner with the trial's result.

## Limits

- **A phone is a poor place for work that runs while you are away.** Its platform stops programs in the background,
  and a locked device runs nothing. *Refer tasks to my phone* therefore means: the work is there when you pick the
  phone up, and what needs your yes can be sent from it. Work that goes on unattended wants a machine that stays on.
- **The handover needs the receiver to be on at that moment.** A PC that is shut down while the phone is off hands
  nothing over.
- **The handover needs hardware** that keeps a count. Which machines have it, and whether NeuronCore can reach it
  there, is not known. A device that is yours today hands over only after it was added anew.
- **A device that was put back signs nothing until every number is settled**, also for objects it never handed
  over. It can't tell which those are. Where a number can't be settled, the machine is added anew.
- **A receiver that is put back** forgets that it took the role, which is safe. But its next item forks its chain
  below the taking, and what it received is frozen until a cut.
- **A device that only one device of yours knows of**, and that then took a handover whose record was lost, is not
  asked when a number is settled. The log is made fresh first, and this is what is left of it.
- **A fork freezes.** Whoever holds a copy of a giver's key can freeze what that device handed over, and take what
  the receiver decided under it out of order, until a cut. It could already set aside that device's own work by a
  fork.
- **A virtual machine whose chip is put back together with its disk** has a count that was put back too. Nothing
  here catches that before the device meets another. The second net, the freeze at a fork and the holding that
  an effect names are what is left. The page that offers a handover says so on a machine that it can see is virtual.
- **Clearing the chip ends the device.** The count goes with it, and the machine is added as a new device.
- An object with several hosts, or a deciding device that moves by a vote of the others, stays deferred with quorum
  consensus.
- How many objects one handover may list, where it does not hand over everything, is settled by the package
  (AGENTS.md R16).

## Alternatives

- **A lease:** the role lapses when its holder was silent for a stated time, and another takes it. It needs clocks
  that agree, and NeuronCore's clock is the platform's and can be set by anybody there. Where it fails, two devices
  decide, and a payment is sent twice.
- **Let the others vote** that a device is gone. That is quorum consensus, which the first design leaves out, and with
  two devices there is nothing to vote with.
- **Conclude off from a missing heartbeat.** It is the lease without saying so.
- **Leave it as it is.** Then the work follows you and the effects don't, which is what the owner asked to change.

## How it is to be tested

The rule goes into the harness that runs every ordering ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md)),
with handovers, takings, removals, suspensions, restarts, forked chains and a store put back, and with every hash
order as since [ADR-151](ADR-151-one-answer-for-the-replacements-of-a-root-key.md). It has to show:

- **The same answer from the same items.** Devices that hold the same log and the same chains name the same deciding
  device for every object, or all name nobody. This is run with givers and receivers whose chains fork.
- **One deciding device where the rules are kept.** With a count that holds, no two devices ever both decide the
  same place, whatever is put back and whenever.
- **What happens when the count fails**, which the harness can switch on: as soon as one device holds both branches
  it names nobody, and no entry is in order on one device while another entry is in order at the same place on a
  device that holds the same items.
- **Heirs.** An heir and a receiver that has been given the removal never both decide. What an heir decides after
  you told it to start without an answer is held or in order by the same rule on every device.

Cases that the second review named, each of them in the harness: a number offered to two receivers one after the
other, and a handover written again; a stop between writing the handover and anything after it, with sync running;
an image from before the first handover that is started without a count; a store put back to the state between
raising the count and noting the number, after that number was handed over; a device that was put back and is asked
to sign an item that is no decision; a fork that appears below a handover after the receiver decided; a removal
that asked nobody.

Between whole simulated installations: a goodbye, a shutdown that is cut off at every step of the handover, a store
put back at every step with the count kept, a device that says goodbye and stays, and an effect under way.
