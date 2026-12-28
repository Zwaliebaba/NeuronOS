# ADR-062 — What object stores say to each other

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.

## Context

[Objects.md](../Objects.md#sync) says that devices sync peer to peer: they compare what each holds, send what is
missing, and fetch chunks by hash. [ADR-111](ADR-111-the-calls-between-the-services.md) gives the object store two
calls for it, *carry sync* and *serve sync*, with a message of up to 8 MiB that only stores read, and in a recovery the
broker ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md)). This record says what is in that message.
[ADR-063](ADR-063-how-a-sync-round-runs.md) says when a store asks, and what it keeps of an answer.

What matters most is that stores end up the same after any loss, repetition, reordering, cut link or crash.

## Decision

### A store only asks, and every question can be asked twice

**No message tells a store to take anything.** A store asks another what it holds, and fetches what it lacks. Each
question is answered from what the answerer holds and changes nothing there, so a question that is lost, repeated or
late does no harm, and neither end keeps any state of a conversation. A device that has something new begins a round
with the others, and what it states of itself in that round is how they learn that there is something to ask for.

The alternative was to push changes to the other device. A push has to be acknowledged, kept until it is, and told
apart from its own repetition. All of that is state that a crash can leave half done.

### The five questions

A message is a version, two bytes, then which question or answer it is, one byte, then its body, in the layouts of
[ADR-043](ADR-043-the-canonical-encodings.md). A name is 32 bytes. A list has its count in four bytes.

| | Question | Answer |
|---|---|---|
| 1 | **List records**: key events or credentials; how many to pass over; the name before that place, if any | where the names begin; up to 4096 names in the order the answerer holds them; whether that was all |
| 2 | **Fetch records**: which list; 1 to 64 names | those it holds, each with its kind, its bytes and its signatures |
| 3 | **Compare chains**: a digest of the asker's key events and one of its credentials; a statement for each signing chain it holds, which since version 2 ends with up to 16 spans of numbers inside which the asker vouches for no content ([ADR-130](ADR-130-old-versions-go-after-a-time.md)) | stretches of chains that the asker lacks; whether that was all |
| 4 | **Fetch changes**: 1 to 128 names | those it holds, as change records; since version 3, then the versions those changes came after that stood long on the answerer (ADR-130), no more of them than changes |
| 5 | **Fetch items**: 1 to 64 pieces, each the change that leads to it, whether it is a manifest, a chunk, a component or an epoch's record (ADR-072), its name, and an offset | pieces of at most 2 MiB, each with the size of its whole item; since version 2, then the changes among those asked by whose content the answerer gave up, each with the later version that stands for it; since version 3, then the changes asked by whose versions stood long on the answerer; since version 5, then the changes asked by of which the backup that answers in a lost device's place lacks a chunk (ADR-083, ADR-130) |
| 6 | **Ask stood** (since version 4, ADR-130): an object and 1 to 1,024 of its versions, in ascending order | for each version asked about, in that order: *not known*, *stood long* or *did not stand long* |

An answerer fills an answer up to 4 MiB and stops. What is left out is asked for again.

**The two lists only grow and never change at a place they have**, so an asker reads on from where it stopped. If the
name before that place is not the one it was told, the answerer is not the store it was, and answers from the
beginning. The asker remembers its place in memory only, and reads from the beginning after a restart. That costs names
and no records, since it fetches only what it lacks.

**An item is asked for by the change that leads to it.** The answerer checks that the change it holds names that
manifest, or that the manifest names that chunk. So it gives out nothing that the asker did not already have a signed
reason to want, and it can name the object the bytes belong to, which the identity broker's egress check goes by.

### What a store states of a chain

For each device's signing chain, the asker states places on the line it follows: the end, then one, two, four, eight
back and so on. For each place it gives the number, the link, and **a digest of the items it has stored up to there**:
how many, and their names folded together bit by bit. An item is stored when the change is there with its manifest and
chunks. A link alone does not count, and **a key event on a chain does not count either**: which key events a store
keeps is for the rules to say, and two stores of one owner may keep different ones for a while
([ADR-033](ADR-033-frontiers-in-layers.md)). If they counted, such stores would differ at that place for as long as
that lasts, and offer each other the same stretch in every round.

- **Two stores that state the same digest at a place they share hold the same items up to it.** The answerer sends
  what follows the highest such place. Above it, the asker may hold a link without what stands behind it, and is sent
  the stretch again so that it can fetch the item.
- **A count alone would not do.** Two stores can each hold seven of a chain's eight items and lack different ones.
- The asker also states the ends of **other branches** it holds, where a device signed two items with one number, and
  a link **from** which it wants the answerer to go on, because it has been through everything before that in this
  round. Without that, a store that holds an item far down a long chain which the answerer lacks would be offered the
  same stretch each time and never reach what lies beyond.
- Credentials are certificates, tokens, hosting decisions, and since
  [ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md) approvals and what withdraws them.
- The digests of key events and credentials decide nothing. A difference only tells the answerer that the asker may
  have something for it.

**A statement is made only from what is durable at the asker**, because the answerer tells apps by it what is safe on
that device ([ADR-063](ADR-063-how-a-sync-round-runs.md#which-devices-hold-a-change)).

### A stretch ends where the device signed

A stretch is a device, the link it starts after, up to 1024 items in order, each with the kind that is in its link and
with whether the answerer gives the item ([ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md); at first: a change, a key
event, or neither), and **the signatures over its last link**. The answerer cuts a stretch at the last link within
reach whose signatures it holds. A link is the hash of the item, its kind, its number and the link before it, so signatures over
the last one vouch for every item of the stretch.

The folding together of names is not a signature and proves nothing to anyone. It is only ever compared with the
receiver's own, to find out where to begin.

### Limits

Every count and size in a message has a ceiling, which the reader refuses above (R16): 1024 chains and 64 places in a
statement, 8 other branches, 1024 stretches, 1024 items in a stretch, 256 KiB for a key event or credential, 32 KiB for
a change. `Build/SyncSamples.py` is a second writer of every message, and `Fuzz/SyncFuzz` runs both readers.

## What this asks of the identity broker

- **A device signs a link at least every 1024 items of its chain**, and commits the signatures. A longer run without
  one can't be carried.
- *Take chain* is asked with a stretch that starts at any link the store holds, and again for a stretch it was asked
  before. *Take key events* and *take credentials* may show a record a second time.
- *Carry sync* to this device itself, or to one the broker does not know, is refused and not sent round.
- **A device commits a suspension as the last link of its commit**, so it is signed over its own link. The store
  keeps that signature for as long as it holds the event, also when later links are signed, and passes it on with
  the event. A suspension is therefore always shown to the broker with its signature.

## Not decided here

- What a node is sent is in [ADR-118](ADR-118-what-a-node-is-sent-by-sync.md): every link, and the items of what
  is placed on it. The digests above count only what the two devices share.
- Large content is cut into chunks before it is stored ([ADR-081](ADR-081-how-large-content-is-cut.md)), and the
  messages carry items in pieces.
- A later version of these messages. A store that is asked in a version it does not know answers *unsupported
  version*, and the asker then waits a minute and asks again. The messages are at version 5 since ADR-130. No device
  ran an earlier version beside it, so a build reads version 5 alone.
