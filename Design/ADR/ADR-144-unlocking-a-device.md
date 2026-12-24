# ADR-144 — Unlocking a device

**Status:** design only, and not yet reviewed for attacks. The owner asked for it on 2026-12-24 and chose what a locked
device may still do (D20 in the build plan): it receives and stores what is encrypted, and reads nothing and runs
nothing. Everything else here is a proposal of this ADR. **Nothing is built, nothing was run on a TPM, and no part of
it may be built before the attack review.** Package P61 builds it.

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
| The device learns that it was suspended or removed | Below |

**A device nobody sits at unlocks itself**, as the design says of a node
([Identity.md](../Identity.md#principals)). This ADR proposes to narrow that: **only a node and a cache device may,
and a home device never does.** A home device holds every key of yours and hands keys to the others
(ADR-072). One that opened itself would be the one machine whose theft gives everything away, and it would stand in
a house, not in a datacenter. So a home device has a screen, and somebody types its PIN after it starts. This is asked
of the owner, since it rules out a home server without a screen.

### What the secret opens

The device's secrets are kept as one sealed record, the **lock record**, in place of the open one
(`Encoding/DeviceKeys.h`, sealing *Locked*, 2). Sealed in it are:

- the secrets of the working key, and of every key or half of a key that the device holds in software: today all of
  them, after P36 the ML-KEM half beside the unwrapping key and what the hedging and keeping keys are derived from
  (ADR-072, [ADR-073](ADR-073-what-the-runtime-service-seals.md));
- **the authorization of the two keys in the chip**: 32 random bytes that each use of the signing key and the
  unwrapping key has to show. P36 makes the two keys with it. It is no PIN: nobody types it and nobody can guess it;
- the identity, the device and the certificate's name once more. They also stand in the clear, because a locked
  broker judges the log by them. After unlocking the two copies are compared, and a difference is a refusal.

The record is sealed with ChaCha20-Poly1305 under one random **record key**, and the record key is locked once for
each **way in**. A lock is built as a lock of the recovery key is
([ADR-136](ADR-136-the-locked-recovery-key.md)): a kind, a salt, and the record key sealed under HKDF of a secret,
bound to a label of its own, the identity, the device, the kind and the salt. A secret is tried only against locks of
the kind it is said to be.

| Kind | The secret | Who limits guessing |
|---|---|---|
| **1, PIN and chip** | What the chip's **lock key** agrees with a fixed point that the lock holds. The lock key is a P-256 key made in the chip for this lock alone, and its authorization is derived from your PIN | The TPM. Windows sets it to lock after 32 wrong tries and to forget one every 10 minutes |
| **2, security key after PIN** | What a root security key gives, only after its PIN, for a hash of a label of this use, the identity, the device, the root key and the salt | The security key: a few tries, then it locks itself |
| **3, by itself** | What a lock key without any authorization agrees. For a node and a cache device alone | Nobody. It ties the record to the machine and to nothing else |
| **4, stand-in** | Bytes that a test or the fixture tool made up | Nobody. The screen of such a device says at all times that its lock is a test's |

- **The PIN is yours for this device, has at least six digits, and may be any text.** It is not the PIN of a security
  key and not your Windows sign-in. At six digits and Windows's setting, trying every PIN takes about nineteen years
  of the machine standing switched on. At four it takes ten weeks, so four is refused.
- **The PIN opens nothing by arithmetic.** Without the chip there is nothing to try a guess against: the lock's key
  comes out of the chip, and the chip counts. A copy of the disk is worth nothing without the machine.
- **Changing the PIN makes a new lock key and a new lock of kind 1**, and removes the old key from the chip. The two
  device keys and the log are untouched. That is why the PIN is not the authorization of the device keys themselves:
  those are named in a root-signed event, and whether a chip key's authorization can be changed through Windows is
  not known.
- **A forgotten PIN is set anew with a root security key.** A lock of kind 2 for each root key is made when the
  device is added, which is a moment the root key is in your hand anyway. It gives whoever has a root key and its PIN
  nothing they lack: they can add a device of their own and unlock the recovery key already
  ([Identity.md](../Identity.md#principals)). Where a device has no such lock, a forgotten PIN means removing the
  device and adding it again, and what only it held is lost.
- **A security key's secret for this is never its secret for the recovery key.** The label that is hashed, the hash's
  kind and the label of the key derivation are all different, a broker tries a secret only as what the desk said it
  is, and neither is ever asked for together with a signature (ADR-136, D13).
- **A working key is not made anew at each unlock.** A device has room for 64 certificates and none makes way
  ([ADR-076](ADR-076-the-owners-door.md), what the attack review changed), so the working key stays as it is and is
  opened from the record. This settles one half of *Working keys* in
  [Identity.md](../Identity.md#deferred): unlocking is no reason for a new one.

Unlocking is one ask at a desk of its own (desk 8, by the owner's door of ADR-076): the kind and what was typed, or
what the security key gave. The broker asks the chip once, opens the record, and wipes the PIN. It keeps the chip
keys' authorization and the opened secrets in memory until the device locks. A wrong PIN is answered as such (detail
279), a chip that takes no more tries as that (280), and the screen says how long to wait.

### Locking is stopping

**When a device locks, the runtime, every instance and the broker end, and the launcher starts the runtime and the
broker again**, as it does when one of them ends by itself
([ADR-057](ADR-057-what-is-started-again.md)). They start locked, as at any start.

- **A process that has ended holds no key.** Wiping in place would have to reach every buffer that ever carried a
  key, and the buffers of the IPC are not wiped today (ADR-072, what it does not do).
- **Nothing new has to be designed for work that was running.** For an instance, a call being served and an intent
  half sent, locking is the installation stopping, and what that does to each is decided and tested
  ([Failure.md](../Failure.md#intents-and-safe-retries), ADR-057). A caller on another device gets *timed out*, and
  its retry is safe.
- The network gate and the object store hold no key and stay.

### What a locked device is to the others

At each unlock the broker makes a **standing key**, and the working key signs a **standing certificate** for it: the
device, the name of the working key's certificate, the standing key, and from when until when, at most **30 days**.
It is kept in the clear beside the lock record, with the working key's certificate and its signatures. Where there is
a chip the standing key is made in it, without authorization, so that it can't be copied. Like a session's
certificate it is no item on the signing chain and not in the log.

A locked broker draws a session key as always, and the standing key signs a certificate for it, of a kind of its own.
A receiver checks the working key's certificate exactly as ADR-074 does, so a device that is suspended, removed or not
certified anew since a lift gets no session. Then it checks the two certificates above, and the peer is of the kind
**`Locked`**, named by its device ([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)). No code that
asks "which device signed this" is handed a `Locked` peer.

| A `Locked` peer | |
|---|---|
| **Is sent** | Your key-event log, the signing chains, and by sync what the device would be sent unlocked: sealed chunks, signed records, epoch records with their wraps |
| **Gives** | The same, from its store. All of it is signed or named by its hash, and a receiver judges it as from anyone |
| **Is never** | Counted for freshness. Asked or answered a call. Handed a key (ADR-072, `PeerKeyAsk`). Sent anything that leaves through the egress check for a device |

**What the standing key can do is all that a thief has without your PIN.** It signs session certificates of that one
kind and nothing else: its certificate has a hash kind that no rule for a change, a call, a token or a key event
accepts. With the machine in hand a thief can therefore keep receiving what your devices would have sent it. They
can't open any of it, sign anything that counts, suspend a device or approve anything.

- **A device that locked while a suspension was on its way learns of it.** Key events need no key to check, and a
  suspension is always accepted. So the news reaches a laptop in its bag.
- **A device that learns of its own removal destroys its lock record and its lock key.** Only an honest device does,
  and for one that was sold or given away it is the right end.
- **A locked device that is not unlocked for 30 days stops receiving**, until you unlock it. This bounds what a
  standing key is worth to whoever copied one from a disk, and how long a stolen device that you never noticed goes on
  collecting.
- **Receiving costs nothing that removing a device doesn't already cost.** Until a device is removed, every new epoch
  is wrapped for it, and ciphertext is not secret ([Identity.md](../Identity.md#held-for-review)). A thief who gets
  the PIN later reads what was written until the removal, whether the device went on receiving or not.

### What a locked device does and doesn't do

| It still | It doesn't |
|---|---|
| Takes key events and judges the log | Sign anything on its chain: no change, no call, no suspension, no token, no backup manifest |
| Takes and keeps what sync brings, and gives what it holds | Open a wrap, a chunk or one of its own sealed records |
| Shows the lock page, and how long ago it synced | Start an instance, serve a call, decide a write for an object it decides |
| Keeps its time floor | Renew a token, a hosting decision or an export decision it issued |

- **A call to a locked device is never sent.** There is no session of the kind `Device` to send it on, so it ends
  *unreachable*, and a write to an object the device decides ends *not committed*
  ([Failure.md](../Failure.md#outcomes)), each with a detail that says the device is locked (278). The workspace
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
([ADR-140](ADR-140-where-your-devices-are.md)), and the names of started programs (ADR-073). **This list is read from
the ADRs and not from the code.** P61 begins by making it from a store, with a test that fails when something new
appears in the clear. Sealing more of it under a key from the lock record is possible and is a later decision.

## What it rests on, and has not been tried

1. **A key in the chip that needs an authorization we hand over without a window of Windows's.** Microsoft's
   documents say that a key of the Platform Crypto Provider can require one and that the chip then counts guesses.
   Which property sets it, and whether it can be given silently, was not found there.
2. **The agreed secret comes out of the chip as it is.** ADR-105 needs the same for unwrapping.
3. **Windows's own limit for an ordinary account.** Beside the chip's count, Windows stops an account that is no
   administrator after 4 wrong authorizations in 8 hours, by default. If that holds for our keys, four slips of the
   finger lock a device for a working day, also for the right PIN. Then the lock page must count and warn, or the
   limit has to be reached another way.
4. **The confined broker reaches the chip at all** (open in P36).

All four are questions for the script that already tries the chip (`Build/TryKeyChip.py`, H2), on the owner's machine.
**If the first fails, kind 1 falls, and the owner is asked again**: what is left is unlocking with a security key each
time, or leaving the lock to Windows.

The numbers about the TPM are from *TPM fundamentals*, *Manage TPM lockout* and *TPM Group Policy settings* in
Microsoft's documentation, read on 2026-12-24. Nineteen years is a million PINs at 144 tries a day.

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
- **A node or a cache device that is stolen works for whoever holds it**, until you suspend it. It unlocks itself. A
  node holds only what was placed on it and a cache only what it keeps, which is why a home device may not.
- **Somebody who tampers with the machine and gives it back** can have it record your PIN. The platform is trusted
  ([Platform.md](../Platform.md#what-is-trusted)), and so are other programs under your account while the device is
  unlocked.
- **Wrong PINs lock the chip for everything on the machine**, Windows's own PIN included, for ten minutes at a time.
  A thief can do that, and so can a child.
- **No other device can tell that this one has a lock.** A device says so itself, and a stolen key says what it
  likes. Proving it takes the chip's attestation, which is not designed (ADR-105).
- **What the store shows**, above.
- **A virtual machine's chip is its host's software** (ADR-105). The lock holds against the disk and not against the
  host.

## What this forecloses

- A home device without a screen, if the owner agrees.
- A device that works for you while you are away from it. What must go on runs on a node.
- Reading the lock state from the log, in any rule.

## How it is to be checked

- **An attack review before any code**, as for the device lifecycle and the recovery key. It looks first at the
  standing key and the `Locked` peer, at what a locked broker reads before it knows who signed, and at the lock
  record put back to an older one.
- In CI, with locks of kind 4: every row of the two tables above between whole installations; that after a lock no
  process holds the working key (the system test reads the processes' memory as it reads the stores for content in
  the clear); power failing at every step of unlocking, locking and changing the PIN; and a known-answer sample of the
  lock record from a second writer.
- On the owner's machine: the four points above, then kinds 1 and 3 on its chip, and kind 2 once there are security
  keys.

## What P61 takes from the lists

Package P61. Broker kept value 15 (the standing key and its certificates), `PeerKind` 8 (`Locked`), `HashKind` 62 to
64 (the standing certificate, a locked session's certificate, what a security key is asked for a lock), `ServiceDetail`
278 to 280, desk 8, `RuntimeToBroker` 13 (lock now). `DeviceKeys` becomes version 3.

P36 keeps the port's rows: a key in the chip with an authorization, a lock key, the agreement, and asking a security
key. P61 keeps the lock record, the states, the `Locked` peer and the lock page.
