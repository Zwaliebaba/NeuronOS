# ADR-129 — A link of a signing chain says what kind of item it is

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P48). It changes the link of [ADR-043](ADR-043-the-canonical-encodings.md#the-signing-chain), what a store
says of a stretch in [ADR-062](ADR-062-what-object-stores-say-to-each-other.md) and
[ADR-063](ADR-063-how-a-sync-round-runs.md), where an heir starts in
[ADR-077](ADR-077-who-decides-after-a-removal.md), and the records of a backup in
[ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md). Every signature on an item that has a place rests on
the function this changes, so "Review security of device changes" reads it before it is merged.

## Context

An heir starts at the last link of the removed device's chain up to which its own store holds the item of every link
(ADR-077). The store walked the chain from link 1 and stopped at the first item it lacked. Three kinds of item are
lacked by every other store, by design:

| Item | Which store lacks it | When the first one comes |
|---|---|---|
| The manifest of a backup (ADR-083) | every other one | a minute after the broker of a home device with a named node starts |
| The first send of an intent | every other one | the first write to an object on another device |
| A grant of a key | every one but its writer's and its reader's | the first time a key is handed on |

A store could not tell any of them from a change it lacks. So the heir got nothing that the removed device wrote after
the first such link of its life. After a total loss the new device is the heir of the lost ones, and what those had
decided would have come back to be read and been held from then on.

## Decision

### The kind is in the link

**A link is the hash, as a chain link, of the device (32 bytes), the item's number (eight), the link before it (32,
zero for number 1), the item's kind (one byte) and the item's own name (32).**

| Kind | Item |
|---|---|
| 1 | a change |
| 2 | a key event (only a suspension has a place) |
| 3 | the record of a key epoch |
| 4 | a grant of an epoch's key |
| 5 | a call that the device sent |
| 6 | the manifest of a backup |

The next free number is 7, and anything new that takes a place on a chain takes it from this table. No kind of hash was
added: a link is still a `ChainLink`.

- **A record has one kind, so an item still gives its own link.** Whoever holds the record knows what it is by its
  type, and whoever holds only names and kinds can work a chain out (`Encoding::FollowChain`).
- **The kind is never taken from what a sender says where the record is there.** A change, a key event, an epoch's
  record, a grant, a call and a manifest each bring their own place, and the code that works out their link names the
  kind itself. `Encoding::LinkOf` and `FollowChain` have no default for it, so a place that forgets it does not
  compile. A backup's head names a manifest by what a head is, and one that says another kind does not read.
- **Where only the link is there, the kind is what was signed.** A stretch of a chain and a bare link carry the kind
  beside the name. A wrong one gives another link, which nobody signed.
- **A kind that is not in the table is no link.** The readers refuse 0 and 7 upwards as an unknown number.
- **A new kind has to reach every device before any device writes one.** A build that does not know kind 7 refuses
  the whole stretch, commit or backup record that holds it. For that device the writer's chain stops below the first
  such link, later changes and later suspensions included, until it runs a build that knows the kind. Whoever adds a
  kind updates all devices and nodes first.

### An heir's start passes over every kind but a change that its store lacks

Only changes stand in an object's order. So nothing that arrives later can come before the heir's first write if the
heir holds every *change* up to its start, which is the reason ADR-077 gives. The store's answer to *read held
through* now ends at the first link of kind change whose change it lacks, and at nothing else.

- **A device can't hide a change by calling it something else.** Signed as a call, the change has another link. The
  heir starts above that link, and the change has no place on the chain afterwards: its own link is not the one at
  that number. The store refuses it from its own broker (the chain moved), and from another store it is a second entry
  at a number, which the chain's one line does not hold.
- **A link of kind change that nobody can show still ends the start.** Only the removed device can cause that, and only
  for what it wrote later. The way out is the one there was: a new heir is named once the change is shown, or the owner
  accepts that what stands above is held.
- **A suspension that was dropped as spent no longer ends a start.** It is a link of kind key event, whether the event
  is held or not. ADR-077 listed this as open together with the first send of an intent.

### One store tells another the kind, and beside it whether it gives the item

A stretch item is a name, the kind in the link, and **whether the answerer gives the item**: a change that it holds
and may send to the asker, or a key event it holds. Before, the word *neither* meant both "no store keeps this" and "I
do not give it", also for a change that a node may not have. Those are different things now.

- **A sync answer that lies about a kind breaks the signature over the stretch.** The asker works the links out with
  the kinds it was told and holds the last against the signature. Before, it could not tell.
- **An answerer can still say that it does not give a change it holds.** That is withholding, as before: the asker keeps
  the link, counts as lacking the change, and takes it from any store that gives it.

### What this shows a storage node

