# ADR-131 — How a storage node and a device are introduced, and what you write down for the worst day

**Status:** accepted for the introduction, which is built (package P58, first half; "What is built" at the end). The
numbers you write down are built as well (its second half), but for the pages that show them. **That there are three of
them, 65 characters in all, is the owner's decision**, 2026-12-24. The rest is not yet reviewed by the owner. Taken
while carrying out the build plan the owner asked for, 2026-12-24 (package P50). Changed after a first attack review of
the text (findings 1 to 10 of `/review/p50-findings.md`), which cleared it to be built. The code is reviewed again
before it is merged.

## Context

A storage node serves the machines on its list, each named by its whole signing keys
([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md)). A home device backs up to the nodes in its book, each named
by its whole keys and its address ([ADR-083](ADR-083-the-backup-and-coming-back-from-total-loss.md)). So somebody has to
bring the node's keys to the device, and the device's keys and its identity's name to the node. Written out that is
65 to 195 characters each time. Nobody types that, and nothing said how else.

Coming back from total loss has the same gap. Design/Identity.md says you need to know "the address and the key of each
storage node", and the request to begin takes the name of your identity as well. That is three long numbers from a
piece of paper, on the day your house burned down.

The two are different problems. **At an introduction both machines are there and can show you something. After a fire only
one side is there, and whatever proves the other has to be on paper.** So the first can use short numbers that live for
five minutes, and the second can't.

## Decision

### An introduction is a pairing by a code

It is the exchange of [ADR-076](ADR-076-the-owners-door.md), "Pairing by code": a commitment, a challenge, an opening, a
code of six digits, and a second number back. The node takes the approving side, and the device the joining side, because
the device is the one that has to know an address anyway and the one that dials.

1. **At the node** you choose *Serve a device*. It shows **a number of eight digits**, for five minutes.
2. **At the device** you choose *Add a storage node*, say whether it is for the backup or the checkpoint, and type the
   node's address and that number. The device shows **a code of six digits**.
3. **At the node** you type the code. When it matches, the node shows what asked, for which use and for which identity,
   and you say how much room it gets. Only that puts the device on the node's list. **Once its store has kept the list**,
   the node shows **a second number of six digits**. If the store fails, it shows none.
4. **At the device** you type it. Only that puts the node in the device's book. The device says *added* **once its book is
   kept**, and the first backup begins.

What differs from a machine that joins:

- **The commitment is to other things**: the device's signing keys, the name of its identity, the use it asks for, and
  its random bytes. The code and the second number are of the commitment, the name of the node's keys, and both
  sides' random bytes. All of them are hashes of kinds of their own. So nothing that was said to join can be used to be
  served, nor the other way round.
- **No root key signs, and no log is handed over.** The node has no log to judge by. What the code shows is that the keys
  are those of the device in front of you, and the name of the identity is that device's word.
- **The node decides the right and the room**, by what its person chose there. What the device asks for is shown and is
  otherwise ignored, except that a node never gives more than *Store* or *Checkpoint* this way. **The right to read
  another machine's backup is never given by a code.**

What is as it is for a join:

- **Who may send the messages at a node.** A stranger at a node is always one kind, *reader*, which is named by its signing
  keys whether or not it has a working key. What it may send first is a permission, a proof (below) or, only while an
  introduction is open, a commitment with the number. So a machine that is reading back after a fire isn't shut out by an
  introduction. **A machine on the node's list may send the messages of an introduction too**, under the same two
  conditions. Otherwise the one device that has to begin again, because its second number never arrived, couldn't. A
  node that serves nobody yet takes strangers only while an introduction is open.
- One introduction at a time. The node tells nothing to who comes without the number. The keys in the opening are those the
  session is named by.
- **At the device, whoever answers the one dial to the typed address is a peer of a kind of its own, *introduced*, from
  which the device takes nothing.** This is new: until now only a machine without an identity took whoever answered, and it
  did for every dial, as it has no others. A device dials its other devices and its nodes at the same time. So whoever
  judges a proof is told **which dial it answers**, and for every other dial nothing changes.
- **The keys of the first that answers that dial are pinned for the whole exchange**, and the code is of the keys as the
  session showed them. If anyone else answers there later in the exchange, it is over.
- **Refused as a node**, before a code is shown: keys that this device's log names, keys whose algorithms the log doesn't
  accept, and the keys of the node that this device already has for the other use. A backup and its checkpoint on one
  machine check nothing, and a recovery refuses them.
