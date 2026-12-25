# ADR-050 — What the identity broker checks, signs and numbers

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22. That
the broker takes a new channel after the network gate was replaced is the owner's decision, of the same day (ADR-057).

## Context

The identity broker holds the working key and every session with your other machines, and nothing leaves without it
([Platform.md](../Platform.md#what-neuroncore-is-on-a-machine)). What it has to check is in
[Identity.md](../Identity.md), [Execution.md](../Execution.md) and [Failure.md](../Failure.md). The rules decide over
the log ([ADR-032](ADR-032-the-rules-for-authority-and-commitment.md)), and
[ADR-111](ADR-111-the-calls-between-the-services.md) has the calls. Left open were how a number becomes durable before
anything leaves, what is refused in the first stage, and what the broker does when it can't tell.

## Decision

### Its keys, and where trust begins

The store keeps one record for the broker and shows it to nobody else, `Encoding/DeviceKeys.h`: the identity's name, the
device's, its certificate's, and the secrets of both keys. **The identity's name there is where all trust begins.** A
log counts only if it starts with that event, whatever it holds.

**The secrets lie open in the store, and the record says so.** The first stage has no key hardware to seal them with.
The broker says at each start that its keys are fixture keys. A real key waits for another value of `KeySealing`.

At its start the broker reads its keys, the time floor, the log, the certificates and credentials, and every chain. It
checks all of it as if it had come from a stranger, and **doesn't start on a log that does not hold whole**: to leave
out a suspension that can't be read would give back what it took away. The exception is a suspension whose certificate
the store does not hold: it counts as not heard of yet, and sync brings it again
([ADR-076](ADR-076-the-owners-door.md)). It doesn't start either on a chain of its own whose end it did not sign.

### A number is durable before the item leaves

- **One commit is under way at a time.** An item's number and the link before it are given when its turn has come, so a
  commit the store refused has used no number, and the next one takes it.
- **The link, the item, its signature and what the runtime wants kept with it are one commit.** Only its answer lets the
  item leave.
- **A commit whose answer is lost ends the broker.** It can't know whether the number was used, and to guess would give
  it twice, which every other device takes for a theft. It ends with status 2 and is started again, and the store says
  where the chain ends. The store's word that the chain has moved is treated the same.
- **The commit has no deadline**, for the same reason.
- **Before a first send commits, the other machine has to have answered.** So a call to a machine that is switched off
  is *unreachable* and uses no number. It can still be lost afterwards, and then it is *timed out*.
- **Authority is checked twice**: when the request arrives, and again when its turn has come. A suspension that came in
  between stops it.

Reads and retries have no number and wait for no commit.

### Nothing is read before it is authenticated

A call arrives with its credentials, its signature and its place beside it (ADR-110). The broker looks at them in an
order in which nothing that is not yet authentic is read further than its framing:

1. The credentials, each one by its own signature, into the book. One that is not sound is left out, and says nothing
   about the call.
2. The signature, over the hash of the call's bytes, or over its link for a first send. The certificate has to be the
   one of the device that the session names.
3. The call itself, which names the same signer, this device as its receiver, and the same place.
4. The signer: yours, not suspended, not removed, with a certificate in force.
5. The caller, the capability, the hosting decision here, and each handle that is passed.

Only then does the runtime see it. A call that is refused is told which kind of reason it was, so that its sender can
tell what sync will settle from what it won't. What doesn't read as a message of a broker gets no answer at all.

The session has shown before that which device is at the other end
([ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)), so the framing is read from a device of yours. A device that was
taken over is one of yours too, so the readers are fuzzed, and step 2 is done as if the session had shown nothing.

### What is judged by the clock and what is not

- **Whether a call may be made now** goes by the clock and by every suspension the broker knows of.
- **After a suspension is lifted a device needs a new certificate**, unless the lift accepts everything it signed. A
  working key that was copied while the device was away gives no call and no token again. Tokens the device issued
  before are given anew, because nothing tells them from those a thief made.
- **Whether a change counts** goes by the position it cites and by nothing else, since every device has to come to the
  same answer (AGENTS.md R25). A change above its signer's cut is held and not dropped.
- **A version of an app counts only from a home device you sit at**, and never by a token
  ([ADR-096](ADR-096-publishing-an-app.md)). Both facts are in the log, so this too is the same everywhere.
- **The clock is never earlier than the time floor.** The floor moves up with every signed time that is taken, and is
  made durable at most a minute behind, so to set a clock back gives nothing back that expired. A signed time more than
  24 hours ahead is refused and moves nothing. The 24 hours are provisional.

### A privileged call needs a fresh view

*Added with P22. Not yet reviewed by the owner.*

A device accepts a privileged call only while it has synced the log, within the freshness period of one day, with a
device other than the caller, or with the caller where there is no third device (Design/Identity.md, "When a suspension
bites"). The rule is `Rules::IsViewFresh`. This says what counts as having synced, and who says so.

- **A sync is one round in which the store read the other device's list of key events to its end and holds every event
  in it that the broker did not have it leave out, and then read its list of credentials to the end in the same way.**
  A withdrawal is a credential, and a round that stopped short of it has not heard what the other device knows. The store says so in the question every round ends its lists with,
  *read the sync scope*, as one flag (ADR-111). An event the broker answered *not yet* for, or a list cut short, leaves
  the flag down. The broker has then judged everything that device showed, which is what the rule is after.
- **The other device is the one the session proved** ([ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)): the round's
  messages go through the broker's own session to it.
- **The broker keeps the time of the last one for each device, in memory** (`BrokerCore/LogSyncs`), at most 64. A broker
  that has started has synced with nobody. That errs to the safe side, and a store begins a round with every device when
  it starts.
- **The time is this device's own, never below its floor.** After a root key lowered the floor, a sync that lies ahead
  of now shows nothing, and the next round counts again.
- **A device that decides by itself asks `IsViewFresh`**, where any other device of yours is a witness. A device that is
  the only one in the log has nobody to hear from, and its view is fresh.
- **A privileged call from a device of yours to a receiver that is not fresh is rejected with detail 207**, *the view is
  not fresh*. Nothing was done, and the same call succeeds once a round has run.

The alternative was to let the two brokers state the heads of their logs to each other. It needs a message of its own
and a comparison of logs that hold different events for a while (ADR-033), and the store already does that work.

**Lowering the floor** is a root key's event, asked for at the owner's door like the others
([ADR-076](ADR-076-the-owners-door.md)). Of the lowerings that count, the last word is the one that no other lowering had seen; of several such, signed
without knowledge of each other, the one that states the latest time. It is carried out once, whichever way it moves
the time, and the broker keeps the time it states beside the floor and makes both durable. So a lowering that was signed
while the clock was still wrong is put right by the next one, and an event that is shown twice lowers nothing a second
time. Two lowerings that state the same time are one word. If the last lowering becomes void, the one before it is the last
word again and is carried out a second time; only the floor moves, down to a time a root key once stated, until the
next signed time raises it. Keeping the names of all that were carried out would close that. (Found by the attack review of P22 and its second look.)
The runtime takes the time from the machine's clock and not from the floor, and it forgets no record of an intent yet,
so lowering the floor starts no ended intent again. Whoever makes the runtime forget records has to keep the mark of
`Rules::ForgottenThroughAfter` with them.

### The egress check

Nothing goes to a device that is not yours, or is removed or suspended. To a **node** goes only what concerns an object
it hosts by a decision in force: a call to it, and a sync message whose objects it hosts, each of them. A handle is
passed only within one task. The same check is made for a call to an object on this device, which takes the same path
without the network gate.

### What is synced with a node

The broker tells the store, for each round and each message, what the two devices may both have (ADR-111, ADR-118). The
egress check on sync goes by the same answer, so the store's choice and the broker's check can't drift apart.

- **Between two home devices** that is everything.
- **A node** gets the content of what it hosts now. What it hosted by a decision that has ended is withheld: it is no
  longer sent, and what the node made of it is still asked for. The node itself withholds nothing from a home device.
- **Two nodes** share what both hosted, and one sends the other the content of what that one hosts now.
- **Of a few objects more a node gets the creation alone**: the tasks that own what is shared, and what a shared object
  holds a token for. Without them a node could check neither a hosting decision nor a token.
- **A token or a decision counts for this only if it was once given with authority.** A node signs with a real key and
  could otherwise name any object to learn of it.
- **What can't be checked is left out**, after the store was asked for the creations that are missing. So a new node's
  own scope starts small and grows as creations arrive.
- **More than 4096 objects is refused as too large**, on both the question and the message, and never cut short.

### What gets into the log

An event is refused, and not stored, when its own past gives its signer no authority. That can never change. What cites
such an event is refused with it. **A void event is kept**, because a later one can change that, and a device that had
thrown it away would judge the log differently from the others.

**An event shown without its signature waits.** A suspension is signed over its link on the signer's chain, so the store
keeps that signature for as long as it holds the event, also when later links are signed. The broker doesn't take a
suspension for its link alone, because it would have to read the event before it knows who made it.

### A change above a cut is held whatever working key it names

*Added 2026-12-24, after the attack review of bringing in an app (finding 15 of P57). Not yet reviewed by the owner.*

A change names the certificate of the working key it was made under. The broker used to look for that certificate
first, and answered *not yet* while it was not there, or while that key had not signed the chain as far as the change.
A home device that was taken over can make that last for good: it writes a change that names a certificate nobody
made, and signs the chain above it with its true key, so every store takes the change. Removing or suspending the
device changed nothing, and whatever waits for every change to be judged, such as the survey of an app's versions,
waited for ever. Suspending is the remedy the design names for a stolen device, and here it was none.

The rules read a working key's certificate for one thing: whether the key was certified after a lift, which makes
work above a suspension count again. So where the certificate is not held, or its key did not sign that far, the
broker now asks the rules as if the key had been certified after every lift of the device, which is the most any key
can bring. If the item is held or refused even so, that is the answer, and no certificate of the device that comes
later changes it; the one exception is the third point below. If it would count, the broker goes on answering *not
yet*, since only a known key can make it count.

- It is the device's item: the link is on the chain the broker holds, and a chain is held only as far as one of the
  device's known working keys signed it.
- Held gives nothing. It is shown for review and counts for nothing, and accepting it takes a root key.
- A certificate that names another device is refused as before, when it is held. Until then the change is held, so
  this one answer can go from held to refused. Neither counts.
- An item of a device that is no device of yours, or that names its own removal, is refused without the key too.
- What follows in `JudgeChange` is unchanged: who may write the object, the order of an inherited object, the
  delegation.

**Held can now turn back into *not yet*, and the runtime has to bear that** (finding 24 of the same review). After a
lift, or after held work above the item is accepted, an item without its key would count if its key were known, so
it waits again. A held change is among the heads of a merge object, so the edits your other devices made meanwhile
follow it. `ObjectReader::Build` therefore passes over every change that does not count now, and not only a refused
one, while something waits for it: what follows is shown without it, and the document is built anew at each verdict,
so a certificate that comes late still brings the change in. This holds for any change that is not judged yet, also
one that only waits for the log to arrive: what follows it is shown before it is.

**Still open, and the same kind of fault.** Each can stay *not yet* for good, and is told to the reviewer:

- A change **at or below** the cut, or by a device that was never cut, that names a certificate nobody made. Nothing
  can say what it is. Whoever shows or updates something must not stop at its being there (ADR-142's survey passes
  over it since finding 15).
- A change that carries a delegation whose token nobody made, also above a cut.
- A write to an inherited object whose certificate is not held is left out of the order, and what chose to follow it
  waits with it (ADR-077).

### What the first stage refuses

Each of these is refused and never ignored, so that a later version can give it a meaning:

- a token with a caveat, of any kind;
- an agent as a holder, and a token for a component;
- a token that a node issued by its own authority, and a call by a node that shows no token;
- a capability that was handed on more than 16 times;
- the creation of an object under a delegation, which is not refused for good but answered *not yet*.

### Answers

- `TooFarBehind` says that something the caller cites is not here, so it is worth trying again after sync. Everything
  else that is refused is refused for good.
- An answer that is too large is *rejected* after a read, and *needs checking* after a call with an effect.
- A request without a deadline is refused where it would wait for another machine.
- A device's reachability is what was last heard of it. Plans may go by it, and no outcome does.

### When the network gate is replaced

The broker takes the new gate's channel, by its label, and closes a channel with any other. Every call to the old gate
ends, and nothing of it is carried over. **The sessions with other machines go on**: they end in the broker and not in
the gate, and the gate passes on the datagrams of connections it doesn't know (ADR-051). A handshake that was under way
is begun again. A gate that is taken over gains nothing by this, because it never held a session's key.

### Epochs

The broker starts key epochs, opens their wraps and hands a key out later
([ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)). It signs no version under an epoch that it
would not write under now.

## How it is tested

`BrokerCoreTests` makes an identity with real signatures, and runs the broker on the simulated platform (ADR-045) with
the launcher, the store, the runtime, the gate and another machine played around it. Each refusal has a test. Two
brokers talk while the power is cut after each step that leaves something behind, and after every step with
`NEURON_CRASH_AT_EVERY_STEP`. After each cut they go on, and no number is skipped or given twice.

The object store there is a stand-in that takes exactly the next number. That the real one makes a commit durable as a
whole is ADR-054's to show, and that the two agree is for the system tests (P19).

## Known limits

- **A thief with an unlocked device could fill the log.** Closed by
  [ADR-033](ADR-033-frontiers-in-layers.md): the log is held in four layers, each with its own ceiling, one device has
  at most 64 suspensions in force, and what the rules leave out is not kept. The removal of a device is taken whatever
  that device has signed.
- **A suspended device learns that its suspension was lifted** from a device that holds the lift and can dial it
  ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)), and at its own screen otherwise, where the root
  key's holder hands the signed event in as well ([ADR-076](ADR-076-the-owners-door.md)). One that no device can dial
  and nobody can sit at stays suspended; it can be removed and added again.
- **Secrets pass through the IPC's buffers, which are not wiped** (R15). It is the device's own keys, once at each
  start.
- **The answer to a call is not signed.** The session shows that it came from the device that was asked (ADR-074), and
  nothing shows that to a third one.
- **A replayed read is served again.** A replayed first send is caught by the runtime's record of the intent.
- **The one privileged call the broker serves is the hand-over of a key.** No call is marked as an outside effect yet, and
  the broker issues no delegation. Each of them has to ask `LocalIdentity::IsCallerAccepted` or `IsViewFresh` when it
  comes.
- **What the broker knows of its syncs is in memory.** After a start its view is not fresh until one round has run, and a
  key asked for before that is refused and asked for again.
- **One commit at a time bounds the broker to the store's rate of durable writes.** Items that wait could share one.

## Alternatives

- **Number ahead, and commit in batches.** Faster, and a refused commit would leave a hole or take the ones behind it
  along. It can be added behind the same interface when the rate matters.
- **Ask the store after a lost answer, and go on.** It is a second path to where the chain ends, taken almost never. The
  start is the path that is taken every time.
- **Take the chain's end from the broker's own kept value.** Two records of one fact, which a crash can part.
- **Check authority once.** A suspension would then not stop what already waits, which with a machine that is out of
  reach can be long.
- **Serve a caveat that is not understood.** A caveat limits, so to ignore one is to grant more than was signed.

## What this forecloses

The names of the kept values and `DeviceKeys` are on disk, and are what the fixture tool writes. A broker can't share
its chain with a second process, so whatever signs for this device asks this one.