A node is sent every link of a chain and only the items it may have
([ADR-118](ADR-118-what-a-node-is-sent-by-sync.md)). It was told of a link it gets no item for that it is "a link and
no more". Now it is told the kind, because without it the node cannot work the chain out or check its signature.

**So a node learns, for each link of every device of the household, whether it is a change, a suspension, an epoch's
record, a grant, a sent call or a backup, and in which order they came.** It learns no name of an object, no content
and no time beyond when it was sent the link. It could count links before; it can now count each kind: how often a
device wrote to objects the node does not host, how often it called another device, handed a key on, or backed up. A
node that keeps the times of its rounds has a coarse record of what kind of activity each device had and when.

This follows from the kind being in the link and is not avoidable beside it. The alternative that hides it, a kind
beside the link, is the one that lets a node or a stolen device call a change a call (see below). It should be told to
the owner with what ADR-118 already owes him: a node receives every token and hosting decision.

### A backup uses the same kinds

A stretch of a chain in a backup names each item with its kind and with whether the device's store held the item when
the backup was made. The three numbers a backup had for "what stands behind a link" are gone. A restore works the
links out with the kinds and holds the last against the signature, so a backup that says a wrong kind gives a chain
nobody signed, and the node that hands it over gains nothing. The manifest's own link is of kind 6, by what it is.

### The formats change in place

Nothing real is stored yet, so the encodings keep version 1. The entry of a store for a bare link, the calls between
broker and store that carry a link or a stretch, the stretch between stores, and the stretch and the head of a backup
each gained the kind.

**A store or a backup that was written before does not open, and is not misread.** A bare link from before is one byte
short and does not read. A chain of changes alone reads, but every signature in it is over a link from before, which
no chain has now: the store refuses the first of them and ends with the status for a store this build can't take,
having changed nothing. A stretch and a head of a backup from before do not read either.

## Alternatives not taken

- **Manifests off the chain, or kept by stores.** It leaves the other two rows. And a manifest has to be on the chain,
  because a cut has to end it (ADR-083).
- **Stores keep the items.** Every home device would keep and sync every call that any device ever sent, contents
  included, and nothing could ever drop one.
- **The kind beside the link and not in it.** A stolen device or a node could then call a change a call, and the heir
  would start above work it never saw.
- **Refusing, from a store's own broker, a bare link of a kind that brings its record.** The broker never sends one,
  and its store trusts it for more than this. It would only have kept tests from making such a link.

## What this leaves open

- **An heir still has to hold every change of the removed device up to its start.** A home device that was offline
  while the removed one wrote starts below what it missed, as before.
- **What a node can count is more than before** (above). Nothing was done to blur it.
- **A change that its device signed as another kind is lost to everybody,** its writer included: no store takes it on
  that chain. Only its signer can do that, to its own work.
- **The broker's stand-in for the store in `BrokerCoreTests` answers *read held through* by a number the test sets.**
  The rule itself is tested against the real store.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer; none of it was built by MSVC before CI.

- A test for each row of the table, in `ObjectStoreCoreTests`: an heir's start passes over a sent call
  (`AnHeirsStartPassesOverACallThatTheRemovedDeviceSent`), and over a grant, a backup's manifest and an epoch's record
  (`AnHeirsStartPassesOverAKeyGrantAndABackupManifest`). The first was written before the change and failed then, as
  predicted. The others could not be written before, because they name kinds; before the change all three were the
  same thing to the store, a link whose item it lacks.
- `AChangeThatWasSignedAsACallNeverCounts`: the heir starts above the link, the change is then shown and refused, and
  the object's head is unchanged. `AnHeirsStartEndsAtAChangeThatNobodyShows`.
- `SyncTrustTests.AnItemSaidToBeOfAnotherKindBreaksTheSignature`: a stretch whose change is said to be a call is not
  kept and does not reach the broker; told the truth, the stores agree.
- `AStoreFromBeforeTheKindWasInTheLinkDoesNotOpen`; in `EncodingTests`, `ALinkSaysWhatKindOfItemItIs` and
  `ABackupsHeadNamesAManifestAndNothingElse`. The second writer in Python (`Build/EncodingSamples.py`,
  `ServiceCallSamples.py`, `SyncSamples.py`) writes the kinds, and the fuzz seeds are made from it.
- `HeirTests.AnHeirGoesOnAfterACallABackupAndAGrantOfTheRemovedDevice`: the broker works the chain out with the kinds,
  the heir starts at its end, and its next write follows the removed device's last.
- `SystemTests`, `RecoveryTests.EverythingComesBackFromOneRootKeyAndTheNodes`, with whole installations: after the
  recovery the lost center is removed with the new device as its heir. The heir's start is the link of the center's
  backup manifest, the last of its chain. The lost edge is removed too, and the new device then writes the object the
  center decided, after the center's last write. In that run the center's last write stands below its manifest, so the
  write shows that the heir writes on, and the start shows that the manifest did not end it.