- A node that is in the book already can be introduced again. At the end its entry is replaced, with the new address.
- **The messages are new ones**, and not those of a join with other hashes. So a message of one exchange is refused by the
  other's closed list before anything is worked out.
- Three wrong numbers or five minutes end it, on both sides. Nothing is kept of one that ended.
- A device opens a pairing for a join or asks for an introduction, never both at once.
- **A machine without an identity does one thing at a time.** It opens no introduction while it joins or comes back from a
  backup, and does neither while an introduction is open. **A machine that serves anybody refuses to join or to come
  back**, until its person has stopped serving every machine: it would become a device, and nobody would serve what it
  stored.

**What somebody between the two gets.** The same as at a join: one chance in a million for each introduction that you
begin, whatever it computes, because it has to fix its keys and its random bytes before it sees the other side's.

- Without the first code, it would be on the node's list: it could fill the room you gave and read back what it sent
  itself.
- Without the second number, the device would send its backup to a machine that keeps it for as long as it likes, and it
  would say *backed up* for years. It couldn't read any of it. That is the worse of the two, so the second number isn't
  left out.

**If the second number never arrives**, the node has a device on its list that does not use it. That device is a real
one, since the code matched. Introducing it again replaces the entry. The node shows of each device on its list whether
it ever stored anything, so that one that never did is noticed and can be taken off.

**The name of the identity is the device's word, and it opens a holding.** A neighbor's device that you introduce could say
your identity's name. It would get a room of its own, but its key events would go into the room for the log that all of
a holding share. The node can't judge that, and shows it before you say how much room: *for the identity that Laptop
already stores for*, and, where the log of that holding doesn't name these keys, that it doesn't. That can be harmless,
since the log may be behind. **Keys that this log names as a removed device's are refused.**

**How long an introduction holds.** The node's list names a device by its device key. A lift gives a device a new
*working* key, certified by the same device key ([ADR-076](ADR-076-the-owners-door.md)), so the backup goes on after it.
The device key is new when a device was removed and added again, or its store was emptied. Then it is another
device, and has to be introduced. If a node doesn't serve a device, for this reason or any other, the page of the
backup says so and what to do: *a storage node does not serve this device*.

**A node that nobody can sit at** can't be introduced this way, since a person types a code there and says how much room
it gives. A rented machine whose desktop you reach from afar is one you sit at, for this. Whoever holds that desktop could
give the code for you, but could as well change the node's list, so nothing is lost by it. For a node with no desktop at
all there is only what there was: its desk takes whole keys, which a tool has to hand in. No tool of the product does
that yet. **Open.**

### What you write down: one identity number, and for each node its address and a number

- **The identity number** is 25 letters and digits, in five groups of five. It is the first 120 bits of a hash over the name
  of your identity, and five bits that catch a slip of the pen. You write it down once.
- **A node number** is 20, in four groups of five: the first 95 bits of a hash over that node's signing keys, and five bits.
  You write one down for each node, beside its address.

Each hash is of a kind of its own. The signs are 32, without I, L, O and U, and capitals don't matter. An I or L that is
typed is read as 1, and an O as 0. For two nodes that is 65 signs and two addresses.

- **They are no secret, and nothing may ever be let in on them alone.** They show that the machine that answers is your node,
  and that the identity it holds is yours. Reading takes the permission a root key signs, as before. Whoever finds the
  paper learns where your nodes are, and can ask them for the name of your identity.
- **The identity number never changes.** A node number is void once the node's machine keys change, which is when it is
  installed anew or its store is emptied. Then the screen asks you to write down the new one.
- **Every home device shows the identity number, and the numbers of the nodes it backs up to**, on the page of its backup.
  **The node shows its own number too, and the identity number beside each holding.** The page asks you to compare them
  with what you wrote. A device that was taken over can show false ones, and a false identity number is the one that leads
  into somebody else's identity. Nobody would notice before the fire.
- **After a node was added, the page asks you to type back what you wrote down**, once. That finds a slip in a year when it
  can still be mended. Until then it says that you have not.

**How they are used.** On an empty machine you choose *Come back from a backup* and type the identity number, and each
node's address and number.

