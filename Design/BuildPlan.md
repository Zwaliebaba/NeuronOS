# The build plan

**As of:** 2026-12-25, with `main` at `5b0af6e`. It was first written on 2026-12-22 against commit
`50aa0f1`, and packages were added since. This document says in what order the rest
of the design is built, what can be built at the same time, and what finishes each piece. It decides
nothing about what NeuronCore is: where it and a design document differ, the design document is
right. The owner asked on 2026-12-22 for the whole design to be built without pausing, with each
pull request merged by whoever wrote it once CI passes.

## What "the whole design" covers

- **In:** everything the design documents decide for the first design
  ([Vision.md](Vision.md#scope-of-the-first-design)), on Windows. Where a document lists something
  as deferred and a package below needs it, the package settles it in an ADR.
- **Out, because the design puts it later:** a Linux, macOS or phone port; more than one person;
  quorum consensus and failover; live migration; translating P-code to machine code; optimization in
  ncc; accelerators; import and export with the platform; real outside systems and cloud models,
  which appear only as mocks.
- **Fixture keys only.** No package lets a real secret in. That waits for the review AGENTS.md R15
  asks for, whatever else is finished.

The work passes three milestones:

| Milestone | What it shows | Packages |
|---|---|---|
| **M1** | The demonstrator's four steps ([ActiveObjects.md](ActiveObjects.md#the-demonstrator)) between two installations on one machine, in CI | P01 to P19, and P39 |
| **M2** | The same on two machines, with real encryption, a real session and a device that can be suspended, removed and recovered from | P20 to P22, P24 to P26, P46, P48, P55, P56, the joining screens of P50 and the first half of P58 (D19) |
| **M3** | The rest: the switch, tasks, agents, effects, untrusted compute, a screen, hardware keys, installing | P23, P27 to P38, P41, P42, P47, P49, P51 to P54, P57, P59 to P67, and the rest of P50 and P58 |

## Where it stands

**M1 was reached on 2026-12-22.** M2 waits for the owner's second run on two machines
(D19). In the first, on 2026-12-26, the second machine started empty and joined the first by an address and short
numbers, and both synced, with no keys or installations copied between them: the owner reported that it works. The
second suspends a device, lifts that and removes it, and then backs up, loses every device, comes back and unlocks the
recovery key. Its steps are written, and CI runs them on one machine. A row in the tables below says what
was so when its package was planned, so *today* there is that day. This table is what counts:

| State on 2026-12-25, 22:00 UTC | Packages |
|---|---|
| On `main`, whole | P01 to P25, P27 to P35, P39 to P48, P51, P53, P55 to P59, P62 |
| On `main` in part | P26: the owner's second run, whose steps are there (D19). P36, its signature format and the process that asks a security key. P37, without replacing a root key on the screen. P50, whose screen lacks the numbers for a total loss and beginning a recovery |
| Built, not on `main` | The rest of P37, which replaces a root key, and the rest of P50. P36's broker, which makes a root key on a security key and asks it for a signature |
| Begun | P61, about two thirds. P36's keys inside a TPM. P49, built, reviewed for security and switched on on 2026-12-28; what is left of it is a run on real machines ([ADR-130](ADR/ADR-130-old-versions-go-after-a-time.md)). P63, on 2026-12-26: a new machine joins on one network with the number alone, built and tested on simulated machines; its code waits for a security review and for a run on the owner's two PCs, and its second half, accepted devices that ask on the local network, waits for the rule of the finding secret (ADR-155) |
| Not begun | P38, P52, P54, P60. P64 to P67 are designed (ADR-152 to 154), and the design was reviewed for security on 2026-12-26: P66 may be built, P64 needs a new form of session first, P65 follows P64 and D27, and P67 did not pass. P67 has a second version since 2026-12-29, whose design passed its review that day |

[Status.md](Status.md) says what is built, part by part.

### Paused on 2026-12-25

The owner paused the work, and ended the pause the same day. How to take it up again, on another Claude account too, is in
[Restarting.md](Restarting.md). What is not on `main`:

| What | Where | What it still needs |
|---|---|---|
| P36, the runtime's side | `claude/project-thread-3s8g8g` | The broker's side is on `main`. The runtime asks the broker's desk where no stand-in is handed to it. It needs a security review, and a run with a real security key |
| P37, replacing a root key and approving again first | `claude/project-thread-9mzfms`, fitted to P29 and P23 | The review has passed an earlier state. What was added since is unreviewed. MSVC has not built it |
| P50, the numbers for a total loss and coming back | No branch: [a bundle in the handover package](Restarting.md#going-on-with-the-open-work), under `screen/` | P37's replacing of a root key before it. The review has passed an earlier state, and what was added since is unreviewed. The owner left to it on 2026-12-26 how a first device comes back after a forgery that made every device void |
| P61 | `claude/project-thread-nakged` | A PIN in the chip as a way in, which needs keys inside the chip (H1) and the process for them; making a security key's lock at a device, which follows the first real lock; and a last security review. Built: stopping as a way to lock, the lock page with a test's lock that a typed text opens, and a locked device that opens for a root security key, which only a test's key has tried. The security review has passed all but the last of these. The product's lock today opens by a secret that everybody knows, so it protects nothing yet. It merges after M2 |
| P49, the rest | Everything is in, a device that comes back from a backup too, and the owner had the dropping switched on on 2026-12-28 ([ADR-130](ADR/ADR-130-old-versions-go-after-a-time.md)) | The design and the code are reviewed for security. The owner decided on 2026-12-27 that a household of two devices may drop, and that a device asks the deciding device before it drops. Both are built. It was tested beside the real broker, on simulated machines. A backup says under its device's signature which versions had no content. A store counts 90 days from the switch on, so the first content goes in late March 2027 at the earliest. Before then the owner does the [run with short days](Demonstrator.md#old-versions-with-short-days) on two PCs, which is ready, after the second two-machine run of milestone 2 |

**The order to go on in:**

1. **`main` itself is sound.** Four changes met there for the first time (143, 170, 178 and 179), and all eleven jobs of
   run 51699592599 passed.
2. **What was open is in:** P23, P29, P30, the runtime's half of P41, the timing test and the screens of P57 and P37.
3. **Then one after another:** P37's replacing of a root key, and P50's last pages. Beside them P36's broker side.
4. **P47 is in** ([ADR-126](ADR/ADR-126-large-content-from-an-app.md),
   [ADR-127](ADR/ADR-127-an-edit-names-what-it-did-not-touch.md)). P62 is in too, with
   [ADR-147](ADR/ADR-147-a-second-fence-around-a-confined-process.md). The walks of the registry and of the
   system's drive passed on the owner's two PCs. P61 goes on in its branch.
5. **The owner's first run was on 2026-12-26.** P26's second run, with suspend, lift, remove and unlock, ends at M2. After M2
   come P61's merge, P38, P52 and P54. P60 follows P36, P50 and P61.
6. **Adding a device without an address** (P63 to P67), asked by the owner on 2026-12-26 after the first run. The design
   is three ADRs, 152 to 154. P63 comes first: it takes the address out of the run on two machines. P66 can run beside
   it. P64 begins with ADR-155, the session in which only the meeting point proves itself.

**What waits for the owner,** and can be done during the pause: the second run on two machines, with the steps in
[Demonstrator.md](Demonstrator.md#on-two-machines) (H1). The output of the small TPM test, which P36 needs before it keeps a key in the chip. Two security keys (H2).
The timing test of the content cipher, which fails on some AMD processors because of the effect in HKDF, waits no longer:
the owner chose on 2026-12-25 that it is only reported wherever HKDF is inside. That is PR 190.

## The shape every package builds to

P01 records this in ADR-042 and makes the projects, so that nobody else has to edit the registries.

- **A service is a library and a thin program**, as ncc is `NccCore` and `Ncc`. The library is named
  `<Program>Core` and has a suite, because a unit-test DLL can't link a program. The program's
  `Main.cpp` calls `OpenPort` and runs the loop, and does nothing else.
- **A service does not own its loop.** Its library is a class that is given a `Port&` and is handed
  one `Event` at a time, and that says when it next wants to be woken. The simulated port can then
  run a whole installation in one process.
- **No service links another service's library** (AGENTS.md §2). What two of them share is in
  `Encoding` or `Ipc`.

| Project | Kind | May depend on, beside `CoreLibrary` |
|---|---|---|
| `Encoding` | library | `Crypto`, `PCode` |
| `Ipc` | library | `Platform`, `Encoding`, `Crypto`, `PCode` |
| `Merge` | library | `Encoding`, `Crypto`, `PCode` |
| `Session` | library: the session's state machine, used by the broker | `Encoding`, `Crypto`, `PCode` |
| `Sync` | library: which changes and chunks each side lacks, used by the object store | `Encoding`, `Crypto`, `PCode` |
| `LauncherCore`, `Launcher` | service | `Platform`, `Ipc`, `Encoding`, `Crypto`, `PCode` |
| `GateCore`, `Gate` | service | The same |
| `PlacementCore`, `Placement` | service | The same |
| `BrokerCore`, `Broker` | service | The same, `Session` and the rules' project |
| `ObjectStoreCore`, `ObjectStore` | service | The same, `Sync` and the rules' project |
| `RuntimeServiceCore`, `RuntimeService` | service | The same as `Launcher`, `Runtime`, `Merge` and the rules' project |
| `InstanceCore`, `Instance` | the instance's program | The same as `Launcher`, and `Runtime` |
| `Tools/SimulatedPlatform` | library, never shipped; any service's suite may use it | `Platform` |
| `Tools/FixtureCore`, `Tools/Fixture` | tool | `Platform`, `Encoding`, `Crypto`, `PCode` |

The project that holds the rules for authority and commitment is named by the thread that builds it,
which started before this plan. P01 adds the edges to it if it has landed, and that thread adds
them if it has not.

## The packages

"Needs" names what has to be merged before the package can finish. A package may start earlier, on
its ADR and on what does not touch the missing piece. **Everything in "done" is beside the standing
bar:** AGENTS.md §7, green CI, an ADR for each decision, a fuzz target for each new parser, and the
package's row in [Status.md](Status.md).

### Started before this plan

| Package | Model | ADRs | What waits for it |
|---|---|---|---|
| The rules for authority and commitment, with the harness | Fable 5.2 | 032–034 | P08, P11, P14, P15, P22 |
| UDP in the Windows port | Opus 5.6 | 037 | P09, P19 |
| Storage in the Windows port | Opus 5.6 | 035–036 | P11, P17, P19 |
| The signature scheme | Opus 5.6 | 030–031 | P08, P17 |
| Key wrapping, key derivation, the authenticated cipher and the session's handshake; then the epoch record, a wrap handed out later, and the chunk format | Opus 5.6 | 038–040, 049 | P20, P21, P24 |

Number 041 was set aside for this plan and went to the decision on approvals: a plan is not an engineering decision.

### Wave 1: the foundations

| # | Package | Owns | Needs | Model | Done when |
|---|---|---|---|---|---|
| **P01** | Empty projects and registries | The new directories above; `NeuronCore.slnx`, `.clang-tidy`, `CheckProjectFiles.py`, AGENTS.md §2 | — | Sonnet 5.6 | Every project above builds empty on both processors, each suite has its `SuiteSmoke`, and the checker holds the graph. A project still empty at M3 is removed |
| **P02** | Canonical encodings: key events, working-key certificates, tokens, hosting decisions, changes, chain links, manifests, call records and their answers | `Encoding`, `Crypto/HashKind.h` | P01 | Opus 5.6 | Each record has one spelling, a round-trip test, known bytes written out by hand, a refusal for each rule, and a fuzz target. Every hash kind the design will need is numbered here at once. Keys and signatures carry an algorithm and a length (AGENTS.md R28) |
| **P03** | IPC: matching a reply to its request, cancelling, backpressure, splitting above the channel's ceiling, a peer that restarts | `Ipc` | P01, P02 for the call record | Opus 5.6 | Every call ends in exactly one way, whatever the other end does. No queue is without a bound |
| **P04** | The simulated port: many installations in one process, from one seed, with links that cut, processes that stop, clocks that skew and writes that fail | `Tools/SimulatedPlatform` | P01 | Opus 5.6 | It passes the parts of `PlatformTests` that are not about confinement. One seed always gives one run. A crash keeps exactly what `StoreDurable` counted, and may keep more |
| **P05** | Splittable links in the runtime: deadlines, outcomes whose effect is unknown, `retryi`, handles as values | `Runtime` | — | Opus 5.6 | `SplittableNotBuilt`, `HandleValuesNotBuilt` and `UnknownNotBuilt` are gone, each with tests in `.pasm`, and `ComponentFuzz` still runs clean |
| **P06** | What an app's C sees: how it asks for a retry, and the interfaces for a counter, for an object one device decides, and for keeping an intent | `Tools/NccCore`, `Apps/Nc`, `Apps/Libc` | — ; P05 to run it | Opus 5.6 | The headers compile under ncc and the reference compiler, and a compiled program makes and retries a splittable call against a provided interface |
| **P07** | The merge types: the counter first and on its own, then register, set, map and sequence | `Merge` | P01 | **Fable 5.2** | Every order of delivery up to a stated bound gives one value, held changes behave as [Objects.md](Objects.md#crdt-types) says for each type, and each type has one encoding |

### Wave 2: the services

They run side by side, because each has its own directory. P39 comes first: P02 and P03 left open which calls
two processes make of each other, and the services can't be written apart until that is fixed.

| # | Package | Owns | Needs | Model | Done when |
|---|---|---|---|---|---|
| **P39** | The messages between the services: for each pair of processes that share a channel, the calls and answers and their layouts, but not the launcher's | New files in `Encoding` | P02, P03 | Opus 5.6 | Every service of this wave finds the calls it serves and makes in one place, each with a known-bytes test and a fuzz target |
| **P08** | The identity broker: loads fixture keys, judges the log with the rules, checks tokens and hosting decisions, signs and numbers the chain, makes the egress check | `BrokerCore`, `Broker` | P39, P11 for its records, rules, signatures | Opus 5.6 | Each refusal has a test. A chain number is durable before the item leaves, through a crash at any point. Nothing of varying shape is parsed before it is authenticated |
| **P09** | The network gate: every socket, the cookie, the bound on pieces, no key | `GateCore`, `Gate` | P10 for the header, P39, UDP | Opus 5.6 | An address that has not answered never gets more than three times what it sent, and never costs memory. The datagram reader is fuzzed |
| **P10** | The first stage's session: round trip before a request, resending within the deadline, splitting, the null cipher under the final header | `Session`, and the datagram's header in `Encoding` | P02 | Opus 5.6 | *Unreachable* is returned only when nothing was sent, on every simulated loss pattern up to a stated bound |
| **P11** | The object store: records, heads, manifests, the durability order, the order of writes this device decides, intents committed with their effect | `ObjectStoreCore`, `ObjectStore` | P39, rules, storage | Opus 5.6 | A simulated crash after every append leaves the effect and its intent both there or both absent, and no change without its chunks |
| **P12** | The launcher: starts the services confined, hands out channels, starts instances for the runtime, restarts what ended | `LauncherCore`, `Launcher` | P03 | Opus 5.6 | An installation starts and stops on a real machine, each process holds only its row, and a service that ends is replaced with its handles invalidated |
| **P13** | The instance's program: one memory, one channel, the interpreter's loop | `InstanceCore`, `Instance` | P39, P05 | Sonnet 5.6 | A component runs confined and prints through the runtime's console, and a fault is reported with its place |
| **P16** | Placement, as the first stage's stub: this machine if it is a host, otherwise the first reachable one | `PlacementCore`, `Placement` | P39 | Sonnet 5.6 | It ranks only machines in the hosting set, and says why it chose |
| **P17** | The fixture tool: keys, the log, the task, hosting decisions, both objects | `Tools/FixtureCore`, `Tools/Fixture` | P11 for what a store holds, P08 for how keys are kept, signatures, storage | Sonnet 5.6 | It writes two installations whose log passes the real rules, and one seed gives the same bytes |

### Wave 3: where the parts meet

| # | Package | Owns | Needs | Model | Done when |
|---|---|---|---|---|---|
| **P14** | The runtime service: handle tables, activations, deadlines, derived, stored and kept intents, what is said for an activation that faulted | `RuntimeServiceCore`, `RuntimeService` | P05, P07, P08, P11, P12, P13 | **Fable 5.2** | Under every crash and lost reply up to a stated bound, an intent takes effect at most once, and no outcome says something other than what happened |
| **P15** | Sync of heads, and fetching by hash | `Sync`, and its use in `ObjectStoreCore` | P02, P10, P11, rules | **Fable 5.2** | Simulated devices that hold the same changes end with the same value, through cuts, repeats, reordering and restarts, and never refer to a chunk they lack |
| **P43** | Sync with a node, which gets the objects it hosts and no others: the store learns from the broker which objects a device may have, and is told when that changes. The demonstrator's edge is a node ([ActiveObjects.md](ActiveObjects.md#what-the-first-stage-is-made-of)), and without this it stops taking the center's changes once the owed write has arrived. The four steps pass all the same, because only the edge writes to the merge object | `Sync`, `ObjectStoreCore`, `BrokerCore`, `Encoding/BrokerStoreCalls.h` | P08, P15 | **Fable 5.2** | A home device and a node that share one object of several end with the same value for it, in both directions, and both show it as synced. No item of another object reaches the node, but the links of the chain do. An object that is hosted later arrives with its earlier changes. The broker's egress check stays as it is. The system test of P19 gains the direction from the center to the edge |
| **P18** | The demonstrator's components: the merge object, the central object and the caller, in C | `Apps/` directories of their own | P06 | Sonnet 5.6 | ncc builds them, and the caller prints each outcome and each change of state |
| **P19** | System tests: two real installations in CI, a link that is cut by a relay the test runs between them, a hard timeout | A suite and a test program in `Tests/`, `.github/workflows/build.yml` | P08 to P18, UDP | Opus 5.6 | **M1:** the four steps pass in CI, a hang fails, and the kept intent completes once. The loopback exemption covers the two gates and nothing else |

### Wave 4: from a demonstrator to the design

P43, P20, P22, P24 and P41 change `ObjectStoreCore` in the same places, and the first three `BrokerCore`
too. So they run one after another, in that order. P40 is in directories of its own and can run beside
them. Once P20 is in, P42 and P27 run beside P22, because the files are divided: P22 has the store, the
key-event log and its clocks. P27 has the hosting decisions and what is new for tasks, and stays out
of `ObjectStoreCore`. P42 has the calls between machines and the runtime.

After P22, the packages P23, P24 and P46 run beside each other: P23 has the key-event log and the rules, P24 the
store, P46 the sessions. **P41 is built on P24's
branch and merges after it**, because both change how the store keeps its index. P25 is built beside P41, on P24 and
P46's first step: P41 has the existing files of `ObjectStoreCore`, and P25 adds its own. P28, P31 and
P37 start on P27, beside P23, P24 and P46. A thread that did not build P22 reviews it as an
attacker. Its merge does not wait for that review, and M2 does.

| # | Package | Owns | Needs | Model | Done when |
|---|---|---|---|---|---|
| **P20** | Encrypted objects, using the formats of ADR-049 in the services: starting an epoch, wrapping for devices and the recovery key, handing out a wrap; the null cipher is refused | `BrokerCore`, `ObjectStoreCore`, `RuntimeServiceCore` | P19, the encryption thread | Opus 5.6 | A store put back to an earlier state never reuses a nonce, a removed device is not in the next epoch, and the object store never holds plaintext |
| **P21** | The real session: the handshake, new keys at intervals, the replay window, a changed address | `Session`, `GateCore` | P19, the encryption thread | Opus 5.6 | A replayed, altered or reordered datagram changes nothing, and both ends are devices the log names |
| **P22** | The identity's life: add, suspend, lift, remove, name an heir, review held work, the time floor, freshness, pairing by code, *contested*. The broker tells the store, with each commit, which device decides and which head to follow, because the store now takes the deciding device from the object's creation and refuses an heir's writes | `BrokerCore`, `ObjectStoreCore`, `Encoding/BrokerStoreCalls.h` | P19, rules; after P20 | **Fable 5.2** | Each event of [Identity.md](Identity.md#device-lifecycle) is run between real installations, the stolen bag included, and an heir's write is accepted where the device before it is refused. Root-key events are signed by software root keys that say so, until P36: the broker never holds one, and no click stands in for one ([ADR-041](ADR/ADR-041-a-touch-for-sensitive-approvals.md)) |
| **P23** | The switch and the list of accepted algorithms | `BrokerCore`, `Rules`, `Crypto` | P22, signatures | **Fable 5.2** | A forged root event is undone by a switch, in the harness and between installations |
| **P24** | Blobs, chunking, the cache role, pinning, *ready offline* | `ObjectStoreCore` | P22, P40 | Opus 5.6 | A store larger than memory opens and reads. A small edit to a large blob sends a few chunks, and *ready offline* is shown only for what was checked. **Last step, after P27 and P28 have merged:** the runtime tells the store which tasks are pinned, passes on when one is ready, and asks for missing keys. Done when a task made on one device opens on another with the link cut |
| **P40** | Two rows of the platform contract: reading a stored record back by its place, and removing a store. Today the port hands records over only while a store opens, so the object store keeps everything in memory, 1 GiB at most | `Platform`, `Tools/SimulatedPlatform` | Storage, P04 | Opus 5.6 | Both ports pass the same tests, a damaged record is refused when it is read back, and a crash while a store is removed leaves it whole or gone |
| **P41** | What the store may drop: forgetting served intents, by the broker's time and a durable latest forgotten end, and compaction into a new store | `ObjectStoreCore`, `BrokerCore` | P22, P24, P40 | **Fable 5.2** | An intent that was forgotten is refused and never runs again, also after a restart. A simulated crash at every point of a compaction leaves one complete store. Records are kept long enough after an intent's end for P42 to find them. Dropping old versions is P49 |
| **P42** | Looking an outcome up after *needs checking*: how a component asks, what the receiver answers, and the handle freed once the answer is known. Until then such a handle stays unresolved, and every call on it is refused ([ADR-046](ADR/ADR-046-splittable-links-in-the-runtime.md)) | `Runtime`, `RuntimeServiceCore`, `Encoding`, `Tools/NccCore`, `Apps/Nc` | P19, P20 | Opus 5.6 | A lookup never starts the work, and needs the same authority as a retry. It answers *it happened*, with the reply; *it did not and never will*, only from the receiver the intent was first sent to, after the intent's end on that receiver's clock and with nothing forgotten that could hold it, and made durable before it is said, so that a lowered time floor can't start the work after all; or *still unknown*, as from an heir with no record. Tested through every crash and lost reply up to a stated bound |
| **P25** | Off-site backup, the checkpoint, the storage node, recovery | `ObjectStoreCore`, `BrokerCore` | P22, P24, P46 | **Fable 5.2** | All devices lost, and everything comes back from a root key. Stale, incomplete and unknown backups each end read-only. A new machine that no list names can read the backup with a root key, and with nothing less. The recovery key's private half is locked once for each root key and unlocked after a recovery, so what was encrypted for lost devices opens again. The secret for that is a stand-in until P36 |
| **P26** | The second stage: an installation that can be carried to another machine and set up there | `Build/` | P21 | Opus 5.6 | **M2:** the owner runs the four steps on two machines, from written steps. The second machine starts without an identity and joins by an address and short numbers, and each machine makes its own device keys (D19). Then a device is suspended, lifted and removed. After that come backup, the loss of every device, recovery, and opening what was encrypted for the lost devices with the recovery key. The fixture tool asks for these of a running installation, also one without an identity, and signs with the fixture's software root key. No program that ships gets a door for it. CI runs the whole sequence on one machine first |
| **P46** | Sessions with a machine that is not an accepted device: one known only by its key, a broker that starts without an identity, the messages of pairing by code, and a lift that reaches a suspended device by itself | `Session`, `GateCore`, `BrokerCore` | P21, P22 | **Fable 5.2** | An empty machine joins by a code, and somebody in the middle fails to. A flood of strangers stops neither a pairing nor your devices. A suspended device is told of its lift, gets no other item and hands over none. Each kind of session takes a closed list of messages. **Still open:** joining by a code between whole installations with real stores, which gives the system tests a second home device. P53's exchange of locks and P54 are tested on it |
| **P48** | A link of a signing chain says what kind of item it is, inside its hash. An heir takes over up to the first item its store lacks, and no store keeps another device's sent calls, backup manifests or key grants. So today an heir gets nothing that a removed device wrote after the first of those ([ADR-077](ADR/ADR-077-who-decides-after-a-removal.md#what-this-leaves-open)) | `Encoding`, `Sync`, `ObjectStoreCore`, `BrokerCore` | P22, P25 | **Fable 5.2** | A device that sent calls, handed on a key and made backups is removed, and its heir's next write follows its last one. After a total loss the new device writes on in what a lost one decided. A change signed as another kind of item never counts. Someone who did not build it reviews it before the merge |
| **P49** | Old versions go after 90 days (D7): the content of a replaced version, where each version is the whole value. The signed change and its manifest stay. A merge object has no old versions, since its value is all of its operations, so nothing of one is dropped. The first objects where this saves real room are P47's, so it waits for them. An object's creation says whether each version is the whole value | `ObjectStoreCore`, `Sync`, `Encoding` | P41, P47, P48 | **Fable 5.2** | A version that was itself current for 90 days or longer stays (D12). No head and no version inside the period loses content, on random orders of writing, syncing, holding, accepting and clock jumps up to a bound. A version goes only when a later one is whole on the same device. A device that was away longer than the period ends with the same heads, whole. The design is reviewed for security before it is built, and the code before it merges. M2 doesn't need it |

### Wave 5: the rest of the design

These mostly own directories of their own, and run side by side where "Needs" allows.

| # | Package | Needs | Model | Done when |
|---|---|---|---|---|
| **P27** | The workspace, in a library of its own (`WorkspaceCore`), and what the broker enforces of it: petname maps, tasks, sensitivity, the task's deciding device, single-writer objects | P20, P07 | Opus 5.6 | An object has one task and one sensitivity, and a sensitive task is refused a rented node. Marking a task not sensitive, and hosting a sensitive task's object on a node, have a place for a security key's signature. A renewed hosting decision names the approval it rests on, and is refused after that approval's end date or its withdrawal ([ADR-041](ADR/ADR-041-a-touch-for-sensitive-approvals.md)) |
| **P28** | Egress in full, export decisions, the effects journal, approvals, budgets | P27 | **Fable 5.2** | No path sends without a decision, and two siblings can't cause one effect twice, on every simulated order up to a bound. An approval's record has a place for a security key's signature, and a sensitive one without it is refused ([ADR-041](ADR/ADR-041-a-touch-for-sensitive-approvals.md)); a software key signs in tests until P36 |
| **P29** | Agents as principals, revokers, and the audit trail | P28 | Opus 5.6 | An agent reaches its task and nothing else, a revoker ends it at once, and the trail shows its gaps |
| **P30** | Untrusted compute and outside systems as mocks: evidence, policies, running again to check | P28, P46 | Opus 5.6 | *Not trusted*, *not confirmed* and *needs checking* each come from a mock that caused it, an outcome is looked up in the way the mock's interface declares, and a re-run causes no effect. A task's deciding device can limit it to regions, and placement and egress hold to that |
| **P31** | Placement in full: the description of your machines, the constraints, the ranking, the explanation, overrides | P27 | Opus 5.6 | Each constraint of [Execution.md](Execution.md#placement) has a test, and every placement explains itself. **Second step, after P28 has merged:** the runtime hands over the description of your machines, your choice and your weights, says where the data is and how far each machine is, and a component states the hardware it needs. Done when a description, a choice and its removal each change where a call goes, also after a restart. Until then this device comes first and then the reachable ones |
| **P32** | The app's manifest, publishing, countersigning, fused and splittable links between components | P14 | Opus 5.6 | An app of several components starts only if every link matches, and an unsigned one is refused |
| **P33** | Names and source lines beside a component, and faults reported with them | P06 | Sonnet 5.6 | A fault prints a function, a file and a line, and the component's bytes are the same with and without |
| **P34** | Assurance for the cryptography: each primitive against Windows's own on random inputs, in the tests only, and timing measured on the optimized build | Signatures, the encryption thread | Opus 5.6 | Both run for every primitive that Windows also has, and the ones it lacks are listed |
| **P35** | Verifying ECDSA P-256, for signatures made by a TPM or a security key | Signatures | Opus 5.6 | Published vectors pass, malformed keys and signatures are refused, and it is reached only through the algorithm's number |
| **P36** | Hardware keys in the port: the device's two keys, a security key with its PIN, what a machine without them does | P22, P35 | Opus 5.6 | It works on the owner's hardware. CI covers only the machine without key hardware. The TPM is reached through Windows's key store, for keys made in the chip alone. The software key provider, a key that can be exported and a provider that doesn't say it is hardware are each refused, with a test, and nothing falls back to a software key unseen ([ADR-105](ADR/ADR-105-reaching-the-tpm-through-windows.md)). The secret that unlocks the recovery key comes from a security key, only after its PIN, and never together with a signature (D13). The key is reached through Windows's WebAuthn, and Windows Hello, a phone and a passkey in software are refused, with a test (D23). Windows Server 2022 is too old for it, so no security key can be used at such a machine, and it says so. The keys in the chip get a confined process of their own, and a security key is asked by one that isn't confined and lives for one ask ([ADR-146](ADR/ADR-146-who-reaches-the-chip-and-the-security-keys.md)). First comes what needs no hardware: multiplying on P-256 in constant time, on **Fable 5.2**, and strict readers for what a security key says. The chip's process is built after a trial on the owner's chip, because the ADR is opened again if the chip wants more than was found without one. The code is reviewed for security. The first thing tried on the hardware is whether an agreed secret comes out without Windows's own key derivation: if not, the owner is asked again. A key event signed without the PIN is refused, and an approval signed with a touch alone is taken. An approval's touch does not pass as a key event. The algorithm's number and signature format are fixed before the first real identity. Publishing an app needs the touch from here on, and an old approved version can't be published again without one |
| **P37** | The workspace's view, with every state [Failure.md](Failure.md#showing-it-to-you) lists, and how an app's view reaches the screen | P27, P44, P45 | Opus 5.6 | A view on a second installation shows the same workspace, and each state is shown on its object. An app can't draw what passes for NeuronCore's own request for approval. A sensitive request says what is approved and waits for the key; without P36 it says that a software key stands in. Having one security key left is shown. The description of your machines is made with the first workspace, you can type in what nothing measures, choose a machine, and see why one was picked. The first app with a view is used in its frame, and one that imitates a question gets nowhere. **Second part, after P31's second step:** the view of an app that you publish. Its manifest says which component that is, and the view reaches objects of its task and no others. Until then only an app that the fixture tool put there can be opened. The second part also replaces a security key on the screen: before you sign, it lists every approval that ends with the key, and afterwards what waits for a new one. **Last, before the first real identity:** what the old key approved can be approved with the other key first, so that no task and nothing a node runs stops. An amount of money does stop and is asked for anew, because until the key is replaced both amounts could be spent |
| **P44** | Drawing, in a portable library of its own, `Drawing`: a view hands over a list of what to draw and never pixels, because an app's code is interpreted. The list becomes pixels, text is laid out, a point is traced back to what was drawn there, and each thing on it says what it is and what it is called, for accessibility later | P01 | Opus 5.6 | One list gives the same bytes in Debug, under Asan and in every run. A list that is malformed or too large is refused, and its reader is fuzzed |
| **P45** | The display and input row of the platform contract: a surface that takes pixels, keys, text and pointer, on Windows and in the simulated platform, and which confined process holds the window | P40, which changes the same files | Opus 5.6 | Both ports pass the same tests, a program without the row can't open a window or read a key, and no app's process holds one |
| **P38** | Installing and updating, with a floor below which nothing rolls back; reaching a device across NAT, with relays, which went to P64 on 2026-12-26. Also a tool that makes and keeps a publisher's key, and withdrawing an app's version. Before the first installation that somebody keeps: the store with short days (`Tools/ShortDayStore`) gets a store name of its own, so that it can't open a real one | P21; the owner's release key | Opus 5.6 | An update that is cut off leaves a working installation, an older release is refused. **M3** |
| **P47** | Large content from an app: an interface that reads and writes it in parts. P24 can cut, seal and sync it, and no app can make any, since a value is at most 512 KiB. Files of the platform stay out, as [Platform.md](Platform.md#sealed-from-the-platform) says | P24, P28, P31 | Opus 5.6 | An app writes 64 MiB and changes ten bytes in the middle, and only a few chunks are sent. A cut of the power leaves the old version or the new one |
| **P50** | A machine's first start, and backup, on the screen: joining by a code, naming storage nodes, how old the backup is, and coming back from it. Until then only tests and the fixture tool ask the broker for these. It decides how a person brings a node's keys to a device and a device's to a node, which P58 builds | P25, P37, P46, P56, P58 | Opus 5.6 | By pressing and typing, an empty machine joins, and another comes back after every device is lost. Stale, incomplete and unknown backups each say what going on would accept. An app can't imitate any of these questions. M2 needs the joining (D19), and not the rest |
| **P51** | Names that look alike when you approve something. A Cyrillic *а* and a Latin *a* are drawn the same by every font, and a letter that the font lacks is an empty box | P37, P44 | Opus 5.6 | In a question, two different names never look the same, whether by letters of two alphabets, missing letters, invisible characters or being cut short. A name in another alphabet that is like no other is not marked. M2 doesn't need it, and it is in before the first real approval |
| **P52** | Documents and the workspace stop growing for ever. After M2, and first as a design. A merge object is all of its operations, and every signed change stays in an index in memory. First what loses nothing: fewer changes, signatures that a later one covers, an index that isn't all in memory. Condensing itself only if that is not enough | P41, P48, M2 | **Fable 5.2** | The cost of an edit is measured. If edits are condensed, a stolen device's edits can still be taken out up to a limit that the owner chose, a device that was away loses nothing, and all devices show the same value, on every order up to a bound. Reviewed for security before it is built |
| **P53** | Locks of the recovery key that the backup proves. Nobody signs them today, so a stolen device can put enough forged ones on the storage node that the real one is never read after a total loss, and a node can leave them out unseen. The signed backup manifest names them, every home device holds them, and an unlock wraps every epoch for the device and lists what is left. Before the first real identity. M2 doesn't wait for it: its backups hold test data and are made anew | P25, P48 | **Fable 5.2** | The security review's own test with forged locks passes, and locks that a manifest names and a node doesn't give end as *incomplete*. The manifest has room for the locks of more than one recovery key, so that P54 changes no format. Reviewed for security |
| **P54** | A new recovery key, after a root key and its PIN were stolen ([Identity.md](Identity.md#a-disclosed-recovery-key)). First it decides how content from before the change is opened after a total loss. Before the first real identity | P53, M2 | **Fable 5.2** | After the change and the loss of every device everything comes back, from before it and after it, and the old key opens nothing written later by a device that knew of the change. A power cut at any step leaves one key that works. Reviewed for security |
| **P55** | NeuronCore runs on ARM64: a small CI job on an ARM64 Windows runner, and a package that carries ARM64 programs to the second machine. The owner's second machine is one, and the confined services don't start there under x64 emulation. It changes what [ADR-016](ADR/ADR-016-arm64-is-built-not-run.md) said about CI. `Asan` and fuzzing stay on x64 | P26 | Opus 5.6 | The suites pass on ARM64, among them encodings held to the same bytes as on x64, the interpreter's not-a-number and conversions, and the timing tests on the optimized `Crypto`. Every atomic and every piece of shared memory was read for the order it relies on, and the reading is written down. The two-machine test runs in CI on the ARM64 runner alone, and then between the owner's x64 and ARM64 machines. Confinement is the same as on x64 |
| **P56** | Each device knows where the others are. Today an installation is started with one address and uses it for all of them, so three devices don't all reach each other, and a machine that joined by a code finds nobody unless it was started with the right address. It first finds out why a log with many devices that never run slows a simulation down, and whether that can be used against you. Finding machines by themselves, NAT and relays stay with P38 | P46 | **Fable 5.2** | Three installations each reach the two others, also after a restart with no address given. An address is a hint and gives no right, and only accepted devices are told one. Devices that are away cost next to nothing, and a false address from a stolen device costs a bounded number of packets. Reviewed for security. The joining in M2 rests on it (D19) |
| **P57** | Bringing in, publishing and approving an app. The library is there ([ADR-096](ADR/ADR-096-publishing-an-app.md)), and only the fixture tool uses it, so today nobody can put an app of their own into a running installation. It first decides how a package gets in, since NeuronCore is sealed from Windows's files (D16). It also changes [ADR-097](ADR/ADR-097-starting-an-app.md): the manifest says what each component imports and exports, and only an instance takes a component apart, never the runtime, which holds the content keys | P28, P32, P37 | Opus 5.6 | By pressing and typing, a package made by our compiler is handed in, approved on one device and runs on two. Nothing of it runs before that. A component that breaks the reader has an instance and nothing more. A package by another publisher, or by none, never becomes a version of an app you have. The question names the publisher, says when one looks like another you know, and shows what the app asks for that its last version did not. A damaged package or a flood of them costs a bounded amount. Reviewed for security. M2 doesn't need it |
| **P58** | A storage node and a device are introduced by an address and short numbers, as in pairing, and after a fire a node is found by its address and the numbers that you wrote down (D18). Today both sides take the other's whole public keys, which nobody types | P53, P56 | Fable 5.2 | Between whole installations, a node and a device that know nothing of each other are introduced, and a machine in the middle gets nowhere. An empty machine comes back from the addresses, the numbers and a root key's signature. A false node is refused. Reviewed for security. M2 needs the first half, which introduces the nodes that its backup goes to (D19). It doesn't need the second, the numbers for after a fire: there the machine that is lost and comes back is the same one, and the test keeps the nodes' keys on it |
| **P59** | Three things the decision records promise and the code lacks, found on 2026-12-24: a test that holds the numbers in `Apps/Nc/Nc.h` to those in `PCode` ([ADR-001](ADR/ADR-001-the-first-projects.md)), a fuzz target for the printer of P-code ([ADR-005](ADR/ADR-005-the-text-form-as-the-assembler-reads-it.md)), and one shared build target for the apps ([ADR-027](ADR/ADR-027-building-an-app.md)) | — | Opus 5.6, in "Install and publish apps", with a pull request that comes anyway | A number that is changed, added or left out on either side fails the build or a test. Any bytes end in text or in a fault, and what is printed from a component that verifies assembles to the same bytes. The five apps import one file, and their components are byte for byte what they were |
| **P60** | Your first device: a machine that makes a new identity. Found missing on 2026-12-24: only tests and the fixture tool write an inception event, so every way in that the screen has needs an identity that is there already. It makes the device's keys, takes the two root keys, makes the fallback key and the recovery key, and says what to write down. A root key is three credentials on one security key (ADR-146), so setting up two of them takes about twenty touches, and the page has to lead a person through them. Its list of accepted algorithms holds the security keys' (number 4) from the start. Without that an approval by such a key doesn't count and no storage node takes its permit, so a total loss could not be undone | P36, P50, P61 | **Fable 5.2** | By pressing and typing, an empty machine becomes the first device of a new identity, with two security keys, and a second machine joins it. A power cut at any step leaves either no identity or a whole one. No secret is shown or kept that [Identity.md](Identity.md) doesn't name. Reviewed for security. M2 doesn't need it: its first identity is the fixture's |
| **P61** | You unlock a device, not only the device itself. The design says that device keys work only while the device is unlocked ([Identity.md](Identity.md)), and nothing builds that unlock: whoever gets a stolen device running can read what is on it until it is suspended. What you know or carry unlocks the keys themselves, on the device alone and with no server, and the chip limits the guesses. While locked, a device receives and stores encrypted data, and reads nothing and runs no task (D20). The design is [ADR-144](ADR/ADR-144-unlocking-a-device.md), which passed its attack review. The code gets one of its own. It is built with a test's lock first, and nobody relies on the PIN before it was tried on the owner's TPM. Devices from before it are added anew, since their keys were written open, so it merges after M2. The broker tells placement which devices are locked. What a device gave to a node must last while the device is locked for a night, so token lifetimes are settled here too | P50, P53, ADR 146, and P36 for the PIN | **Fable 5.2** | A copied disk, and a device that was started and not unlocked, give no content and sign no change, also after a power cut. A locked device still receives and stores what others wrote, and has it after the unlock. Wrong guesses are bounded by the chip. Other devices don't wait for a locked one to run a task, and work that a laptop placed on a node goes on through the night. Reviewed for security, and in before the first real identity. M2 doesn't need it |
| **P62** | A second fence around every confined process on Windows. Each can write to one registry key of the whole machine, `PlayReady\Troubleshooter`, so one that was broken into can leave content there for another program to send on, past the gate. Found in the review of P57, which writes it into [ADR-025](ADR/ADR-025-the-platform-contract.md) as a limit. The first thing tried is a restricted token beside the AppContainer, in which *Users* and *Everyone* count for denying only. That it closes the key is concluded from the key's list and not measured. The same groups let a process read Windows's own libraries, so whether anything still starts is what the trial is for | P36, P57 | Opus 5.6 | A trial comes before any change to the port. Then every process that is confined starts and works with it, the gate's sockets, the `Screen`'s window and `Chip`'s keys included, on x64 and ARM64. The registry walk in `PlatformTests` finds nothing that a confined process can write but its own, in CI and on the owner's two machines. If the trial fails, ADR-147 says what was tried and what is left. Reviewed for security, and in before an app of a stranger runs for real. M2 doesn't need it |
| **P63** | A new machine and a device find each other on one network, with no address typed. The first number of a pairing names a place, and the two ask for it on the local network ([ADR-152](ADR/ADR-152-finding-a-device-without-an-address.md), [ADR-153](ADR/ADR-153-adding-a-device-without-an-address.md)). The place is decided by the length of the number alone: eight digits never ask at a meeting point. Accepted devices ask the same way for one that moved, **which is left out until the rule of the finding secret is written and looked at (ADR-155)**: the pairing half is built first ([ADR-153](ADR/ADR-153-adding-a-device-without-an-address.md), "What is built"). The port learns to send to every machine on the local network. Asked by the owner on 2026-12-26: the address is the worst part of adding a device | P50, P56 | **Fable 5.2** | On the owner's two machines in one house, the second joins the first by numbers alone. A stranger on that network gets what a machine in the middle gets today. Whether Windows asks before it lets the question through is known. Reviewed for security |
| **P64** | The meeting point: a machine that keeps places and passes on what it can't read. A session is set up through it and then moves to a straight path, which is how a NAT is passed. Each device waits at a place that only your devices can name. A pairing by numbers runs through it with ten digits. It takes over "reaching a device across NAT, with relays" from P38. **It begins with ADR-155:** a session in which only the meeting point proves itself and a device shows a key made for that connection, since today's handshake would hand a meeting point every device's name. That, the rule for the finding secret and the move to a straight path are reviewed, with the cryptography, before code | P63 | **Fable 5.2** | Between whole simulated installations behind routers of each kind: two devices meet, move to a straight path, or stay on the meeting point. A meeting point that drops, repeats or lies stops them and gains nothing else. It keeps nothing, and what it passes on is bounded. Then the owner's two machines in two networks, with a meeting point the owner runs. Reviewed for security. There is no default one before D24 |
| **P65** | Adding a device by a picture: a machine shows a QR code, which NeuronCore draws itself, and both exchanges of ADR-153. Reading one needs a camera, which no port has, so the tests hand the picture's bytes over | P63, P64, D27 | **Fable 5.2** | Both directions between whole simulated installations. A machine in the middle, a stranger who has the picture's bytes, and a picture used twice or after five minutes each get what ADR-153 says and no more. The page that asks can't be read as anything but adding a device. Reviewed for security. A person can use it once a platform with a camera has a port (D25) |
| **P66** | A device says goodbye when it is stopped, shut down or put to sleep. The others tell *off* from *unreachable*, on the screen and in placement, and say how much of its work they hold ([ADR-154](ADR/ADR-154-off-unreachable-and-handing-over.md)) | P56, P50 | Opus 5.6 | A device that said goodbye is tried no more and is left out by placement at once. One that only fell silent is never shown as off. A device that says goodbye and stays harms nothing. How long Windows gives at a shutdown and at a closed lid is measured |
| **P67** | A deciding device hands its role to another by a statement on its own signing chain, when you say so and at an orderly shutdown ([ADR-154](ADR/ADR-154-off-unreachable-and-handing-over.md)). It changes "the deciding device is fixed", which the owner allowed on 2026-12-29 (D26), once the design passes review. The first version did not pass on 2026-12-26. **The second version passed a security review of its design on 2026-12-29.** That allows the trial and the rule in the harness. The handover in the product waits for the trial's answer. It needs a count that putting a store back does not put back, on a device that is marked as keeping one from the day it is added, so it begins with a trial of that count on the owner's machines | P66, the rules as they are since ADR-151, a count in hardware, a security review of each part of the code | **Fable 5.2** | The harness shows over every ordering and both hash orders, with handovers, removals, suspensions, restarts, forked chains and a store put back: devices that hold the same items name the same deciding device or nobody, and with a count that holds no two devices decide the same place. A shutdown cut off at any step leaves one deciding device or a frozen object, never two. An effect is sent once. Reviewed for security |

## Who runs beside whom

- **What takes longest is one chain:** P02, then P11, then P14, then P19. P15 comes before P19 too. A day lost there is a day
  lost at M1. P02 merges its change and intent records first, and its rarer ones after.
- **CI is the brake, not the number of threads.** A push to a pull request that touches code starts seven jobs, five of
  them on Windows, and about twenty jobs run at once. The check took 27 to 38 minutes on 2026-12-26. The suites
  unoptimized and under `Asan`, ARM64 and fuzzing run every night on `main` instead
  ([ADR-150](ADR/ADR-150-ci-tests-side-by-side.md)). A change to Markdown alone runs none. Push when a piece is whole.

**ADR numbers.** Each package has numbers of its own, so that parallel pull requests don't collide. A
number that is not used stays unused.

| Package | ADRs | Package | ADRs |
|---|---|---|---|
| P01 | 042 | P07 | 048, 053 |
| P02 | 043 | P08 | 050, 110 |
| P03 | 044 | P09 | 051 |
| P04 | 045 | P10 | 052 |
| P05 | 046 | P11 | 054, 055 |
| P06 | 047 | P12 to P38 | Two each, in order: 056 and 057 for P12, up to 108 and 109 for P38. P39 has 111, P40 has 112 and 113, P41 has 114 and 115, P42 has 116, P24 has 117 as well, P37 has 128 as well, P43 has 118 and 119, P44 has 120 and 121, P45 has 122 and 123, P46 has 124 and 125, P47 has 126 and 127, P48 has 129, P49 has 130, P50 has 131, shared with P58, P44 has 132 as well, P51 has 133, P52 has 134 and 135, P25 has 136 as well, P53 has 137, P54 has 138, P55 has 139, P56 has 140. P57 has 142, P60 has 143, P61 has 144, P36 has 145 and 146 as well, P62 has 147. 149 is the switch that stands on the fallback key, 150 is CI, and 151 is kept for the fix to the root key rules. P63 and P64 have 152, P63 and P65 have 153, P66 and P67 have 154. P64 has 155 as well, for what a meeting point is sent, and P67 has 156, for its rule. 141 is for building `Crypto` optimized in the test configurations. The plan's own 041 is on approvals |

**Merging, for every thread**

1. A package edits only what it owns. Something needed elsewhere is asked of the thread that owns it.
2. Merge `main` into the branch before merging the pull request, and let CI run on that. Two changes
   that each pass alone can still break together, and nothing on GitHub prevents it.
3. After merging, look at the run on `main`. Whoever turned it red repairs it before anything else. The same holds for
   the nightly run. A change that could break `Asan`, ARM64 or a fuzz target can be tried before it is merged, by
   starting `nightly.yml` by hand on its branch.
4. AGENTS.md rules from R29 are numbered when they merge, not before.
5. Portable code can be read by a second compiler in a Linux container before it is pushed:
   `g++ -std=c++23 -fsyntax-only -I. -I<project> <file>`. On 2026-12-22 g++ 13.3 accepted every `.cpp`
   of `CoreLibrary`, `Crypto`, `PCode`, `Runtime`, `Assembler`, `ComponentWriter` and `NccCore`. It
   is not the build: MSVC in CI is.

## What only the owner can decide

Everything else open in the design is chosen by the package that needs it, and written as an ADR that
the owner can overturn.

| # | Question | Why it is the owner's | Until it is answered |
|---|---|---|---|
| **D1** | May published test vectors be added, with their licence texts? | [Vision.md](Vision.md#open-topics) and AGENTS.md R14 say so | **Answered 2026-12-22:** yes, for those of NIST, of the IETF's RFCs and of Google's Wycheproof. Any other source is asked for |
| **D2** | Does CI build and test Release for `Crypto` and `CryptoTests` alone? | It narrows the decision of 2026-12-19 | **Answered 2026-12-22:** yes, for `Crypto` and `CryptoTests` alone |
| **D3** | Does NeuronCore draw everything itself, or use the platform's controls? | [Workspace.md](Workspace.md#deferred) leaves it open, and it changes what the product is | **Answered 2026-12-22:** NeuronCore draws everything itself, on a surface the port provides. Accessibility and text input are weak at first |
| **D4** | Does "everything written here" hold for ML-KEM and ML-DSA once secrets are real? | AGENTS.md R14 is the owner's rule | **Answered 2026-12-22:** yes. The product uses none of Windows's own cryptography, and R14 stands. Someone independent reviews the cryptography before it protects a real secret, and the owner arranges it (H4). Windows's random number generator stays, which R15 requires. **Answered 2026-12-23:** its key store may be used for keys that stay inside a TPM, and never for keys that Windows holds in software ([ADR-105](ADR/ADR-105-reaching-the-tpm-through-windows.md)). A second exception is D23 |
| **D5** | Must approving something sensitive take more than a click on the screen? | It decides what the owner must have at hand | **Answered 2026-12-23:** a touch of a security key when it is sensitive, a click for the rest. The list in [ADR-041](ADR/ADR-041-a-touch-for-sensitive-approvals.md) was confirmed the same day, and so were two more points: a touch is enough without the PIN, and an approval ends when the key that gave it is removed. Both were built that way |
| **D6** | Which font does NeuronCore ship? | Content under a licence needs the owner's approval (AGENTS.md R14) | **Answered 2026-12-23:** one under the SIL Open Font License, with its text. The owner chose IBM Plex Sans and Plex Mono the same day (ADR-132, with P44) |
| **D7** | How long are old versions of your data kept? | What is dropped can't come back | **Answered 2026-12-23:** 90 days. The number is a suggestion that nobody measured, so it is kept easy to change. It bounds only what P49 can drop. Documents and the workspace keep every edit until P52 |
| **D8** | Does adding a machine take a second number, typed on that machine? | It is one step more than the design described | **Answered 2026-12-23:** yes, as P46 built it. The new machine then also knows whom it joined |
| **D9** | What is a suspended device told when its suspension is lifted? | It still proves itself with a key that may have been stolen | **Answered 2026-12-23:** only the lift, and what the lift rests on, as P46 built it. The rest follows once it has a new key |
| **D10** | What does a backup node do while your root keys are contested? | A copy can't be undone, and a lockout can | **Answered 2026-12-23:** it refuses a security key alone. Reading then takes the fallback key as well, or whoever runs the node |
| **D11** | May one Windows machine play both backup nodes for M2? | It decides what the owner has to provide | **Answered 2026-12-23:** yes. M2 then shows that recovery works, and not that the two nodes are independent, and its report says so |
| **D12** | Do versions that were current for a long time stay beyond the 90 days? | It decides how late a theft can still be undone | **Answered 2026-12-23:** yes, those that were current for 90 days or longer. That is about four a year for each object at most |
| **D13** | What unlocks the recovery key after all devices are lost? | It decides what the owner has to keep | **Answered 2026-12-23:** a secret from the security key, and no printed code. It is the secret that the key gives after its PIN, as [Identity.md](Identity.md#deferred) asks. Losing both security keys then loses what only the recovery key opens. The independent expert reviews it (H4) |
| **D14** | When is a way to condense documents designed? | It competes with M2 for the same code and the same review | **Answered 2026-12-23:** after M2 (P52). Until then documents grow, which does no harm to test data |
| **D15** | What does the second machine of the two-machine test run on? | The owner's is an ARM64 PC, and nothing had run on that processor | **Answered 2026-12-23:** ARM64 programs, built and tested in CI too (P55). It changes the decision of 2026-12-20 that CI doesn't build ARM64 |
| **D16** | May an app's package come in from Windows, one for each press of yours? | NeuronCore is [sealed from the platform](Platform.md#sealed-from-the-platform), and this is the first way in | **Answered 2026-12-24:** yes, one app each time you press a button. A small Windows program sends one app file, NeuronCore opens no file of Windows's itself, and nothing runs before you approve it. Anything wider, such as your own files, is a new question |
| **D17** | What happens when the window is closed? | It decides whether your devices go on working unseen | **Answered 2026-12-24:** everything stops, as it was built |
| **D18** | What do you write down to come back after losing every device? | It decides what the owner has to keep | **Answered 2026-12-24:** beside each node's address three numbers, 65 characters: one of 25 for the identity, and one of 20 for each of the two storage nodes. A wrong machine at an address then learns nothing |
| **D19** | May the two-machine test copy installations from one machine to the other? | It decides what M2 waits for | **Answered 2026-12-24:** no, and this goes before anything else in the test. Typing the other machine's address is fine for now. The root keys stay the fixture's, since the product has none before P36: they stand for the security keys that a person carries |
| **D20** | What may a device do while you haven't unlocked it? | It decides which keys lie open on a device that is on and unattended | **Answered 2026-12-24:** it receives and stores encrypted data. It doesn't read it, and runs no tasks |
| **D21** | May a home device unlock itself when it starts? | A home device holds every key and hands keys to the others | **Answered 2026-12-24:** no, it needs the PIN. Only nodes and cache devices unlock themselves, so there is no home server without a screen |
| **D22** | Is a suspended or removed device told, so that it locks? | A stolen device that is still unlocked stays open until it locks | **Answered 2026-12-24:** yes. The thief then sees that you noticed |
| **D23** | May NeuronCore reach a security key through Windows's own WebAuthn? | Windows's cryptography then carries the recovery secret from the key to the PC, which R15 forbade | **Answered 2026-12-24:** yes, for security keys only ([ADR-145](ADR/ADR-145-reaching-a-security-key-through-windows.md)). Windows Hello, phones and passkeys kept in software stay out, and all other cryptography stays our own |
| **D24** | Who runs the default meeting point, and from when? | Whoever runs it answers for a service that sees people's network addresses and when their devices are on ([ADR-152](ADR/ADR-152-finding-a-device-without-an-address.md)). The owner accepted on 2026-12-26 that there is one, and that running your own stays possible. **Decided by the owner on 2026-12-26: nobody yet, the owner later**, as ADR-152 proposes | The default list is empty, and the only meeting point is one the owner runs on a test network |
| **D25** | Is a phone a full device with a port, or a narrow client, and when? | [Vision.md](Vision.md#open-topics) left it open, and the plan leaves a phone out. Reading a picture, and the owner's example of a phone that adds a PC, wait for it | **Decided by the owner on 2026-12-29: a full device.** The phone gets its own port and can run tasks, after milestone 2, and no port work begins before. It is in no package yet. The stores' published rules were read on 2026-12-29 for an app that runs apps which arrive by sync as P-code: Google Play allows code that runs in an interpreter, under conditions. Apple's guideline 2.5.2 reads against it, its licence agreement (3.3.1 B and C) allows interpreted code only within the app's advertised purpose and asks for Apple's written approval for features that arrive another way, and the rules for the European Union do not loosen this. So an iPhone as a full device is not sure, and is settled with Apple before its port is begun |
| **D26** | May what a device decides change hands without that device being removed? | [Objects.md](Objects.md#the-deciding-device-is-fixed) says no, and says why. [ADR-154](ADR/ADR-154-off-unreachable-and-handing-over.md) proposes a handover that the deciding device itself writes | **Decided by the owner on 2026-12-29: yes, once the design passes review.** ADR-154 has a second version of the handover, whose design passed a second security review on 2026-12-29. P67 begins with a trial of a count in the TPM. Whether a phone can hand back depends on that count, and is put to the owner with the trial's result |
| **D27** | When a new machine shows a picture and a device reads it, is anything typed? | Typing nothing lets a new machine join whoever saw its screen first, which is the case the second number was kept for on 2026-12-23 (D8). [ADR-153](ADR/ADR-153-adding-a-device-without-an-address.md) proposes: nothing on one network, the second number of six digits where the two meet at a meeting point. **Decided by the owner on 2026-12-26: as proposed, six digits only across networks** | P65 builds the other direction, where a device shows the picture and the code stays |

## What only the owner can provide

| # | What | For |
|---|---|---|
| **H1** | Two Windows machines on one network, and an administrator on them. The owner has both, an x64 and an ARM64 PC | P26, and M2 |
| **H2** | A machine with a TPM, and two FIDO2 security keys with PINs. The owner has the machine and not yet the keys | P36 |
| **H3** | A release key, kept by the owner, and a code-signing certificate if Windows is to trust the installer | P38 |
| **H4** | An independent expert to review the cryptography, whom the owner arranges. The blinding of ADR-146 is our own use of a known method and is theirs to read. Set aside by the owner on 2026-12-24 until real use comes near. Until then there is only test data | Any real secret |
| **H5** | An ARM64 machine. The owner has one: it is the second machine of the two-machine test | P55, and any claim that NeuronCore runs there |

## To look at once hardware keys work

**The security key as the proof when a device is added.** The owner's idea, 2026-12-24, and not an order to build it.
You would plug the security key into the new machine, where it signs, in place of typing the numbers of
[ADR-076](ADR/ADR-076-the-owners-door.md). The key signs and never leaves its hardware, so nothing is handed over. It
comes after P36, and what is looked at first is:

- **How the new machine knows which identity it joins.** It can check that a key log it is handed names the plugged-in
  key as a root key. That says nothing about whether the log is up to date, or whether that root key was replaced since.
- **What the new machine could do with the key.** A security key has no display, so it signs what the machine it is
  plugged into asks for. Today that is a device you already trust. Here it is the one you know least, and it gets the PIN.
- **What is still typed.** The address stays until P38.

## The weak points

- **No one here can run Windows but CI.** Confinement, IPC and UDP are seen working only on the
  runner, which is Windows Server 2025. The floor, Windows 11 and Server 2022, is not tested.
- **M2 rests on ARM64 too** (D15), where CI runs the suites that can differ since 2026-12-24. ARM64 orders memory more weakly than
  x64, so shared memory and atomics that are right on x64 only by luck fail there, rarely and without
  a build error. No sanitizer runs there. A green CI run shows little about such a fault.
- **The rules and the services can drift apart.** The harness proves the rules, and a service that
  feeds them the wrong facts is still wrong. P11, P14 and P15 are therefore tested on the simulated
  port and not only on their own.
- **P02 is a bottleneck by design.** A format changed after wave 2 touches every service, so P02 lists
  every record the later packages need, even those it does not encode yet.
- **Everything is reviewed by the kind of author that wrote it.** That is accepted for a prototype on
  fixture keys, and is the reason H4 stands before any real secret.
