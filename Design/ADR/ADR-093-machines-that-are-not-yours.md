# ADR-093 — Machines that are not yours: outside systems and untrusted compute

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-24
(package P30).

## Context

Data and effects leave through `BrokerCore/Outside.h`, and only the effects journal and the sending of data hand it
anything ([ADR-088](ADR-088-the-label-of-an-instance-and-the-effects-journal.md),
[ADR-089](ADR-089-export-decisions-approvals-of-effects-and-amounts.md)). Nothing was behind it. In the first design
an outside system and untrusted compute are **mocks**: machines that speak NeuronCore's own protocol over UDP
([Execution.md](../Execution.md#egress), AGENTS.md R24). How such a machine is known, what it may say, how an outcome
is looked up with it, and how a task is limited to regions was open.

**All of it is a mock.** Nothing here speaks to a real provider, moves money or leaves a test installation.

## Decision

### How such a machine is known

**It is named by its signing keys**, like a storage node
([ADR-124](ADR-124-a-session-with-a-machine-known-by-its-key.md)), and it is in no key-event log. Each device keeps a
list of its own, beside the list of storage nodes and in the same record. An entry says:

- the machine's keys and its address;
- what it is: *untrusted compute*, which is only sent data, or an *outside system*, which is sent effects too;
- the one interface it speaks, by its hash. An order for another interface finds no way out;
- the region it says it is in;
- what its interface promises about intents, below.

**A person adds it, at the owner's desk** (desk 7), on each device that is to reach it. **Adding it gives no right.**
Nothing is sent to it without an export decision that names it, its interface, a region and the fields, and no effect is
caused there without an approval that names it. So the entry needs no root key. As with an export decision, the broker
can't tell a person's click from a runtime that was taken over (ADR-089).

**It is a peer of a kind of its own** (7), with bounds of its own, so it can't use up what your devices or storage
nodes need. Your device dials it. **It can't dial you**: a session it starts is refused, and a session your device
started takes no request from it, of any kind. A key that is also a device's in your log, or a storage node's, is
never one of these. The other way round, a machine on this list can't become a storage node, by a code or by its keys,
until you cross it out (detail 85). A storage node takes none of the messages for such a machine either.

### The region is its word

**Nobody can prove where a machine is.** The region is what you were told when you added it. Two things are checked:
that it is one the export decision and the task allow, at the moment of sending, and that the machine's own signed
statement names the same region ([ADR-092](ADR-092-evidence-and-what-each-policy-checks.md)). A machine that lies the
same way twice is believed. **Wherever a person sees the region it has to read as a claim**: the field is called
`statedRegion`, and P37's screen owes the words "says it is in".

**A region has one kind of name everywhere**: the name a person gave it, such as `eu-west`
([ADR-095](ADR-095-the-description-of-your-machines-and-your-choices.md)). Export decisions and permits held numbers
that nothing gave a meaning to, and hold names now.

### Limiting a task to regions

**The device that decides a task may limit it to regions**, at the same desk. The limit is a record of its own, signed
by that device, and reaches your other devices as a credential does (kind 10). It is not in the task's object, where
whoever may write the task could widen it.

- **Every limit that stands counts, and a region has to be in all of them.** So a limit that arrives late can only
  take regions away.
- **A new limit names those it takes the place of.** That counts only if the device that signed it decides the task
  now. What a removed device lifted is limited again until its heir decides.
- **Lifting or widening takes a fresh view. Narrowing doesn't.**

**Three places hold to it.** The deciding device, when it carries out an effect and when it answers whether data may
leave: a permit names only regions that decision and limit both allow. The sending device, at the moment of sending,
by what it knows itself. And placement, which gets the regions with the work and rules out every machine that is not
known to be in one of them. **The first two are the protection, and placement is a plan**
([ADR-094](ADR-094-how-placement-chooses-and-says-why.md)). The detail is 84.

The limit is about what leaves your devices. Your own devices, and a node that hosts for the task, go on syncing it.

### What an interface promises, and looking an outcome up

An entry says two things about intents, and the broker goes by them and by nothing the machine says later:

- **Whether it honors the intent key**: until the intent's end, which it is told, the machine does one intent once,
  however often it arrives. Only then is an intent sent again after a crash.
- **How an outcome is looked up**: *not at all*; *it finds*, which means it can say what became of an intent it knows;
  or *it finds, or closes*, which means that when it answers *never* it will refuse that intent from then on.

These are [ADR-116](ADR-116-looking-an-outcome-up.md)'s three answers:

| The machine says | Interface promises | What the lookup answers, and what the journal keeps |
|---|---|---|
| It happened, with a receipt | finds, or closes | *done*. The entry ends so, and what was spent is counted |
| It never will | closes | *not committed*, detail 17. The entry ends so, and the reservation is given back |
| It never will | finds only | *still unknown*: it promised no such thing |
| Not confirmed, unknown, anything else, no answer, or a statement that doesn't hold | any | *still unknown*. Nothing changes and the reservation stays |
| — | not at all | *still unknown*, and nothing is asked |

**An intent that is repeated is looked up too**, when its entry ended with an unknown outcome. It isn't sent again.
If the machine can't say, the caller gets the outcome that was kept.

**An intent that is sent again after a crash may have been carried out the first time.** So when the second sending comes
back with an outcome that says nothing happened, *unreachable* or *busy* for instance, that isn't believed. The outcome is
looked up, and where that settles nothing it is *needs checking* and the reservation stays.

**A lookup sends the intent's name, its end and the interface**, and no field of any object. It is still refused for a
task that is sensitive now, as everything to the outside is.

**A machine that lies here can't be caught.** Told *never* about a booking that was made, you may book twice. That is
as true of a real provider, and it is why the entry says what the interface promises and you choose who to add.

### What it may answer

A machine may answer with *done*, *not confirmed*, *needs checking*, *rejected*, *busy*, *not committed*, *conflict* or
*unsupported version*. Any other outcome is *needs checking*. A detail below 256 is NeuronCore's own and is dropped, so
a machine can't put NeuronCore's words in its mouth. What it says it spent counts for no more than was reserved.

### A privileged call is checked before anything else

A call that asks for an outside effect, or whether data may leave, is privileged ([Identity.md](../Identity.md#when-a-suspension-bites)).
`CallReceiving` now asks for a fresh view as soon as it knows that a call is one, before the journal has read anything
about its intent. The journal asks again when it reserves, since the call may have waited.

### Untrusted machines and placement

A candidate says whether the machine is one of yours. One that isn't passes the sensitivity constraint only for work
known to be not sensitive, and the clearance constraint only if an export decision is known to let its inputs leave.
What is unknown never passes.

### The mock

`Tools/OutsideMock` is a library that answers questions as such a machine: it books, pays and sends in memory, runs components,
signs statements, and remembers intents. A test tells it to fail in each of Failure.md's ways or to lie about its evidence, its
region or its answer. It opens no socket. The tests put it behind a session on simulated machines.

## What was tested

On Linux (g++, optimized), on the simulated platform, with the mock behind a real session. The numbers are those of the
change that brought this in.

- **`Tests/BrokerCoreTests/OutsideTests`, 26 tests.** Each policy with answers that meet it and answers that don't. The mock
  lies in every way it has: signature, question, component, region, result, an answer nobody asked for, an answer from
  an interface that was not allowed, an outcome it may not say, more spent than was reserved. It fails in each way
  Failure.md names. Outcomes are looked up with each of the three promises. An effect happens once across retries.
  A limit and its lifting count the same in either order, and only the deciding device may give one. A task is marked
  sensitive at each of 60 moments of a sending: what had not left by then never does. A machine that is away or busy
  after a crash turns no booking into one that never happened, and a silent one holds up no withdrawal. Five of these
  tests come from the security review. A machine that dials in, and another machine at the address, get nothing.
- **A sensitive task's bytes never reach a mock.** One of these tests takes random steps from six seeds, 80 steps each: it
  sends, causes effects, looks up, limits the task that may send, marks it sensitive, releases it again and lets the
  mock fail. It searches everything the mock was ever sent for the bytes of a sensitive task, and it checks that enough
  was sent for the search to mean something.
- **`Tests/RuntimeServiceCoreTests/ResultCheckTests`, 7 tests**, with the real interpreter. A check turns to no service
  but the launcher and its own instance. A changed result, a call that is not the recorded one, an answer too many, a
  component that runs on past its time, and a fifth check at once are each refused.
- **`Tests/PlacementCoreTests`**: a machine that is not yours, or not known to be, is ruled out for work that is not known
  to be free to leave.
- **Not tested:** two real installations, UDP between them, or Windows beyond CI's run of the same suites. The broker's tests
  and the runtime's check meet only through the message between them: the broker's tests answer it with the
  interpreter in the test's own process.

## Limits

- **No program stands in for such a machine on Windows.** The mock is a library in tests.
- **Every such machine learns who asks.** A session shows it your device's keys, which are the same for all of them, so
  two of them can tell that they serve the same device. Hiding that needs a key for each.
- **The list is each device's own.** A machine has to be added on the device that decides the task, for effects, and on
  each device that sends it data.
- **An heir that never received a limit doesn't know of it.** It holds no decision of the device before it either, so
  you decide again, regions included, before anything leaves.
- **Nothing shows the list or asks for a limit yet.** The desk is there and the screen is P37's.
- **No app offers its work to an untrusted machine yet** (ADR-092), so placement never has one among its candidates in
  the product.
- **Work of a limited task runs nowhere until the regions of your own machines are written down**, because placement
  rules out a machine whose region is unknown, this device included (ADR-094). Whoever builds the screen for the limit
  has to say so there.
- **At most 1,024 limits are replaced by one new one.** Asking again takes the next ones.

## Alternatives

- **The kind that storage nodes have.** Then one list of messages would serve both, and a mistake in it would hand a
  provider what is meant for a node.
- **Letting the machine tell its region and its promises when a session starts.** It could change them after you
  decided. What you decided on is what you were told then.
- **The region limit in the task's object.** Whoever may write the task, an agent say, could widen it.
- **The newest limit wins.** That needs an order between devices, and a removed device's late record could widen it.
- **Sending an unknown effect again when the machine honors the key.** Looking it up answers the same question without
  the fields leaving a second time.