1. The machine dials an address. Whoever answers shows its keys, as in any session. The machine pins them for that address.
2. **If those keys don't give the node number you typed, it says that this is not your node, and sends it nothing.**
3. It sends **a proof that it was given the identity number**: a hash, of a kind of its own, over that number, the name of
   the node's keys and the name of its own. It goes inside the session, and the node takes it only from a session that is
   named by those keys, so nobody can pass it on. The number itself is never sent.
4. The node works out the number of each identity on its list, at most 16, and compares, in a time that doesn't depend
   on where they differ. If none fits it ends the connection, exactly as for a machine it doesn't serve. If one fits, it
   answers with the name of that identity and the public halves of the root keys that stand as it
   judges its log, 8 at most.
5. **The machine checks the name against the number you typed**, and goes no further if it doesn't fit. The root keys
   aren't checked and needn't be: they only show which one a security key's signature fits, because the key doesn't say
   ([ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md#signing-without-an-id)). A false one fits none.
6. From here everything is as ADR-083 has it: a permission for exactly the keys that answered, which a root key signs, and
   then the reading.

**This lets nobody in.** The one new thing a stranger can get from a node is a name with its root keys' public halves, and only
by showing that it knows 120 bits. What may be read is still decided by the permission and by nothing else
([ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md), "Who may read once every device is lost"). The proof is the
only thing a node takes from such a machine before a permission, once for each connection, and it counts under the
bounds that hold for every reader.

**Why two numbers, and why these lengths.**

- **What it is about.** If a false node could hand you the log of an identity that somebody else made around your root key's
  public half, you would come back as a device of theirs, and what you wrote from then on would be locked for them.
- **One number over the identity and the node's keys together doesn't stop the node itself.** The node picks its keys
  before that number exists. It could look for two sets of keys, one with your identity and one with an identity of its
  own making, that give the same number. That is a collision, about 2^60 tries at 120 bits, which has been done.
- **Your identity's name was fixed on your first device, before any node knew it.** Whoever wants another name with the
  same number has to hit one that is fixed, about 2^120 tries.
- **A node that makes two sets of keys with one number has two sets that are both its own.** So the node number only has to
  stop somebody else at that address, who has to hit a fixed number too: 95 bits.
- **They can't be as short as the code.** The code lasts minutes, and both sides are bound before either sees it. These
  are on paper for years, and whoever saw them can search for as long as it likes.
- With one node's paper gone, you come back from the other. Without the checkpoint the backup is *unknown*, as now.

## Alternatives

- **Type the keys.** 65 to 195 characters, three times.
- **A picture to photograph, or a file on a stick.** The first needs a camera, which NeuronCore has no port for. The
  second brings bytes from outside, which it can't take in yet either. Either may come later and hold the same
  numbers.
- **Let written-down numbers do the introduction too.** Then it is 45 signs or more where 20 digits do.
- **One number of 40 signs for each node, over both.** It is safe, 195 bits, and there is no third number. It is 80 signs for
  two nodes, and the machine can check it only after it has sent something.
- **One number for everything together.** Shorter to write, but useless when one of the two nodes is gone, which is when
  you need it.
- **Trust whoever answers on the worst day**, and show its number for you to compare. There is nothing left to compare it
  with, unless it was written down.
- **Keep it on the security key.** It would then need no paper. Each time a node changes, both keys have to be in
  your hand, and one of them is meant to be somewhere else. Open, with P36.
- **Leave the identity to the root key, and write nothing down for it.** One key can stand in more than one log, and anyone
  who has its public half can write such a log. That is the attack above.

## What this changes

- `BrokerCore/Pairing` keeps its one state machine, which is handed what it is about: the hash kinds and the bytes that
  are committed to. A new `BrokerCore/Introducing` holds both sides. `PeerSessions` and `SessionProofs` let a device dial
  for an introduction and tell whoever judges a proof which dial it answers, `TakenMessages` gets the lines for it and for the proof, and there is a sixth kind of peer.
- The backup desk gets the requests: at a node, open an introduction and type a code with the room; at a device, ask a
  node and type the second number. A node's list says of each device whether it stored anything. `AskBeginRecovery` takes the identity number, and an address and a number for
  each node, in place of the name of the identity, the root key and the nodes' keys. Naming a node by its keys stays, for the tools and the tests.
- Design/Identity.md, "Recovery from total loss", says what to write down.
- [ADR-082](ADR-082-the-storage-node-and-who-may-use-it.md) says in one place that a root key and two addresses are
  enough to come back. They aren't, and it is corrected with this.
- It is built as package P58, in two halves: the introduction, and the numbers you write down. Hash kinds 50 to 55.
- Nothing stored changes its format: the node's list and the device's book hold whole keys as before.

## What is open

- **The address.** A node behind a home router has none that works from elsewhere, and one that changes makes the paper
  wrong. NeuronCore does nothing about either yet.
- **Printing.** You copy the number by hand.
- **The two lengths are one more thing for the independent expert** who is to review the cryptography.
- The exchange is one that only ran between simulated machines so far
  ([ADR-076](ADR-076-the-owners-door.md), "Limits").

## What is built

The introduction, between simulated brokers and between whole simulated installations with their real stores. Built by
g++ on Linux only. It was never run on two machines. The screens of the node and of the device ask for it since package
P50 ([ADR-107](ADR-107-how-neuroncore-asks-you.md)).

- `BrokerCore/Pairing`: `ExchangeAsker` and `ExchangeApprover` are the one state machine. A join hands them hash kinds
  24 to 26 and its keys, an introduction kinds 50 to 52 and the device's keys, identity and use. The join's hashes are
  the same bytes as before.
- **Two messages, not three.** `IntroductionCommit` and `IntroductionOpen` are peer requests of their own. A join has a
  third, which fetches the log; an introduction hands no log over. The third number that was set aside stays unused.
- **The device's code is asked for again, not waited for.** `AskIntroduceNode` answers at once with how the asking
  stands, and the same request again says whether a code is there. What an asking ended with is said once.
- **The room is a request of its own.** `AskTypeIntroductionCode` without room shows what asked. With room it puts the
  device on the list, and counts only after the code matched in an earlier request, so nobody is listed by one press.
- A node refuses keys that the log of that holding names only as a removed device's with detail 76, a device refuses
  the node of its other use with 75 and keys of its own log or of algorithms it doesn't accept with 74, and a machine
  that serves anybody refuses to join with 77.
- A device answers a request that belongs to a node's side, and a node one that belongs to a device's, as it answers
  any request for a desk it does not have.

- **A right second number is kept.** A backup that runs holds the book, and the first backup begins as soon as the
  first node is added. So once the number was right, the five minutes end nothing any more: the device writes its book
  by itself when it can, another number is wrong without being counted, and the right number typed again is told
  *added*. From then on the device may open a pairing again. **A restart of the device while the book waits forgets the
  number**, and the node has to be introduced again: nothing of an introduction is kept. A device that may not change
  its book, a work device, is refused when it asks and not at the end.
- A node that stores for an identity and has not read that identity's log yet answers *busy* to a code, and does not
  show *no log*. A machine that has not read whom it serves neither joins nor comes back, and takes no machine onto its
  list by whole keys while it joins or comes back (attack review of the code, findings 11 to 17).

**Left out of the first half, and built with the second:** a node's list saying of each device whether it ever
stored anything, one answer for a machine that serves somebody and is asked to join or to come back, and the numbers
you write down.

### The second half: the numbers you write down

*Not yet reviewed by the owner.* Built by the thread of the backup, between simulated brokers and between whole
simulated installations with their real stores. CI builds and tests it on Windows too. No screen asks for it yet, and it
was never run on two machines.

- `Encoding/RecoveryNumbers.h` makes and reads the numbers. The identity number is the first 120 bits of a hash of kind
  53 over the identity's name. A node number is the first 95 bits of a hash of kind 54 over **the name of the node's
  keys**, which is the hash every session already knows a machine by. The proof is a hash of kind 55 over the identity
  number, the name of the node's keys and the name of the asking machine's keys.
- **The five bits that catch a slip.** Each sign is five bits, a number in the field of 32 elements. The check sign is
  chosen so that the signs, each multiplied by a different power of one fixed element, add up to nothing. **Any one
  wrong sign is caught, and so is any two neighbors written in the wrong order**, the check sign among them. Two wrong
  signs pass once in 32. It is no protection against anybody: it is against the pen.
- **Reading is forgiving, writing is not.** Capitals, spaces and hyphens don't matter, I and L are read as 1 and O as 0.
  A U, a sign too many or too few, or a wrong check sign is refused, and nothing says which sign it was.
- **The proof travels as a request to a node, not as a request of its own.** It is `NodeShowProof` beside the request
  that shows a permission, inside the same envelope every reader's request is in. So the peer request number that was
  set aside for it, 14, stays unused, the list of what a machine without a session's standing may send has no new
  line, and the bounds for a reader hold for it with nothing added. A proof that fits nothing ends the connection, so
  each try costs whoever tries a new session.
- **The node answers with the name of the identity and the public halves of its root keys**, at most 8. The second was
  asked for by the security keys' package: a security key signs only when it is told which of its keys is meant, and a
  machine that lost everything knows none. They are public, they go to nobody who did not show the 120 bits, and
  **nothing is believed because of them**: the asking machine hands them on unjudged, and a permission signed by a key
  that is no root key of the identity is one no node takes. The node reads the holding's log before it answers, so a
  node that was just started answers after that.
- **The node works out the proof for every entry of its list**, at most 64, and compares each in constant time. The ADR
  above says 16, which was the bound of an earlier list.
- **How a recovery begins has changed.** `AskBeginRecovery` holds the identity number, the backup node's address and
  number, and the checkpoint's if you have it. **It names no root key any more.** It answers at once. The same request
  again says how far it is: a new stage, *finding the nodes*, and then the permissions to sign with the root keys the
  nodes named. Which root key signed is read from the signature that comes back.
- **What it ends with**, each without a name being given: *not your node* when the keys that answer at an address give
  another number, when a node names an identity that does not give the number you typed, or when the two nodes name
  two identities; *unreachable* when nobody answers within 20 seconds; *refused* when a node ends the connection on the
  proof, which is what a node does that does not hold your identity, and what a false node can't be told from.
  **A wrong identity number and a node that is not yours look the same from the node's side**, on purpose.
- **A checkpoint you name must answer.** If its paper is there and the machine is not, the search fails, and you begin
  again without it. Leaving it out is what the design calls coming back with an *unknown* backup. The machine does not
  drop a node you named by itself: that would let whoever holds the line decide that the checkpoint is not asked.
- **The state says which of the two nodes a search failed at** (`RecoveryState.troubleAt`; the security review's point
  30). The way on from a checkpoint that does not answer is to leave it out, and that is exactly what somebody who
  blocks the checkpoint wants. So the page must say at that moment what it means: nobody then notices when the backup
  is an old one.
- **A node that lies can leave your real root key out of its answer**, and then the wrong security key is asked (point
  31). Nothing is lost by it: no node takes the permission. The page must say that the node may be at fault, not the key.
- Both nodes must have different addresses and different numbers.
- **A machine that serves anybody refuses to come back**, with detail 77, the same as for a join.
- **A recovery that was begun can be stopped**, by `AskStopRecovery`, at any time before the machine keeps what makes
  it a device. Until then nothing is kept, so stopping forgets everything: the nodes found, the permissions, what was
  read. Without it a machine that began to come back and found no root key at hand would do nothing else until its
  broker started again. Asked for by the screen's pages.
- **The state of a device's backup names the identity** (`BackupState.identity`), so that its screen can show the
  identity number beside the nodes'.
- **A node's list says how much of its room each machine has used.** `AskServed` asks the node's store once for each
  holding. A machine with nothing used never stored anything, which is how an introduction that was not finished on the
  device's side is noticed. When the store can't say, the list is shown without it.
- **Stored formats and requests changed in place**, at version 1, since nothing real is stored: the recovery's requests,
  the list a node shows, the node's store calls. Installations made for tests are made anew.

**Tested** (`Tests/EncodingTests/RecoveryNumbersTests.cpp`, `Tests/BrokerCoreTests/ComingBackTests.cpp`,
`NodeServingTests.cpp`, `Tests/SystemTests/RecoveryTests.cpp`): a wrong identity number, somebody else at the address, a
false node that names another identity, a node that holds another identity under the right keys, two nodes with two
identities, a proof made for another node or by another machine, and that a proof lets nobody read. With the check of
the identity's name or of the node number taken out of the product, four of those tests fail.

**Not built, and open:**

- **No page shows the numbers, asks you to compare them, or to type them back.** `Encoding/RecoveryNumbers.h` has what a
  page needs. Until then only the test tools know the numbers.
- **A node number changes when the node is installed anew**, and nothing tells you.
- **The node gives the root keys of the log it holds.** A node that holds an old log names root keys you have replaced
  since. The asking machine can't know, and the node takes the permission by its own log, so it works, and the reading
  then judges as before.
- The two lengths, the hashes' inputs and the check are for the independent expert, as the first half's.
