# ADR-094 — How placement chooses a machine, and says why

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P31). It replaces the ranking of [ADR-064](ADR-064-the-placement-stub.md). What that ADR says about the process
itself still holds.

## Context

[Execution.md](../Execution.md#placement) asks for six hard constraints, then a ranking by latency, cost and energy with
weights you set, "run where the data is" as the default, and an explanation. It does not say what happens when a
constraint can't be judged, how the three are weighed against each other, or what an explanation holds.

## Decision

### What is asked and answered

The runtime names the machines, and with each what the key-event log says of it (role and place), what was measured
([ADR-095](ADR-095-the-description-of-your-machines.md)), and four facts: it reaches the objects, it is cleared for
them, the capabilities are valid there, and it holds the data already. **A fact is *unknown*, *no* or *yes*.** The
scheduler asks nobody and keeps nothing, as before.

The answer puts every machine that was given in one of two lists, once: ranked, or left out. No other machine is named.

### The constraints

Each is one function in `PlacementCore/Constraints.h`. **What is unknown fails.**

| | Passes when |
|---|---|
| 1 Sensitivity | the work is known not to be sensitive, or the machine is a home or cache device or a node on your premises |
| 2 Region | the work is known not to be limited to regions, or the machine's region is known and is one of them |
| 3 Reach | it is known that the machine reaches the objects |
| 4 Clearance | a home or cache device always; a node if it is known that all the objects were placed on it |
| 5 Hardware | every kind of hardware the work requires is known to be there, and as much memory |
| 6 Capabilities | it is known that they are valid there |

**No machine is excused, this device included.** Work limited to a region does not run on a laptop whose region nobody
wrote down.

**A machine that is not known to be yours passes 1 only for work known to be not sensitive, and 4 only if an export
decision is known to let its inputs leave** ([ADR-093](ADR-093-machines-that-are-not-yours.md)).

**Where no machine is left the answer is *rejected*, detail 238**, with the list of what ruled out which. The runtime does
not fall back on the hosting set's order then. It does so only where the scheduler can't be asked at all. A call ends as
*rejected* with nothing sent. A kept intent waits and is tried later, because a description or a decision can change.

### The ranking

In this order, and each only where the one before leaves two machines alike:

1. The machine you chose.
2. Reachable when last heard of. What was heard may be old, so the others are tried late and not left out.
3. The lowest sum of four penalties, each times its weight.
4. This device.
5. The order they were given in, which is the hosting set's and the same on every device.

A penalty runs from 0 to 1000:

| | 0 | 500 | 1000 |
|---|---|---|---|
| Data | it is there | | it is not, or unknown |
| Latency | this device | 50 ms there and back | unknown, or endless |
| Cost | free | 10 cents an hour | unknown, or endless |
| Energy | mains | battery | battery low, or unknown |

Latency and cost follow `1000 × amount / (amount + middling)`, rounded down. **How two machines stand to each other
therefore never depends on a third**, which scaling by the worst candidate would have made it do. Everything is a whole
number, so the same question has the same answer on every device.

**The default weights are data 6, latency 1, cost 1, energy 1.** Data weighs more than the other three together. They
decide only between machines that both hold the data, or that both don't. When the device that asks is on battery,
energy weighs 3, and data still outweighs the rest. The weights and the two middling values are guesses that nobody has
measured. They are constants in one header.

### The explanation

Numbers, for whoever shows them to put into words:

- **For each machine left out**, every constraint it failed, not only the first.
- **For each ranked machine, why it stands above the next one**: you chose it; it was reachable; data, latency, cost or
  energy, whichever made the largest weighed difference; it is this device; it was given first. The first machine's
  reason is why it won.
- **The four penalties of each, and the weights that were used.** "Ran on server: the data lives there, and the phone is
  on battery" is the server's 0 for data and the phone's 500 for energy.

### Your choice

**Choosing a machine moves the ranking and no constraint.** The chosen machine comes first if it was offered and passes.
If it fails, it is in the list of those left out, with the reasons. If it was not offered, nothing happens. Where your
choices are kept is in [ADR-095](ADR-095-the-description-of-your-machines.md).

### What the runtime hands over

Added on 2026-12-24 with P31's second step (`RuntimeServiceCore/PlacementPlan.h`). It is about the machines that host an
active object, whenever one is called.

- **The description, your choices and your weights** come from the workspace, which the runtime reads after its start,
  with or without a screen, and follows from then on. **No call waits for them.** Until they were read, or where a part
  can't be, machines are ranked without them. A description of which a part is missing or can't be read is not used at
  all, since what is missing may be what matters. A node reads neither, because it holds neither.
- **Whether a machine holds the data** is asked of the store, which knows how far it has synced with each device. This
  device holds the data if its store has the object. Without an answer it is taken to hold it and the others are
  unknown, which was the order before.
- **What the work needs** is read from the manifest of the object's app
  ([ADR-096](ADR-096-publishing-an-app.md)). A manifest is kept for a minute, so a new version may be ranked by the needs of
  the one before. The machine that runs it reads its own.
- **Latency**: what the description says, until this device's session measures twice as much or half. Machines within 2 ms
  count as equally near.

**Two things are not held to "what is unknown fails", and that is a choice to look at:**

- **Needs that can't be read rule out no machine.** Otherwise an app that is not here yet would run nowhere, although a
  machine that has it is reachable. A machine that can't run the component refuses it itself.
- **A component that needs less than 256 MiB asks for no memory.** Otherwise nothing would run on a machine until
  somebody wrote down its memory. The number is a guess.

**The explanation is kept with what it was made without**: whether the choices and the description were not read yet,
absent, not whole or read, and whether the needs were known. The runtime keeps the last one of 1024 objects, in memory.

## What this forecloses

- **Placement protects nothing**, as before. A runtime that lies about a fact gets the machine it wants. The broker's
  checks of hosting and egress are what holds.
- **An unknown is as bad as the worst when ranking.** A machine nobody described stands behind a described one.
- **Work limited to regions runs nowhere until your machines' regions are written down.** A node holds no description
  (ADR-095), so a call that a node makes to such work finds no machine at all.

## What is not there yet

- **Only active objects are placed.** A program that is started from an app runs where it is started.
- **Nothing offers a machine that is not yours as a candidate.** The scheduler rules on one (ADR-093), and no app's order
  asks for one yet.
- **No screen shows the explanation** or takes a choice, a weight or a description (P37). The runtime has the functions
  that such a screen calls, and until then nothing in the product writes any of it but latency.

## What was checked

On Linux with g++ 13 under AddressSanitizer and UndefinedBehaviorSanitizer, through the stand-in test framework.

- `PlacementCoreTests`: each constraint by itself, with every value of what it asks, unknown included; each reason;
  all 720 orders of six machines give one ranking; a chosen machine that fails, and one that was never offered; the
  service refusing with the list.
- `EncodingTests`: the call and its answer against the second writer, and each rule of the format broken once.
- `RuntimeServiceCoreTests`: where nothing fits, a call is rejected with nothing sent, and a kept intent waits and is
  sent once something fits. The scheduler there is a stand-in.
- `SystemTests`, on the simulated platform with the real scheduler: two home devices host the same object. The one that is
  described as cheap and on mains gets the call and signs the write. Choosing the other moves it, removing the choice
  moves it back, and both hold after a power cut and a restart. A rented node that is praised in every entry and chosen
  as well gets no sensitive work.
- `RuntimeServiceCoreTests`: a description that is read, changed, absent, partly missing, and written by a later build;
  one that a node made, which counts for nothing; a store that says who holds the data, and one that says nothing.
