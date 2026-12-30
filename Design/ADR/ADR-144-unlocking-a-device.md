# ADR-144 — Unlocking a device

**Status:** design only, second version. The owner asked for it on 2026-12-24 and chose what a locked device may still
do (D20 in the build plan): it receives and stores what is encrypted, and reads nothing and runs nothing. Everything
else here is a proposal of this ADR. An attack review did not pass the first version and passed this one as a design
([What the review changed](#what-the-review-changed)). **Nothing was run on a TPM, and the code needs a review of
its own.** Package P61 builds it, and how far it has come is in [What is built](#what-is-built).

## Context

Your identity has two layers already, and the second has never been designed.

- **Which machines are yours** is in your key-event log. A root key adds and removes a device, and any device you sit
  at can suspend another ([Identity.md](../Identity.md#device-lifecycle)).
- **That it is you who sits there** is one sentence: a device's keys "can only be used while the device is unlocked"
  ([Identity.md](../Identity.md#principals)). Nothing says what unlocks a device, and nothing builds it.

Today the device's keys lie open in its store ([ADR-050](ADR-050-what-the-broker-checks-and-signs.md),
[ADR-072](ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)). P36 moves two of them into the TPM
([ADR-105](ADR-105-reaching-the-tpm-through-windows.md)), where they can't be copied. But a key in the chip without a
secret of its own works for whoever starts the machine ([Platform.md](../Platform.md#deferred)). Until you suspend a
stolen laptop, it reads everything it holds, signs as your device and is handed the keys of what you write next.

Four things shape the decision.

- **A check at a door is not a lock.** A program that asks for a PIN and then uses keys that were usable anyway is
  passed by reading the disk, or by starting the machine from another system. The secret has to be what makes the keys
  usable.
- **A PIN is short.** Six digits are a million guesses. Only hardware that counts guesses makes that enough.
- **No device may depend on another to unlock.** A device works alone and offline
  ([Vision.md](../Vision.md#scope-of-the-first-design)). A server that you sign in to would be the hub this design has
  none of.
- **A locked device is to go on receiving** (D20). That takes a session, and a session is proved with the working key
  ([ADR-074](ADR-074-who-is-at-each-end-of-a-session.md)), which a locked device must not have.

## Decision

### Two layers, and only one of them is in the log

**Whether a device is locked is known to that device alone.** It is not in your key-event log, no rule reads it, and
no other device's judgment of a change depends on it (AGENTS.md R25). What other devices see is one thing: a locked
device comes to a session as a peer of a kind of its own, and is given less.

**A device you sit at starts locked, every time.** Being unlocked is a state of the broker's memory and is written
nowhere. Power failing, the window closing (D17) and the broker ending for any reason all leave a locked device, with
nothing to clean up. A device stays unlocked until one of these:

| What ends it | Why |
|---|---|
| You lock it, at the screen | |
| Nobody has typed or moved the pointer for 15 minutes | You walked away. You may set it shorter, and no longer than an hour |
| The platform says the seat was left: its own lock screen, sleep, another user | Windows already knows. The port passes it on with input ([ADR-122](ADR-122-a-window-keys-and-the-pointer.md)); how is P61's |
| The broker hears nothing from the screen for that long | A screen that hangs must not keep a device open |
| The device learns that it was suspended or removed | Once, at that moment. It can be unlocked again ([below](#a-suspended-or-removed-device)) |

**A device nobody sits at unlocks itself**, as the design says of a node
([Identity.md](../Identity.md#principals)). Which devices may is one rule, read from the root-signed event that added
the device and from nothing the device says:

- **An interactive device never opens itself, whatever its role.** Your phone is a cache device and you sit at it. It
  may ask a home device for keys, so it is locked like any other.
- **A home device never opens itself** *(owner, 2026-12-24)*. That rules out a home server without a screen. A home device holds every key of yours and hands keys to the others (ADR-072). One that opened
  itself would be the one machine whose theft gives everything away, and it would stand in a house, not in a
  datacenter.
- That leaves a node, and a cache device that nobody sits at. The broker refuses to make or to open a lock *by
  itself* anywhere else.
- **A machine whose lock is not one that its event allows does not join.** At its first start there is no event yet:
  a machine without a screen makes a lock that opens by itself, and a root key may then add it as interactive or as a
  home device. Its secrets would lie under a lock that anybody opens. So it refuses the event, says why, and makes
  new keys under the right lock before it is added (`AskNewKeys`, ADR-125).
- **A storage node, which has no identity, opens itself.** It holds no key to content
  ([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)), and it would serve nobody after a power failure if
  somebody had to type a PIN first. If it is ever to become a device, it makes new keys under the lock that its
  event allows, and it has to stop serving for that anyway.

### No secret is written before the lock

**A machine at which somebody sits asks for its PIN at its first start, before it draws a key, and the lock record is
the first thing it writes that holds a secret.** Today a machine without an identity draws its keys at its first
start and keeps them open ([ADR-125](ADR-125-a-broker-without-an-identity.md)), and the PIN would come when it is
added. That is too late. A store is only ever added to, so a value that was written open stays on the disk after it
was sealed, and on an SSD after the store was written anew as well. One of those values would be the authorization of
the chip keys.

- The machine's own keys, from before it is a device, are in the lock record too.
- **A device whose secrets were ever written open is not turned into a locked one.** It is added again, with new
  keys. That is every installation of today.
- The test searches the raw file of the store for each secret after a machine has joined, not the values the store
  gives.

### What the secret opens

The device's secrets are kept as one sealed record, the **lock record**, in place of the open one. It is a record of
its own (`Encoding/DeviceLock.h`), which begins with version 3 where the open records begin with 2 and 1, so that
neither is ever read as the other. Sealed in it are:

- the secrets of the working key, and of every key or half of a key that the device holds in software: today all of
  them, after P36 the ML-KEM half beside the unwrapping key and what the hedging and keeping keys are derived from
  (ADR-072, [ADR-073](ADR-073-what-the-runtime-service-seals.md));
- **the authorization of the two keys in the chip**: 32 random bytes that each use of the signing key and the
  unwrapping key has to show. P36 makes the two keys with it. It is no PIN: nobody types it and nobody can guess it;
- the identity, the device and the certificate's name once more. They also stand in the clear, because a locked
  broker judges the log by them. After unlocking the two copies are compared, and a difference is a refusal.

The record is sealed under one random **record key**, with the cipher for what is stored
([ADR-038](ADR-038-encrypting-what-is-stored.md)), which takes its nonce from the content. **The record is written
again whenever a secret in it changes**: when the machine becomes a device, when the working key is renewed. The
record key stays, because drawing a new one would need every security key that has a lock. Old records stay on the
disk. With ChaCha20-Poly1305, one key and nonce over two different records would give away the difference of the
secrets in them, and a machine that was put back can draw the same random bytes twice (ADR-072). With a nonce from the
content, the same key seals two different records differently, and the same record to the same bytes. The test writes
the record twice with a generator that repeats.

The record key is locked once for each **way in**. A lock is built as a lock of the recovery key is
([ADR-136](ADR-136-the-locked-recovery-key.md)): a kind, a salt, and the record key sealed under HKDF of a secret,
bound to a label of its own, the name of the machine's signing keys, the kind and the salt. A lock's secret seals one
record key and nothing else, once. A secret is tried only against locks of the kind it is said to be.

**The record and its locks are bound to the name of the machine's signing keys**, and not to the identity and the
device: at the first start neither has a name, and the PIN is wiped long before the machine joins. That name is fixed
from the first start, and the event that adds the device names it. The identity and the device stand inside the
record once the machine is a device.

| Kind | The secret | Who limits guessing |
|---|---|---|
| **1, PIN and chip** | What the chip's **lock key** agrees with a fixed point that the lock holds. The lock key is a P-256 key made in the chip for this lock alone, and its authorization is derived from your PIN | The TPM. Windows sets it to lock after 32 wrong tries and to forget one every 10 minutes |
| **2, security key after PIN** | What a root security key gives, only after its PIN, for a hash of a label of this use, the identity, the machine's signing keys, the root key and the salt | The security key: a few tries, then it locks itself |
| **3, by itself** | What a lock key without any authorization agrees. Only where the rule above allows | Nobody. It ties the record to the machine and to nothing else |
| **4, stand-in** | Bytes that a test or the fixture tool made up | Nobody. The screen of such a device says at all times that its lock is a test's |

- **The PIN is yours for this device, has at least six digits, and may be any text.** It is not the PIN of a security
  key and not your Windows sign-in. The device offers to draw one for you, and refuses the well-known ones: one
  digit repeated, a run, a date. At Windows's setting a thief has 32 tries and then 144 a day, over four thousand in a
  month. A drawn PIN of six digits is found after nine and a half years on average. A chosen one is found far sooner:
  people choose dates and patterns, and where guesses are limited six chosen digits are little better than four
  (Markert and others, *This PIN Can Be Easily Guessed*, 2020). Four digits are refused.
- **All of that holds only while the chip counts**, which is the first thing to be tried
  ([below](#what-it-rests-on-and-has-not-been-tried), point 5).
- **The PIN opens nothing by arithmetic.** Without the chip there is nothing to try a guess against: the lock's key
  comes out of the chip, and the chip counts. A copy of the disk is worth nothing without the machine.
- **Changing the PIN makes a new lock key and a new lock of kind 1.** The two device keys and the log are untouched.
  That is why the PIN is not the authorization of the device keys themselves: those are named in a root-signed
  event, and whether a chip key's authorization can be changed through Windows is not known.
- **A new PIN does not shut out whoever has an old copy of the disk.** Windows is said to keep a chip key as a file
  that the chip wrapped (to be checked on the machine). Put back beside the old lock record, on the same machine, it
  takes the old PIN and gives the same record key. So a PIN that somebody saw, on a machine they may have copied, is
  answered by removing the device and adding it with new keys. The same holds for an old standing key, within its 30
  days.
- **A forgotten PIN is set anew with a root security key, once the device has a lock for it.** Such a lock is made
  **at the device itself**, with the security key plugged into it, at any time after it was added: the record key is
  there and nowhere else. A security key's secret is never sent from one device to another. The second root key
  lies somewhere safe, so most devices will have a lock for one. **Until a device has one, its lock page says that a
  forgotten PIN is the end of this device**: it is removed and added again, and what only it held is lost. The lock
  gives whoever has a root key and its PIN nothing they lack: they can add a device of their own and unlock the
  recovery key already ([Identity.md](../Identity.md#principals)).
- **A security key's secret for this is never its secret for the recovery key.** The label that is hashed, the hash's
  kind and the label of the key derivation are all different, a broker tries a secret only as what the desk said it
  is, and neither is ever asked for together with a signature (ADR-136, D13).
- **A working key is not made anew at each unlock.** A device has room for 64 certificates and none makes way
  ([ADR-076](ADR-076-the-owners-door.md), what the attack review changed), so the working key stays as it is and is
  opened from the record. This settles one half of *Working keys* in
  [Identity.md](../Identity.md#deferred): unlocking is no reason for a new one.

**The chip's keys can be lost while the lock record is still there**: the chip was cleared, the main board was
changed, or Windows's key store dropped them. [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md), proposed, keeps
the port from causing that itself. The lock page then says that this device's keys are gone, and does not call it a wrong
PIN. Nothing brings them back: the device is removed and added again.

Unlocking is one ask at a desk of its own (desk 8, by the owner's door of ADR-076): the kind and what was typed, or
what the security key gave. The broker asks the chip once, opens the record, and wipes the PIN. It keeps the chip
keys' authorization and the opened secrets in memory until the device locks. A wrong PIN is answered as such (detail
87), a chip that takes no more tries as that (88), and the screen says how long to wait.

### Locking is stopping

**When a device locks, the screen's process, the runtime, every instance and the broker end, and the launcher starts
the screen, the runtime and the broker again**, as it does when one of them ends by itself
([ADR-057](ADR-057-what-is-started-again.md)). They start locked, as at any start. The screen's process holds your
last picture and what you typed, so it ends with the rest.

- **A process that has ended holds no key.** Wiping in place would have to reach every buffer that ever carried a
  key, and the buffers of the IPC are not wiped today (ADR-072, what it does not do).
- **Nothing new has to be designed for work that was running.** For an instance, a call being served and an intent
  half sent, locking is the installation stopping, and what that does to each is decided and tested
  ([Failure.md](../Failure.md#intents-and-safe-retries), ADR-057). A caller on another device gets *timed out*, and
  its retry is safe.
- The network gate and the object store hold no key and stay.
- **Sleep waits for the lock.** Windows gives a program a short time before the machine sleeps or hibernates. The
  port holds sleep back until the processes have ended, so that no key goes into the hibernation file or stays in
  powered memory. Where that failed, the first thing after waking is to end them.
- **The opened record is kept out of the page file and out of crash dumps**: its pages are locked in memory and left
  out of a dump, as two new duties of the port's memory row. Content that the runtime and an instance have open can
  still be paged out ([What this doesn't give](#what-this-doesnt-give)).

### What a locked device is to the others

At each unlock the broker makes a **standing key**, and the working key signs a **standing certificate** for it: the
device, the name of the working key's certificate, the standing key, and from when until when, at most **30 days**.
It is kept in the clear beside the lock record, with the working key's certificate and its signatures. Where there is
a chip the standing key is made in it, without authorization, so that it can't be copied. Like a session's
certificate it is no item on the signing chain and not in the log.

A locked broker draws a session key as always, and the standing key signs a certificate for it, of a kind of its own.
A receiver checks the working key's certificate exactly as ADR-074 does. A device that is suspended or removed gets
only the session of one message that is [below](#a-suspended-or-removed-device), and one that was not certified anew
since a lift gets none. Otherwise the receiver checks the two certificates above, and the peer is of the kind
**`Locked`**, named by its device ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)). No code that
asks "which device signed this" is handed a `Locked` peer.

| A `Locked` peer | |
|---|---|
| **Is sent** | Your key-event log, the signing chains, and by sync what the device would be sent unlocked: sealed chunks, signed records, epoch records with their wraps |
| **Gives** | The same, from its store. Each item is signed or named by its hash, and a receiver judges it as from anyone |
| **Is never** | Believed. Asked or answered a call. Handed a key (ADR-072, `PeerKeyAsk`). Sent anything that leaves through the egress check for a device |

**A `Locked` peer's items are taken, and no statement of it changes anything here but what is sent to it.** An item
proves itself. What a round of sync *says* is signed by nobody and rests on the session, and behind a locked session
there may be a thief. So nothing a `Locked` peer states is acted on:

- **That it holds something.** A cache device drops content when a home device has shown that it holds it
  ([ADR-117](ADR-117-what-a-cache-device-keeps.md)). A locked home device shows nothing: otherwise a thief with your
  locked PC states that it holds everything, and your phone drops what is nowhere else. Dropping old versions (P49)
  follows the same rule.
- **That a version stood long on it** ([ADR-130](ADR-130-old-versions-go-after-a-time.md)). Such a word keeps the
  version's content, so taking it looks harmless. But of one device's words for an object only the latest stand, and a
  thief who speaks of many versions would put out those that the device said itself. A locked device's own store gives
  nothing up either: its broker answers no question about versions, and the store asks again after it is unlocked.
- **That a version of an object it decides did not stand long** (ADR-130). On that word the other devices drop the
  version's content, so a thief could have them drop what is kept. While the deciding device is locked its answer is
  passed over, the others keep every version, and they ask it again.
- **That the log was read to its end.** No round with a `Locked` peer makes a device fresh, and none ends the list of
  suspended devices that a new device was told (ADR-125).
- **Where it is.** Its address serves the session it came on and is not noted as where the device was last seen
  ([ADR-140](ADR-140-where-your-devices-are.md)).

The kind of the peer therefore goes with every question between the broker and the store about that peer, and each
of these has a test.

**The lists are closed.**

- Of the messages between brokers, a `Locked` peer sends and is sent the round of sync alone, and the news of its own
  suspension ([below](#a-suspended-or-removed-device)). Not the locks of the recovery key, addresses, key events
  outside a round, or a key.
- It has bounds of its own on connections, requests and bytes, as each kind has (ADR-124), so it never pushes out a
  device.
- A standing certificate that lasts longer than 30 days is refused, whatever it says.
- While a device is connected as `Device`, the same device as `Locked` is refused, and when a device connects as
  `Device`, a session that it has as `Locked` ends.
- **A locked broker answers its own runtime and store four things**: unlocking, how the lock stands, taking a key
  event that a root key signed, and what sync needs. Every other ask ends with detail 86.

**What the standing key can do is all that a thief has without your PIN.** It signs session certificates of that one
kind and nothing else: its certificate has a hash kind that no rule for a change, a call, a token or a key event
accepts. With the machine in hand a thief can therefore keep receiving what your devices would have sent it. They
can't open any of it, sign anything that counts, suspend a device or approve anything.

- **A locked device that is not unlocked for 30 days stops receiving**, until you unlock it. This bounds what a
  standing key is worth to whoever copied one from a disk, and how long a stolen device that you never noticed goes on
  collecting.
- **Receiving costs nothing that removing a device doesn't already cost.** Until a device is removed, every new epoch
  is wrapped for it, and ciphertext is not secret ([Identity.md](../Identity.md#held-for-review)). A thief who gets
  the PIN later reads what was written until the removal, whether the device went on receiving or not.

### A suspended or removed device

- **Your devices tell a device that it is suspended or removed, whether it comes locked or unlocked.** It is a
  session in which **nothing is taken** and one message is sent: the event and what it rests on. Then it ends. It has
  bounds of its own, so such a device pushes out nobody. Without this the news would not arrive, because nobody makes
  a session with a device that is known to be suspended (ADR-074, ADR-124). On an unlocked device in a thief's hands
  the news is worth most, because the device locks. A thief who holds the device sees it too and learns that you
  noticed. That is the price, as it was for telling a lifted device of its lift (D9). The owner chose to
  tell it *(2026-12-24)*.
  What the event rests on may include a switch of the root keys (ADR-078) or a replacement of one, also where the
  device holds another replacement of that key (ADR-151). A locked device takes those from a device of yours as an
  unlocked one does. Handed in at its own screen, a switch is refused while the device is locked.
- **A device that was lifted while it was locked waits.** Its standing key rests on a working key from before the
  lift, so it gets no session, as ADR-074 has it. The lift reaches it at its own screen, or after you unlock it, when
  it comes as `Lifted` (ADR-124) and is certified anew.
- **Locking on that news is a moment and not a state.** A suspended device can be unlocked with its PIN. Its work is
  held by its cut, which is what a suspension is for. A thief with your phone can suspend every other device of
  yours, and if those then stayed shut, there would be none left at which to lift.
- **A lift that a root key signed can be handed in at a locked or suspended device**, at its screen. It is a key event
  and needs no key of the device to be checked.
- **A removed device destroys nothing by itself.** It locks, says that it was removed, and offers to destroy its keys
  to whoever unlocks it. A removal can be undone, by the switch
  ([Identity.md](../Identity.md#concurrent-identity-events), rules 6 and 7), and destroying can't. If devices
  destroyed their keys at a removal, one stolen root key with its PIN could remove them all and end your data for
  good. A thief's device would not obey anyway.

### What a locked device does and doesn't do

| It still | It doesn't |
|---|---|
| Takes key events and judges the log | Sign anything on its chain: no change, no call, no suspension, no token, no backup manifest |
| Takes and keeps what sync brings, and gives what it holds | Open a wrap, a chunk or one of its own sealed records |
| Shows the lock page, and how long ago it synced | Start an instance, serve a call, decide a write for an object it decides |
| Keeps its time floor | Renew a token, a hosting decision or an export decision it issued |

- **A call to a locked device is never sent.** There is no session of the kind `Device` to send it on, so it ends
  *unreachable*, and a write to an object the device decides ends *not committed*
  ([Failure.md](../Failure.md#outcomes)), each with a detail that says the device is locked (86). The workspace
  shows the device as locked, not as gone.
- **Placement doesn't rank a locked device** ([ADR-094](ADR-094-how-placement-chooses-and-says-why.md)). The broker
  knows the kind of each peer and tells placement which devices can run work now.
- **What the device delegated runs out while it is locked.** Nothing renews its tokens and hosting decisions. With
  token lifetimes still open ([Identity.md](../Identity.md#deferred)), this is a demand on them: work that a laptop
  placed on a node in the evening must outlive the night, or a second home device must be able to renew it.
- **The lock page is drawn by the runtime, which has no key then.** It already holds calls until the keeping key
  arrives (ADR-073). What you type goes from the screen through the runtime to the broker, as every answer of yours
  does ([ADR-106](ADR-106-the-screens-process.md)), and the PIN is wiped at each step.

### What the store still shows

A lock does not seal the store. Whoever has the disk of a locked device, and any device that syncs with it, sees what
the store keeps unsealed: your key-event log, each device's signing chain with the kind of every item
([ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md)), manifests with sizes and times, epoch records with the
names of their readers, tokens, hosting decisions and approvals, where your devices are
([ADR-140](ADR-140-where-your-devices-are.md)), the names of started programs (ADR-073), and how many days the
store has counted with the last times of its clock ([ADR-130](ADR-130-old-versions-go-after-a-time.md)), which say
when the device last ran, and its notes on versions: which became the head on which counted day and which was
given up, by the names of its chunks. **The list is kept by a
test** (`Tests/SystemTests/SealedStoreTests.cpp`, `AStoreKeepsNothingThatTheListOfWhatItShowsDoesNotName`): it reads
both stores of the demonstrator as the disk has them, and fails when a store keeps a kind of item, an entry or a kept
value that the test's list does not name with what it shows. Of the broker's own values the disk also shows the time
floor, the machines it knows and serves, the backup's book, and for each lock of the recovery key its root key and
salt. Of a machine's keys the disk shows the lock record: which machine it is, the identity, the device and the
certificate, and the kind and salt of each lock. A lock of kind 2 also shows which root key opens it, and that key's
credential for unlocking by its ID and its public key; two devices that one credential opens can be linked by it. The same test opens the lock records of the two fixture devices,
whose lock is a stand-in's, and searches everything both stores wrote for each secret key: none is there.
Sealing more of it under a key from the lock record is possible and is a later decision.

## What it rests on, and has not been tried

1. **A key in the chip that needs an authorization we hand over without a window of Windows's.** Microsoft's
   documents say that a key of the Platform Crypto Provider can require one and that the chip then counts guesses.
   Which property sets it, and whether it can be given silently, was not found there.
2. **The agreed secret comes out of the chip as it is.** ADR-105 needs the same for unwrapping.
3. **Windows's own limit for an ordinary account.** Beside the chip's count, Windows stops an account that is no
   administrator after 4 wrong authorizations in 8 hours, by default. If that holds for our keys, four slips of the
   finger lock a device for a working day, also for the right PIN. Then the lock page must count and warn, or the
   limit has to be reached another way.
4. **A confined process reaches the chip at all.** [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md) proposes
   one beside the broker, which shows it the authorization with each ask and which ends at a lock too.
   It also changes two ways in: for kind 1 the broker blinds the lock's point, so that this process never sees the
   secret that opens the lock, and for kind 2 the security key has a credential of its own for unlocking, whose ID and
   public key stand in the lock.

5. **Whoever reads the disk can't set the chip's count back.** The count is reset at once with the TPM's lockout
   authorization. Microsoft's documents contradict each other on whether Windows keeps it on the disk: *Change the
   TPM owner password* says that the default keeps it, *Manage TPM lockout* that it is not retained. If it is there,
   a thief who reads the disk resets after every 32 tries, and six digits last hours or days.
6. **Where the provider keeps a chip key**, and whether a removed key's file can be put back (above, a new PIN).

All six are questions for the script that already tries the chip (`Build/TryKeyChip.py`, H2), on the owner's machine.
**If the first fails, kind 1 falls, and the owner is asked again**: what is left is unlocking with a security key each
time, or leaving the lock to Windows.

**If the fifth fails, the PIN holds only where the thief can't read the disk.** Then a lock of kind 1 is made only
where the platform says that its disk is encrypted, which is one more thing the port has to tell, and the lock page
says when that is no longer so. The other ways are a passphrase long enough to hold without a counter, which needs a
stretching function written here (R15), or the owner accepting the limit in words. The owner is asked then, with what
the machine showed.

The numbers about the TPM are from *TPM fundamentals*, *Manage TPM lockout* and *TPM Group Policy settings* in
Microsoft's documentation, read on 2026-12-24. Nine and a half years is half a million PINs at 144 tries a day.

**Tried on one chip, 2026-12-26** (the owner's x64 PC, an Intel firmware TPM 2.0, without administrator rights; the
trial is `TryKeyChip`, and ADR-146 has what it says about reaching the chip). What holds there: the agreed secret
comes out of the chip as it is; a key with 32 bytes as its own authorization works with no window of Windows's; a
wrong authorization is refused, and the chip counted it. **The count is not the one written above.** That chip locks
after 32 wrong tries and forgets one every 7,200 seconds, not every ten minutes, and its recovery time is a day. So a
thief has 32 tries and then 12 a day there, and a drawn PIN of six digits lasts twelve times as long as written above.
The other side of it: a chip that was locked by wrong tries, by a thief or by a child, gives one try back every two
hours, for everything on the machine and Windows's own PIN too, and all 32 only after 64 hours. **The lock page has to
read these numbers from the chip and say them, and nothing may be written for "ten minutes".** **A key that was
deleted works again when a copy of its file is put back** (one `.PCPKEY` file of 882 bytes, tried the same day): a new
PIN does not shut out whoever has an older copy of the disk with the old lock key's file, on the same machine, as is
written above. Not tried: more than one wrong try, so Windows's own limit of 4 in 8 hours is still open. Not settled:
whether the count can be set back by whoever reads the disk. Windows keeps no lockout value in the registry there and
the chip says that its lockout authorization is set, but `UseNullDerivedOwnerAuth` is 1 and Microsoft does not say
what that means. And a confined process could not open the chip's key store at all (0x8009001D), which ADR-146 has to
answer before any of this is built.

## Alternatives rejected

| Alternative | Why not |
|---|---|
| **A locked device does nothing** | The owner chose against it. It would also not learn of its own suspension, and a laptop opened after a week would begin by syncing a week |
| **Keep the working key while locked, and refuse to use it** | A check at a door. The working key signs changes, and whoever reads the disk has it |
| **A locked device comes as a `Machine`, by a key on a list** (ADR-124) | Each device would keep a list that the log knows nothing of. The standing certificate hangs on the log through the working key's |
| **Name the standing key in the event that adds a device** | A new format for a root-signed event, and a key that could never be made anew |
| **Leave it to Windows: an encrypted disk and the sign-in** | It is worth having as well, and the manual should say so. But NeuronCore can't know that it is on, anyone who signs in to the account is you, and there is no state in which the device receives and reads nothing |
| **Windows Hello's keys** | Another provider than ADR-105 allows, Windows draws the question (D3), and a fingerprint would count as the PIN |
| **The PIN as the authorization of the device keys themselves** | Changing it would depend on changing a chip key's authorization through Windows, and a forgotten PIN would end the device |
| **A PIN stretched in software, without a chip** | Six digits are tried in seconds whatever the stretching, so it would need a long passphrase at every unlock, and a new algorithm written here (R15). A machine without a chip is P36's question; with this ADR it can be a node or a cache, or carry a test's lock |
| **Signing in at one device and using any other** | The other device would fetch your keys and have to be trusted to forget them. Left for later, as the owner was told |

## What this doesn't give

- **A device stolen while it is unlocked is open**, for up to 15 minutes after your last key. Suspend it.
- **A node, or a cache device that nobody sits at, works for whoever steals it**, until you suspend it. It unlocks
  itself. A node holds only what was placed on it and a cache only what it keeps.
- **Without an encrypted disk, parts of what you had open may be on it.** The runtime and the instances hold content
  in the clear while you work, and Windows may write their memory to the page file. The manual asks you to turn the
  platform's disk encryption on.
- **A thief with a locked device watches for up to 30 days**: when your devices write, how much, and from where they
  dial. This was not in the choice the owner was shown (D20) and belongs in it.
- **Somebody who tampers with the machine and gives it back** can have it record your PIN. The platform is trusted
  ([Platform.md](../Platform.md#what-is-trusted)), and so are other programs under your account while the device is
  unlocked.
- **Wrong PINs lock the chip for everything on the machine**, Windows's own PIN included, for ten minutes at a time
  by Microsoft's documents and for two hours at a time on the one chip that was tried.
  A thief can do that, and so can a child.
- **No other device can tell that this one has a lock.** A device says so itself, and a stolen key says what it
  likes. Proving it takes the chip's attestation, which is not designed (ADR-105).
- **What the store shows**, above.
- **A virtual machine's chip is its host's software** (ADR-105). The lock holds against the disk and not against the
  host.

## What this forecloses

- A home device without a screen.
- Making a device of today's a locked one without adding it again.
- A device that works for you while you are away from it. What must go on runs on a node.
- Reading the lock state from the log, in any rule.

## How it is to be checked

- **An attack review before any code**, as for the device lifecycle and the recovery key. The first is
  [below](#what-the-review-changed).
- In CI, with locks of kind 4: every row of the two tables above between whole installations; that after a lock no
  process holds the working key (the system test reads the processes' memory as it reads the stores for content in
  the clear); power failing at every step of unlocking, locking and changing the PIN; and a known-answer sample of the
  lock record from a second writer.
- On the owner's machine: the six points above, then kinds 1 and 3 on its chip, and kind 2 once there are security
  keys.

## What is built

On the branch of P61, not on main, built with g++ on Linux alone and not yet reviewed:

- **The lock record and its locks** (`Encoding/DeviceLock.h`), as [What the secret opens](#what-the-secret-opens)
  has them, with a fuzz target and tests of what it refuses. A lock holds a *detail* of up to 512 bytes, which its
  kind writes and which is bound into the lock: the point of a lock of kind 1, the credential of one of kind 2.
  **The whole list of locks is part of what the record's seal covers** (the code review's finding 17): a record whose
  locks were changed, added to or taken from does not open. Otherwise whoever writes to a locked device's disk
  appends a lock of kind 4 that opens for nobody, and the device counts as a test's once its owner unlocks it. **A
  record has locks of kind 4 alone or none of them** (finding 18): a record key that ever stood under a stand-in's
  lock is known to whoever kept a copy, so a real lock is never added to such a record and its device gets new keys.
- **The broker keeps keys under it** (`BrokerCore/KeyLock.h`). Keys that a broker draws, at a machine's first start
  and when it is asked for new ones, are written as a lock record and never open. The record is written again under
  the same record key and the same locks when the machine becomes a device and when its working key is made anew. A
  broker that has a lock reads no open record.
- **In this stage the one lock that is made is a stand-in's, under a secret that everybody knows, and the broker
  opens it by itself at its start.** So no secret key is in a store's file in the clear, and nothing is protected from
  whoever has the machine. Nobody is asked for a PIN yet, and no device that the product makes starts locked.
- **A broker whose lock does not open by itself starts locked** (`BrokerCore/Broker.h`). It reads nothing past the
  lock and draws no key in its place. It takes no session, since what the gate brings is dropped unread, and it
  answers whatever its store or its runtime asks with detail 86, unread. The one thing it serves is desk 8
  (`Encoding/LockDesk.h`): how the lock stands with the kinds of its ways in, and unlocking by a way in of a named
  kind with what a person typed for it, six to 64 bytes, or nothing. What comes of that is tried against the locks of
  that kind alone. For a stand-in's lock the secret is derived from what was typed
  (`Encoding::StandInLockSecretOf`), so that a test and the fixture tool can make a device that starts locked. For the
  kinds 1 and 3 nothing is tried yet and the answer is detail 87, until the process for the chip is there to ask.
  A lock of kind 2 is opened by a security key, as is said further down. A secret that opens none is
  answered with detail 87 and changes nothing. One that opens lets the broker read on from where it stopped, and it
  then starts as it does today, as a device or as a machine that is no device yet. An unlocked or lockless broker
  answers a secret with how its lock stands and tries it against nothing. Unlocked is the broker's memory alone:
  after any new start it is locked again. Only a test and the fixture tool (`--center-pin`) make such a lock so far, of kind 4. Still to come: the broker
  counts no wrong tries (the chip does, for the PIN), and detail 88 is given out by nothing.
  **Before a lock of kind 1 to 3 is made, the desk's request for it carries a PIN or nothing** (finding 19): by
  [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md) neither the runtime nor the screen sees what a chip or
  a security key answered, and a wrong try reaches the chip from this desk alone. A machine whose keys are under a
  lock of another kind than 4 is not given new keys, because the only lock this stage makes is a stand-in's.
- **The other end takes a locked device for what it is** (`BrokerCore/SessionProofs.h`,
  `Encoding/StandingCertificate.h`). A proof of its own, told from a device's by its version, has one link more: the
  machine's keys sign for the working key, the working key for a standing key for 30 days at most, the standing key
  for the session key, each under a hash kind of its own (62 and 63). A device takes it only from a device its log
  accepts under a working key that counts, never from itself, and names the peer `Locked` (`PeerKind` 8), which
  has bounds of its own and may ask the round of sync alone. A standing key that is the device's working key or one of
  its machine's keys is refused (finding 20), or the proof would say nothing a device's proof does not.
- **An unlocked device syncs with a locked one, and believes nothing it states** (`BrokerCore/PeerSessions.h`,
  `BrokerCore/StoreQuestions.h`). A broker lists each of its devices as a `Locked` peer beside the device itself. A
  locked peer's round of sync is handed to the store, any other request ends its connection. The store's round is
  carried to a device over its locked session where it has no other. With every question of a round the broker
  tells the store whether the peer is believed (`ServeSync.isBelieved`), and the store keeps no statement of what a
  peer holds from one that is not: nothing is dropped or left unsent because a locked device said it has it. A
  round that was carried to a locked device, or that ends while the device is here locked, makes nothing fresh and
  ends no told list of what is withheld, whatever the store read. Where a locked device's session came from is not
  kept as the device's address, and a dial to a device that a locked one answers is neither a failure of that
  address nor a sighting. **Nobody is here as a device and as the same device locked**: a locked proof is refused
  while the device has a session as itself, and the locked session ends when the device comes as itself. Each of
  these has a test.
  **One word of a locked device is taken, in one direction** (the review's finding 51). That it vouches for no
  content of a version is a statement and is dropped like the others. But when it is asked for a version's content
  and answers that the version was given up ([ADR-130](ADR-130-old-versions-go-after-a-time.md)), the answer is
  taken: the store that asked notes the version as one without content, beside the later version that came whole and
  signed. Whoever has a locked device can say that of versions it still holds. Where another device kept the
  content it costs none: the same is still asked of every other device, and what one of them kept comes. **If only the
  locked device still held it, it stays away until that device is unlocked**, and for good where it is not, as it would
  if whoever has the device just withheld it. A backup made in between says of such versions that this device held them
  without content, as on any device's word. The next backup after the content came says *held* again; where it does not
  come the word stays in the backups, and a restore counts the version among those without content and not as missing.
  The object's current value is whole in any case. It is left so on purpose, because refusing the answer would stop
  sync with an honest locked device at every version that it did give up. *Not in the backup* (ADR-130), which only a
  backup should answer, does the same and no more from a locked device. What a backup says after such an answer has tests.
- **What a locked device answered is not remembered either** (the review's findings 22 to 24). The broker tells the
  store with each carried answer whether it came from the device itself (`SyncCarried.isBelieved`). A round with an
  answer that did not never says that the log was read to its end, and when it ends, how far the device's lists were
  read and what of them was set aside stand as they stood before that answer. Otherwise a thief leaves a withdrawal
  out of a list, and the device itself is later read from behind it. While a round goes over a locked session, the
  device itself is still looked for at the address book's pace, and a locked answer to a dial moves the next try to
  the device's next address: a copy of a standing key keeps nobody from finding the device.
- **A device that a person unlocked makes a standing key** (`BrokerCore/StandingKey.h`). After each unlocking at
  desk 8 the broker draws a new key, has the working key sign its certificate, and has the store keep both in the
  clear as kept value 15 (`Encoding::StandingKeys`), in the place of the one before. The certificate ends after 30
  days, or with the working key's certificate where that is sooner (finding 21), and a key equal to the working key
  or a machine key is never certified (finding 20). A device that is suspended, removed or not certified since a lift
  makes none, and neither does one whose lock opens by itself, which is never locked. A test shows that another
  device takes a session proved with what the store holds. While the device stays unlocked it makes the next one
  when the last is half over, and one that could make none, because it was suspended or only reads a backup, tries
  again every ten minutes (the review's points 26 and 27). When a lift makes the device draw a new working key, the
  next standing key is kept in the same commit, signed by the new working key: the broker starts again after that,
  locked, and the key it had rests on a working key that counts no more. Here the key is software's; in a chip it
  comes with P36's port.
- **A locked device that kept a standing key receives** (`BrokerCore/Broker.h`, `LockedService`). Its broker reads no
  key. It reads the names beside the lock, the standing key, the time floor, the log, the credentials and the chains,
  and judges them as an unlocked broker does. It takes the standing key only where the log bears it out: the
  certificate is this device's, signed by a working key of it that the log holds and that counts since the last
  lift, for 30 days at most and in force, no key the device has otherwise, and the secrets make the keys it names.
  Whoever writes to the disk writes the names and the key alike, so nothing else ties them. Otherwise the broker is
  as locked as one without a standing key. With it, the broker proves its sessions as a peer of the locked kind,
  dials your devices when its store has a round for them, takes from them the round of sync alone, and tells its
  store that they are believed. It answers its store the five questions that sync asks, each judged by the log, and
  everything else, of the store and of the runtime, with detail 86 as before. It puts nothing on its chain: a commit
  with an item for it is refused. It takes no locked peer itself, tells no addresses, and makes no working key anew.
  When the lock is opened all of that ends, sessions included, and the identity is read from the store again with
  its keys. A test runs two brokers through it, both ways, and one hands the broker forged standing keys.
  When the lock is opened, the part that served while locked gets no turn any more and its standing secret is wiped,
  and it stays in memory until the broker ends: the store may still answer what it asked (finding 28).
- **A device that is here locked is nowhere to send work.** A call for it ends at once as unreachable with detail 86,
  and so does a wait for it (`AwaitDevice`): nobody waits out a deadline to learn that somebody has to unlock it
  first. While it is here locked it does not count as reachable, whatever was heard of it before, so placement
  ranks it as a device that is away. **Not yet**: the workspace does not show such a device as locked, which needs a
  field in what the broker says of your machines and comes with the lock page.
- **An event that a root key signed can be handed in at a locked device**, where that device reads its log, which
  is after it was unlocked once. Of the identity's desk it serves that one ask (`IdentityDesk::ServeLocked`), and
  every other with detail 86: preparing an event says what the device has seen, a suspension is signed by it, and
  the list of devices is for whoever unlocked it. The event is judged by the log and kept by the store, in a commit
  that takes no place on the chain, before the answer goes. A broker that can't tell what became of such a commit
  ends and starts again locked. A device that was never unlocked reads no log and takes nothing.
  **Left as it is until after main** (finding 25, with the review's agreement): a device that locks does not tell the
  other end that its session as a device is over. The session layer ends a connection without a word, so the other
  end refuses the locked proof until that connection has been idle for five minutes. Nobody gains by those minutes.
- **A device that is suspended or removed is told when it comes** (`BrokerCore/NewsCarrier.h`). To a device that
  holds the event, such a device is a peer of a kind of its own, `Told`, when it dials in under its working key or,
  locked, under its standing key, and only then: nobody dials it. Whatever it asks is neither read nor answered. It
  is sent the removal with what that rests on, as key events, or the suspensions that count, each with the
  certificate of the working key that signed it (`PeerSuspension`), after the key events they rest on. Then the
  session is ended. A device that comes again within a minute is told nothing, then within two, and so on up to an
  hour. A device that only reads a backup tells nobody. The room for such sessions is their own: eight connections,
  one for each device.
- **A device that is told locks once** (`BrokerCore/OwnNews.h`). A removal is a key event and is kept as one, locked
  or not: what a device tells is taken one event after the other, as if it were handed in at the desk, and each is
  kept by the store before the next is judged and before the answer goes. A
  suspension is shown to the log the broker holds in memory, which checks it as it checks every suspension, and only
  if it names this device. The certificate that comes with it goes through the book of credentials and is kept by
  the store. The suspension itself is not: it is an item of its signer's chain and reaches a
  store with that chain, which nobody sends a suspended device. **What the log holds and the store does not is that
  one record and nothing else** (findings 29 and 30): the log says "taken" for a name it holds whatever signature
  comes with it later, so anything else held in memory alone would let a device that was taken over have the store
  keep what the next start refuses, and that device would never start again. A suspension that the store was given
  with a signature that is no good is given up at the next start, and is about this device alone.
  So a broker that starts again knows of its
  suspension only once it was told again. A device that a person unlocked then writes the names of the events into
  kept value 16 (`Encoding::NewsLockedFor`, 64 names, the oldest makes way), and when that is durable its broker ends
  with status 4, which starts it again locked. Where the list can't be read or kept it locks all the same. News
  whose name is in the list locks nothing, so the device can be unlocked and stays so. A device whose lock opens by
  itself has nothing to lock with. It takes nothing of a suspension it is told and goes on as a device that has not
  heard: what it signs is held by the cut either way, and one that knew and could not lock would only stop working.
  In this stage that is every device the product makes. A locked device that is told says so and
  stays locked. Tests run each of these with two brokers. **Not yet**: the lock page does not say that the device was
  suspended or removed, or offer to destroy the keys of a removed one. A device that a switch to new root
  keys leaves out is left out here on purpose: the others don't tell it, and when it learns of the switch it says so
  and does not lock. That is looked at again with bringing devices back (ADR-148).
- **A device that a person unlocked locks again, by stopping** (`BrokerCore/Broker.h`, `LauncherCore/Launcher.cpp`).
  Not yet reviewed by the owner or for security. The runtime tells the broker how the seat stands
  (`RuntimeToBroker` `TellSeat`): *taken* when somebody typed, pressed or moved the pointer, at most once a minute,
  and *left* when the person presses *Lock it* on the card of the device. The broker holds the keys, so it keeps the
  time: it ends when it is told that the seat was left, and when nobody told it for a quarter of an hour that the
  seat is taken, so a runtime or a screen that hangs keeps no device open. It ends with status 103
  (`Encoding::STATUS_DEVICE_LOCKS`), as it does when it locks for news of a suspension, and the launcher ends
  everything that runs and starts all of it again, which starts locked. Where a lock opens by itself, or there is
  none, the broker never locks and says so in its answer, and the card offers nothing. Decided while building:
  - **The fallback key typed into the screen's own window counts once, when it is typed**
    ([ADR-158](ADR-158-the-fallback-key-on-paper-and-at-the-screen.md), `RuntimeServiceCore/ScreenFallbackKeys.h`). The runtime
    hears none of those keys, so the screen's word that the key that was asked for is opened is taken as somebody
    being here. An open window alone is not: nobody ends such a sitting for a person who walked away, and it would
    hold the device open. So whoever takes longer than a quarter of an hour to type the eight lines finds the device
    locked and starts again.
  - **The gate and the store are started again too**, unlike *Locking is stopping* above has it. The launcher starts
    every service again when one of them ends (ADR-057), because the others hold the ends of its channels. Neither
    holds a key, so nothing is lost by it.
  - **The quarter of an hour is fixed.** Setting it shorter is not built.
  - **The time is looked at before any call is taken, and at least every five seconds** (finding 37). The clock goes
    on while a machine sleeps and Windows's wait does not, so the first thing the broker hears after waking may be of
    whoever woke the machine. A device whose time is over locks whatever it hears, and it learns within five seconds
    of waking that the time is over. Holding sleep back is still the real answer, and is the port's.
  - **Whatever a person does counts as being there** (finding 38): what an app's view takes and what a question takes
    as much as what the workspace takes. A key that is held down does not (finding 40).
  - **No new standing key is made at the moment of locking.** The one in the store was renewed at half its life, so
    it is good for up to 15 days more, and for less where the working key's certificate ends sooner: the device then
    syncs less long while it is locked (finding 41).
  - **The platform's word that the seat was left** (its own lock screen, sleep, another user) **is not built**, and
    neither is holding sleep back. Both are the port's, with P36.
- **The lock page** (`Views/LockPage.cpp`, `RuntimeServiceCore/LockSeat.h`). Not yet reviewed by the owner or for
  security. When the broker answers what the runtime asks first with detail 86, the runtime shows the lock page and
  nothing else: no task, no device, no name. The page says which ways in the lock has, that a stand-in's lock is a
  test's and protects nothing, and, where no root security key opens the lock, that a forgotten PIN is the end of
  this device. What is typed is kept in a buffer of its own that wipes itself (`Views/TypedSecret.h`), never in a
  text field or a string. The picture and what a screen reader is told have a mark for each letter and no letter.
  A wrong try is said to be one (87), and so is a chip that takes no more (88). The card of the device you sit at
  says at all times that its lock is a test's.
  **What is typed is not wiped everywhere.** It is wiped in the view, in the wish, in the request as the runtime
  writes it and in the broker. It is not wiped in the input the screen's process sends, in the runtime's book of
  calls that wait to be sent, or in the buffers of the channels (ADR-072, what it does not do). All of these end
  with their processes when the device locks. **That is acceptable for a stand-in's lock alone** (finding 39): before
  a lock of kind 1 to 3 is made, these three are wiped once the request has gone and kept out of dumps and the page
  file, and a test searches the processes' memory for the PIN after unlocking.
  **Not yet**: a way in of kind 1 or 3 has no button, and the page says that this version can't ask the chip. The page does not say how long ago the device synced, how long to wait after too many tries, that
  the chip's keys are gone, or that the device was suspended or removed. The workspace of another device does not
  show this one as locked.
- **A lock of kind 2 is opened by a root security key** (`BrokerCore/Broker.h`, `Encoding/DeviceLock.h`). Not yet
  reviewed by the owner or for security, and no real security key has been near it. Such a lock says in its detail
  which root key's security key opens it and names that key's credential for unlocking, by its ID and its public
  key (ADR-146). The detail is bound into the lock, so one that was changed opens nothing. Asked to unlock by this
  kind, a locked broker asks the security key itself, through the process that P36 built: for a secret, under the
  name for unlocking and no other, with the PIN, by the one credential the lock names. The salt it asks with is a
  hash, of a kind of its own (`HashKind` 64), of the identity, the machine's name, the root key and the lock's salt,
  so the secret is this device's and this lock's. Each lock of kind 2 is asked for by itself, in the record's order,
  until one opens, because each has its own salt: with a lock for both root keys, the second key refuses the first
  question and answers the second. **A try begins with the lock after the one that a key last refused** (the
  review's finding 44): the launcher waits longer after every question that no key answered, a refusal is such a
  one, and whoever has the second root key alone would otherwise begin every try with a refusal and be asked for
  their own lock too soon, for good. A try that came too soon asked no key and changes nothing of that.
  A window of Windows's that the person closed counts as a refusal here (finding 50): Windows may have waited in
  it for another key than the one that is plugged in, and a close by mistake costs one refusal at the other lock. An answer is checked against the public key in the lock before its secret is
  tried, and whether the secret is right only the lock says. The request carries nothing that was typed, and what
  comes with it all the same is wiped unread: the PIN is the security key's, and Windows asks for it in its own
  window. The runtime waits 130 seconds for this one call, a little longer than the broker waits for the key, and
  **the broker gives the question up when whoever asked waits no longer**, so that no lock opens for nobody and no
  window of Windows's stays up without an asker. An answer that is read after that moment, as after sleep, opens
  nothing either (finding 45): the deadline is looked at before the answer is. While a key is asked a second request is answered with how the
  lock stands. The lock page has a button for it and says where to look while the key is asked.
  **No device the product makes has such a lock.** A record has stand-in's locks alone or none, so a lock of kind 2
  can't be added to a device of this stage, whose first lock is a stand-in's: tests put a device's keys under one
  with a security key that everybody knows. **Not built: making such a lock at a device.** It follows the first lock
  that is real, of kind 1 or 3, because how that one is made decides how a second way in is added to its record, and
  until then nothing could reach it. **Not tried**: a whole device with the launcher and the screen, which waits for
  the runtime's side of P36, and a real security key (H2). The page does not tell a key that refused from one that
  nobody touched: both are answered with detail 87.
  **Before the first lock of kind 2 is made** (the review of 66b61018, findings 44 and 46 to 49): the credential for
  unlocking is made with `credProtect` level 3 and a key that does not confirm it is refused, because some CTAP 2.0
  keys give the secret without the PIN, and the credential's ID and the salt lie readable in the lock record. One
  question names the credentials of both root keys with a salt for each, and it is tried with two real keys (H2),
  since nobody knows yet whether Windows says at once that a key has not the first credential or keeps its window
  open. A root key that was replaced still opens every device that has its lock, so replacing a stolen one has to
  drop its locks at each device, which a locked device can't do before it is opened. When another way in opens a
  device while a key is asked, the question is given up. Asked too soon, closed and no screen get words of their
  own on the page in place of detail 87 for all. Finding 42 stands for this kind as for every real lock.
- **A store whose keys lie open is left as it was found**: its broker has no lock and writes its keys back open. That
  is the store of a unit test. The fixture tool writes lock records, with a stand-in's lock. This way in has to go
  before a real identity is made.
- **A stand-in for the recovery key's secret and the owner's inbox are taken where the device's keys lie open or its
  own lock has a stand-in's way in** ([below](#what-p61-takes-from-the-lists)), which in this stage is every device.

## What P61 takes from the lists

Package P61. Broker kept values 15 (the standing key and its certificates) and 16 (the news a device has locked
for), `PeerKind` 8 (`Locked`) and 9 (`Told`), the peer request `PeerSuspension` with its answer, at the end of both
lists, `HashKind` 62 to 64 (the standing certificate, a locked session's certificate, what a security key is asked for
a lock), `ServiceDetail` 86 to 88, desk 8, `RuntimeToBroker` 13 (`TellSeat`: lock now, and that somebody is here). The launcher's status 103 says that a
broker ended to lock. `DeviceKeys` becomes version 3.

P36 keeps the port's rows: a key in the chip with an authorization, a lock key, the agreement, and asking a security
key. P61 keeps the lock record, the states, the `Locked` peer and the lock page.

**P61 also changes one sentence of ADR-136.** A stand-in lock of the recovery key may be made or opened only "where
its own device keys lie open in the store". With the lock record nothing lies open, so the condition becomes: only
where the device's own lock is of kind 4. The same holds for the owner's inbox (ADR-076). As built, a lock with any
way in of kind 4 counts, since one such way in protects nothing.

## What the review changed

The findings are in `/review/p61-findings.md` in the project's files, 2026-12-24: twelve, of which five had to be
answered before anything is built. The review found that the standing key itself can sign no change and open no
content, and that the first version failed around it. Nothing was run for the review either.

| Finding | What the first version said | Now |
|---|---|---|
| 1 | The chip counts, so six digits last nineteen years | That the count can't be reset from the disk is point 5 of what has to be tried, with what follows if it can |
| 2 | The PIN is set when the device is added | No secret is written before the lock record, and a device whose keys were open is added anew |
| 3 | What a `Locked` peer gives is signed or named by its hash | Its items are taken and its statements are not believed, with the four places named |
| 4 | A device that learns of its removal destroys its keys | It locks, and offers that to whoever unlocks it |
| 5 | The news of a suspension reaches a locked laptop, which then locks | Your devices tell it; a suspended device can be unlocked, and a lift can be handed in at it |
| 6 | Changing the PIN removes the old key from the chip | An old copy of the disk keeps the old PIN working, and what helps is new keys |
| 7 | A node and a cache device may unlock themselves | No interactive device does, whatever its role |
| 8 | The runtime, the instances and the broker end | The screen's process too; sleep waits; the opened record stays out of the page file and dumps |
| 9 | A million PINs | The bound is for a drawn PIN, well-known ones are refused, and one is offered |
| 10 | A lock for each root key is made when the device is added | It is made at the device, later, and the lock page says while there is none |
| 11 | | The closed lists, for a `Locked` peer and for a locked broker |
| 12 | | The condition for stand-in locks of the recovery key |

The second look, at this version, passed it as a design once four more points were in the text, and they are: the
record's cipher and what happens when it is written again (13), what a lock is bound to before the machine has an
identity (14), a machine whose lock its event does not allow, and a storage node (15), and the session of one message
with a suspended device, locked or not (16). **The code needs a review of its own, and no lock of kind 1 may be relied
on before points 1, 2 and 5 of what has to be tried were tried on a chip.** The lock record is new cryptography, and
the independent expert reads it before a real secret is in one.
