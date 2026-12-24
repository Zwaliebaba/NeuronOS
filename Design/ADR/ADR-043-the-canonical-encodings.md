# ADR-043 — The canonical encodings

**Status:** two of its choices were accepted by the owner on 2026-12-22: that a change carries no time, and that a call
names its token by hash. The rest is not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-22.
Every number and layout here becomes permanent with the first record that leaves a test, so the points under
[What is worth a second look](#what-is-worth-a-second-look) are best read before then.

## Context

[Identity.md](../Identity.md#deferred) and [Objects.md](../Objects.md#deferred) say what a key event, a certificate, a
token, a hosting decision, a change, a manifest and a call have to hold, and leave their formats open. Everything the
services sign, store and send rests on them. AGENTS.md asks for one canonical encoding per type (R21), a ceiling
before every allocation (R16), and a kind in every hash and an algorithm in every key and signature (R28).

## Decision

### How a record is written

- **A record begins with its version**, two bytes, and each kind of record has versions of its own. All began at 1; the
  device's keys and the session's handshake are now at 2. A reader refuses another version before it looks at anything
  else, and that is the outcome *unsupported version*.
- **Numbers are little-endian and nothing is padded.** A list is a count of four bytes and its elements. Keys,
  signatures and values are a length of four bytes and the bytes. A flag is one byte, 0 or 1. What may be absent has
  a flag in front. A choice is one byte, numbered from 1.
- **A value has one spelling.** A list that is a set is in ascending order with nothing twice. A field that another
  one already decides has no flag of its own: a node's place is there because the role is *node*. What could be said
  in two ways is refused in one of them: a lift that accepts up to nothing has to say that it accepts nothing.
- **A name of 32 zero bytes is refused** wherever something has to be named. It is what a field holds that nobody
  filled in.
- **A version's lists are closed.** A kind, a mode, a right or a caveat that version 1 does not list is refused, and
  adding one takes a new version. A record is then written in the lowest version that can say it, so that it keeps one
  spelling. **Algorithms are the exception**: their list is open, any number but zero is read, and whoever uses the
  key says *unsupported version*. The numbers are given where the algorithms are, in `Crypto`: those that sign below 256
  and those that wrap from 256 on, so that no key can be taken for the other sort.
- **The layout and the rules are stated once.** One function template per record is run by a writer and by a reader
  (`Encoding/Layout.h`), so the writer refuses what the reader would refuse.
- **The reader says that a record is well-formed, and nothing more.** Whether an event counts, whether a token is
  narrower than its parent, and whether anything has expired are judged elsewhere, from the log and the clock.

### Names and signatures

- **A thing is named by the hash of its bytes with its kind, and its signatures lie beside it**, in a
  `SignatureRecord`. A name then depends on no signature. ECDSA, which key hardware uses, gives a different signature
  each time, and one signature on a chain covers every item behind it.
- **What has a place on a chain is signed over its link, and anything else over its name.** See
  [The signing chain](#the-signing-chain).
- **A device is named by the hash of the event that added it.** An object is named by the hash of the change that
  created it.
- **Keys that are used together are a key group**: one to four keys of different algorithms, in ascending order. Where
  any one of several is enough, as with the root keys, each is a group. That says both things Identity.md asks for
  without a field for it. A group is named by its hash, which is also what the inception event commits to for the
  fallback key. A wrapping scheme that is itself made of two, as X-Wing is, is one key of one algorithm. A group has no version, because the commitment has to be checkable for as long as the identity exists.
- **Eight kinds of hash are added**, taking the next numbers: key group 9, working-key certificate 10, token 11,
  hosting decision 12, call 13, intent 14, request 15
  and chain link 16.

### The signing chain

A **link** is the hash, as a chain link, of the device (32 bytes), the item's number (eight), the link before it (32,
zero for number 1), the item's kind (one byte) and the item's own name (32). The kind was added by
[ADR-129](ADR-129-a-link-says-what-kind-of-item-it-is.md), which has the table of kinds and the reason. An item's place holds the link before it, a cut and an heir's start name
a link, and the signature on an item with a place is made over its link.

The first form of this ADR had the item's own name in all three. That was wrong, and the thread that writes the calls
between the services found it. Identity.md has every device keep every other's chain, also without the items: a number
and two hashes for each. But which item another one follows stood only in that item's bytes, so such a device had to
take the word of whoever passed the chain on. A stolen device could sign new work numbered 8, show it as what the
signed item 9 follows, and have it stand below a cut at 9. Checking each item's own signature does not help, because
that device holds the key.

With links, a receiver works out each link from the names and kinds alone (`FollowChain`). Another item, order, number or device
gives another link at the end than the one that was signed or that the cut names. Three things follow:

- **An item gives its own link**, from its signer, its place and its name. So a suspension is still accepted by a device
  that holds nothing else of the chain, as Identity.md asks.
- **What an item says of its place is not what puts it there.** An item whose device, number or previous link differ from
  the stretch it is shown in has another link, and so isn't on that chain. Only its signer can make one, and it counts
  for nothing.
- **Which certificate an item was made under is not in the link**, so a device without the item can't tell which working
  key has to cover it. It needs to only when it judges the item, and then it has it.

### Ceilings

A public key has at most 4,096 bytes and a signature 65,536. Whole records have these:

| Record | Ceiling | Record | Ceiling |
|---|---|---|---|
| Key event | 256 KiB | Manifest | 8 MiB, 65,536 chunks |
| Working-key certificate | 32 KiB | Call and answer | 16 MiB |
| Token | 16 KiB | Credentials | 4 MiB, 64 items |
| Hosting decision | 16 KiB | Signature record | 2 MiB |
| Change | 32 KiB | Log position, in any that has one | 256 events |
| Approval, withdrawal | 16 KiB each | Device screen | 256 KiB |
| Export decision, approval of an effect | 16 KiB each | Effect order | 768 KiB, 256 fields |
| Journal entry | 1 MiB, a receipt of 128 KiB | | |

## The records

*Name* is a 32-byte hash that is not zero. *Position* is a list of the names, 0 to 256 in
ascending order, of the key events the signer says it had seen and that whoever judges the item looks for. It never names
the event that added the signer, which is the signer's own name, and is refused if it does.
*Group* is a key group. *Link* is a number of eight bytes and a link's hash, both zero for the place before the first item.
*Signer* is the names of a device and of its working key's certificate. *Place* is an item's number on its signer's
chain and the hash of the link before it, which is zero for number 1. *Delegation* is the name of a token and,
optionally, of a hosting decision. A *time* is eight bytes of nanoseconds since 1970, from 1 to 2^63 - 1. Every record
has its version in front, and the fields follow in this order.

**Key event**: the kind, one byte; what it rests on, 1 to 16 names; what else its signer had seen, 0 to 2,048 names; and what
the table says. Both lists are in ascending order and no name is in both. An inception and a suspension have neither list,
and no bytes for them.

| Kind | Holds |
|---|---|
| 1 Inception | root keys, a list of 1 to 8 groups in the order of their names; fallback commitment, name; recovery key, group; accepted algorithms |
| 2 Add device | role: 1 home, 2 cache, 3 node; for a node its place: 1 on premises, 2 rented; interactive, flag, never of a node; signing group; unwrapping group |
| 3 Suspend device | signer; place; device, name; cut, link |
| 4 Lift suspension | device, name; accepts: 1 nothing, 2 everything, 3 up to a link; reaches, 1 to 64 |
| 5 Remove device | device, name; cut, link; optionally the heir: device, name, and start, link; the suspensions of the device that stay, 0 to 16 names |
| 6 Name an heir | removed device, name; heir, as above |
| 7 Replace root key | removed key, name of its group; added group |
| 8 Switch | fallback group; root keys, as in 1; next commitment, name |
| 9 Lower the time floor | time |
| 10 Accept held work | device, name; the last item accepted, link; reaches, 0 to 64 |
| 11 Set algorithms | accepted algorithms |
| 12 Rotate recovery key | group |

*Accepted algorithms* are two lists of four-byte numbers, for signing and for wrapping. *Reaches* are a list, in the order
of the signers' names, of a signing device, name, and the number up to which its suspensions are reached, eight bytes.

**Working-key certificate**: device, name; position; group; issued, time; expires, time.

**Token**: issuer: 1 device, 2 agent, 3 active object, and name; signer; optionally the delegation the issuer
held; holder, as the issuer; target: 1 object, 2 component, and name; rights, four bytes: read 1, write 2, invoke 4;
caveats; issued, time; expires, time. The caveats are 1 a revoker's name, 2 a budget of eight bytes in microcents, and
3 *nothing sensitive*.

**Hosting decision**: object, host and task, names; signer; position; issued, time; expires, time; given after, 0 to 128
names in ascending order; optionally the approval it rests on, name; optionally the decision it renews, name
([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)).

**Approval** (hash kind 28): task and root key, names; signer; position; issued, time; given after,
0 to 128 names in ascending order; and 1 letting a node host: the host,
name, the objects, 1 to 64 names in ascending order, and expires, time; or 2 marking the task not sensitive, which holds
nothing more.

**Approval**, third kind ([ADR-089](ADR-089-export-decisions-approvals-of-effects-and-amounts.md)): 3 letting money be
spent: who, principal; the kind of effect, one byte; the destination, name; the amount in microcents, eight bytes, never
zero; and expires, time.

**Effect order**, the values of a call to a task's object
([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md)): caller, principal; kind, one byte: 1 sending
data, 2 a booking, 3 a message, 4 a payment; destination and its interface, names; operation, four bytes; the most it
may cost in microcents, eight bytes; the export decision, name; optionally the approval, name, which is there exactly
when the kind is not 1; and the fields, 0 to 256 in ascending order of their numbers, each a number of four bytes and
its bytes. Sending data costs nothing.

**Export decision** (hash kind 38): task and deciding device, names; issued and expires, times, the first before the
second; destination, name; regions, 1 to 64 numbers of four bytes in ascending order, never zero; the interface, name;
and the fields, 0 to 1,024 pairs of operation and field in ascending order. **Export permit**: the decision, name; good
until, time; the regions.

**Approval of an effect** (hash kind 39): task and deciding device, names; issued and expires, times; who, principal;
kind, never 1; destination, name.

**Journal entry**, kept by the deciding device under hash kind 40 of the task and the intent: task, intent and
fingerprint, names; caller, principal; kind; destination, decision and approval, names; reserved, eight bytes; the
intent's end and when it was dispatched, times; step, 1 dispatching or 2 ended; and of an ended one the outcome, its
detail, what was spent, never more than reserved, when it ended, and the receipt. **Spending total** (kept under hash
kind 41): reserved, spent and the count of effects, eight bytes each. **Journal start**: when the device first served
the journal, time; whether the gap was accepted, flag.

**Withdrawal** (hash kind 29): signer; salt, 32 random bytes; 1 the task is sensitive: the task, name; or 2 an object is
stopped: the object and the host, names; and replaces, 0 to 32 names in ascending order. It bears no time
([ADR-086](ADR-086-where-what-you-decide-about-a-task-lives.md)).

**Device screen**, the content of a device's screen object: the open views from front to back, 0 to 1,024, each a task and
an app, names; left and top, four bytes each in two's complement, at most a million either way; width and height, four
bytes each, 1 to 65,536 ([ADR-087](ADR-087-the-workspace-as-merge-objects.md)).

**Change**: signer; place; position; optionally a delegation; optionally an intent, name; and 1 a creation or 2 a write.

- A creation: 1 merge, 2 decided by a device, name, or 3 written by a device, name; object type, four bytes; optionally
  the owning task, name; optionally the app, the component and the interface that make it an active object, names
  ([ADR-096](ADR-096-publishing-an-app.md)).
- A write: object, name; the changes it follows, 1 to 256 names in ascending order; manifest, name.

**Manifest**: object, name; the device and the chain number of the change that made the version; object type, four
bytes; content version, four bytes; and the chunks in order, each as three names: its address, its epoch and its writer.

**App manifest** (hash kind 23): optionally the publisher, name of a key group; the publisher's number for this version,
eight bytes, never zero; the components, 1 to 64 in the order of their first builds' names, each 1 to 4 builds in
ascending order of the version: version of P-code, four bytes, and component, name; and the links, at most 1024 in the
order of importer and interface: importer, index of four bytes; interface, name; exporter, index; 1 fused or 2 splittable.

**App publication**, the content of an app's first chunk: the manifest, as bytes; optionally the publisher's key group and
its signature record, as bytes; and the size of each build in the manifest's order, eight bytes each.

**Call**: interface, name; operation, four bytes; 1 a read, 2 the first send of an intent, with its name
and its end, time, or 3 a retry or 4 a lookup, each with name, end and the device the intent was first sent to, name;
evidence: 1 yours, 2 attested, 3 signed; signer; for a first send, its place; receiver, name; signed, time; time left, eight bytes of nanoseconds; the longest answer, four bytes; the capability, which is an object's name and
optionally a delegation; a list of the capabilities that are passed; the values. A call between two processes of one
machine has other records ([ADR-111](ADR-111-the-calls-between-the-services.md)).

**Answer**: outcome, one byte, as [Failure.md](../Failure.md#outcomes) numbers them; effect: 1 none, 2 done, 3 unknown;
detail, four bytes; whether work is owed, flag; a list of the capabilities that are
passed back; the values.

**Credentials**: a list, in the order of the items' names, of: 1 a certificate, 2 a token, 3 a hosting decision, 4 an
approval or 5 a withdrawal; the record, as bytes; its signature record, as bytes.

**Signature record**: subject, the hash that is signed; a list, in the order of the groups' names, of: the group, name;
and its signatures, each an algorithm and bytes.

Three hashes are not of a whole record. **A link** is [above](#the-signing-chain). **A derived intent** is the hash, as an intent, of the parent intent and the
call's index, eight bytes. **A request's fingerprint** is the hash, as a request, of a version, the interface, the
operation, the evidence, the capability's object, the list of the passed objects, and the values.

## What is worth a second look

These went beyond what the design says, or chose where it left a choice:

- **A key event says what it rests on apart from what else its signer had seen** (ADR-033). The first form had one list,
  the newest events the signer knew, and an event could not be judged before all of them were held. A stolen device
  could then fill the log, and nothing that honest devices signed afterwards could be judged without its flood. Now
  only what an event's authority rests on can keep it waiting, and if that is void the event is void with it.
- **A call and a token carry no position**, because nothing that judges them reads one.
- **An object is created by a change without content.** The creation can't hold content: that is encrypted under an
  epoch, the epoch's record names the object, and the object's name is the creation's hash.
- **A manifest names its version by device and chain number**, because the change names the manifest and the two can't
  hold each other's hash.
- **A change carries no time** *(accepted by the owner, 2026-12-22)*, since nothing about its admission may depend on one
  (R25). The system can't show when a change was made: an app that needs a time stores one itself.
- **A token is named in a call by its hash and travels beside it** *(accepted by the owner, 2026-12-22)*, in a credentials record, only when the receiver may
  not have it. This settles the question Identity.md left to the call's encoding. A receiver without it answers
  *rejected*, with nothing done, and the call is sent again with it.
- **The time left is in the call between machines.** Between two processes it is in the IPC's framing, which fills it in
  when it sends.
- **An answer carries no evidence yet**, because the first stage runs nothing on untrusted compute. Evidence comes with
  version 2 of the answer.
- **A retry may cite a renewed token**, so a request's fingerprint covers the objects and not the tokens.
- **Setting the accepted algorithms, accepting held work and rotating the recovery key are key events.** The text of
  Identity.md and Objects.md needs them, and the table of events there did not list them.

## How it was tested

- **Against a second writer.** `Build/EncodingSamples.py` shares no code with `Encoding/`. It writes samples, at least
  one of every record and every kind of key event, and the names of those that have one from Python's `hashlib`. It
  works out a chain's links too. `EncodingTests` builds the same values in C++ and gets the same bytes and names, both
  ways.
- **The rules are broken one at a time**, by values the writer has to refuse. On most samples, every shorter length, a byte too many, another version, and
  three changes of every byte are tried: whatever is still accepted is written back as the same bytes.
- **A chain is forged** in `SigningChainTests`: an item is exchanged, left out, added, moved, or shown on another
  device's chain, and no such chain ends at the signed link.
- **`Fuzz/EncodingFuzz` runs every reader**, chosen by an input's first byte, from the same samples.
- **In the container**: the suite under g++ 13.3 with AddressSanitizer and UndefinedBehaviorSanitizer, under g++ and
  clang 23.1.7 at `-O2`, and the target under clang's libFuzzer: 4.1 million inputs
  in 46 seconds from the 37 samples, clean.
- **Four faults were planted, one at a time, for up to 25 seconds each**: a flag of any value read as absent, a
  record that may run on, an answer whose effect is not held against its outcome, and names in any order. The first
  three were found. The fourth was not, and can't be: the writer shares the rule, so it gives back what the reader let
  through. Rules like that one are held by `EncodingTests`, which breaks them one at a time.
- The first run of the suite found a fault in the writer: an outcome numbered 257 was cut down to one byte and written
  as *done*.

MSVC builds it in CI only, where its suite also runs on ARM64 ([ADR-139](ADR-139-arm64-is-built-and-run.md)).

## What this forecloses

- **The layouts and the eight kinds.** From the first record that is kept, a change is a new version.
- **More than 65,536 chunks in one version**, until manifests have a second version or a second level.
- **Two keys of one algorithm in one group.** Where either is enough they are two groups.
- **Naming a machine that is not in the key-event log** as a call's receiver. How such a machine is named is open.
