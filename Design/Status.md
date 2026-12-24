# Status

**As of:** 2026-12-22, with the code at commit `50aa0f1`. This document says how much of the design
is built. It decides nothing: where it and another document or the code differ, this one is wrong. A
change that builds something listed here updates its row and the date above.

It was written by reading the design documents, the ADRs and the code. The last CI run on `main` at
that commit passed. CI builds and runs x64 in Debug, Asan and Fuzz, and ARM64 in Debug
([ADR-139](ADR/ADR-139-arm64-is-built-and-run.md), which says what is not shown there). Release is
built there for cryptography alone.

## In short

The tools that make a component, and the machine that verifies and runs one, are built. The
distributed system the design is about has its launcher and its first service, the object store,
and nothing joins the runtime to the port yet.

## What is built

| Part | State | Where |
|---|---|---|
| **The compiler, ncc** | Stages 1 to 3c, several errors from one compile, and four warnings. Optimization and debugging are deferred. | `Tools/NccCore`, `Tools/Ncc`; [Compiler.md](Compiler.md#the-stages) |
| **The C library** | What stages 1 to 3b add, the `float` and `double` mathematics included | `Apps/Libc`; [ADR-024](ADR/ADR-024-stage-3b-library.md) |
| **The assembler and the component writer** | Built | `Tools/Assembler`, `Tools/Pasm`, `Tools/ComponentWriter` |
| **P-code, the verifier and the interpreter** | Built, with calls across an interface inside one instance. Only tests and fuzz targets run a component: no program hosts one yet. | `PCode`, `Runtime`; [ADR-009](ADR/ADR-009-calls-across-an-interface.md) |
| **The Windows port** | In part, [below](#the-windows-port) | `Platform`; [ADR-025](ADR/ADR-025-the-platform-contract.md) |
| **Cryptography** | BLAKE2b, hashes that say their kind, constant-time comparison, signatures with Ed25519 and, for the fallback key, SLH-DSA, checking ECDSA on P-256 for hardware keys, checking a security key's signature and what it says about the touch and the PIN, which no real key has made yet, the content cipher and key wrapping, which the services use since P20, and the session's handshake and cipher, which sessions use. Nobody but the author has reviewed it. | `Crypto`; [ADR-003](ADR/ADR-003-blake2b.md), [ADR-008](ADR/ADR-008-a-hash-and-its-kind.md), [ADR-030](ADR/ADR-030-ed25519.md), [ADR-031](ADR/ADR-031-the-fallback-keys-signature.md), [ADR-102](ADR/ADR-102-checking-ecdsa-on-p-256.md), [ADR-103](ADR/ADR-103-how-a-p-256-key-and-signature-are-written.md) |
| **The session between machines** | The cookie's round trip, the handshake, new keys each hour, following a machine to a new address, resending, splitting and the outcomes. Everything is encrypted, and each end proves which device it is, or that it holds the key of a machine this one was told of: such a machine is a peer of a kind of its own, with its own bounds and its own closed list of messages, which is empty until backup and the outside systems fill it. The identity broker uses it. It has run on a simulated link only, and no independent expert has reviewed it. | `Session`, `Encoding/Datagram.h`, `Encoding/SessionCertificate.h`; [ADR-052](ADR/ADR-052-datagrams-and-the-session.md), [ADR-074](ADR/ADR-074-who-is-at-each-end-of-a-session.md), [ADR-075](ADR/ADR-075-new-keys-and-a-new-address.md), [ADR-124](ADR/ADR-124-a-session-with-a-machine-known-by-its-key.md) |
| **The network gate** | The first stage's: cookies, the pieces of a message, limits on what one sender and all of them may cost, and sending for the broker. It has run on simulated machines only, against a stand-in for the broker. | `GateCore`, `Gate`; [ADR-051](ADR/ADR-051-the-network-gate.md) |
| **A simulated platform**, for tests | Built. It confines nothing. The launcher and the identity broker are tested on it. | `Tools/SimulatedPlatform`, `Platform/Program.h`; [ADR-045](ADR/ADR-045-a-simulated-platform.md) |
| **Identity broker** | Built: it judges the log with the rules, checks tokens and hosting decisions, signs and numbers its chain, makes the egress check, and talks to another broker. It starts key epochs, wraps their keys and hands one out later ([ADR-072](ADR/ADR-072-who-starts-a-key-epoch-and-who-is-given-its-key.md)), which no independent expert has reviewed, so it is not for real secrets. Its own keys lie open in the store. It has run only in a simulation, with stand-ins for the other services. | `BrokerCore`, `Broker`; [ADR-050](ADR/ADR-050-what-the-broker-checks-and-signs.md), [ADR-110](ADR/ADR-110-what-two-brokers-say.md) |
| **Device lifecycle** | Partly built. The broker takes what the person asks about their devices: it suspends another device, and prepares and takes the events a root key signs: add, lift, remove with an heir, name an heir, accept held work. A lifted device makes a new working key. An heir writes what the removed device decided, from where its own store ends. Suspend, lift, add, remove and the stolen bag run between two simulated installations. A lift reaches a suspended device by itself when a device that holds it can dial that device ([ADR-124](ADR/ADR-124-a-session-with-a-machine-known-by-its-key.md)), and at its own screen otherwise. Root keys are software keys of the fixture tool. The screen sends the requests. A key is handed to another device only while this device's view of the log is fresh. A machine with an empty store starts: its broker makes the machine's keys and serves nothing ([ADR-125](ADR/ADR-125-a-broker-without-an-identity.md)). It joins by a code: you open a pairing at a device you sit at, type its address and number at the new machine, type the machine's code at the device, and bring the device's second number back; once a root key has signed, the machine takes the key events and starts again as a device. This runs between simulated brokers with a stand-in for the store, never against the real store or on two machines, and no screen asks for it yet. Simulated only, and built on Linux only. | `BrokerCore/OwnerDoor`, `IdentityDesk`, `KeyRenewal`, `Orders`; [ADR-076](ADR/ADR-076-the-owners-door.md), [ADR-077](ADR/ADR-077-who-decides-after-a-removal.md) |
| **The runtime's service** | Serves a call to an active object in a fresh instance, commits its write with the answer in one step, finishes the intents an object kept, says what became of a write whose outcome was unknown ([ADR-116](ADR/ADR-116-looking-an-outcome-up.md)), and starts the programs an installation's record names. It seals content under an epoch's key and its own records under the device's ([ADR-073](ADR/ADR-073-what-the-runtime-service-seals.md)); not for real secrets until an independent expert has reviewed it. Tested against a model of the broker, the store and the launcher, and on the simulated platform. Not yet run with the real ones. | `RuntimeServiceCore`, `RuntimeService`; [ADR-060](ADR/ADR-060-the-runtime-service.md), [ADR-061](ADR/ADR-061-what-an-instance-is-provided.md) |
| **Installing and publishing apps** | An app's manifest, publishing it as a version of an object, countersigning somebody else's, and the check of every link before anything of it starts. Fused components share an instance. Tested on Linux, with a pair compiled by ncc between two simulated installations. No tool publishes into an installation that runs: only the fixture tool and the library do. | `Encoding/AppManifest.h`, `RuntimeServiceCore`, `BrokerCore`; [ADR-096](ADR/ADR-096-publishing-an-app.md), [ADR-097](ADR/ADR-097-starting-an-app.md) |
| **The fixture tool** | Writes the starting state of the first stage's two installations. Its keys are public | `Tools/FixtureCore`, `Tools/Fixture`; [ADR-066](ADR/ADR-066-the-fixture.md) |
| **The merge types** | Counter, register, set, map and sequence, and the bytes of a change's operations, as a library that the workspace uses. | `Merge`; [ADR-048](ADR/ADR-048-the-merge-types.md), [ADR-053](ADR/ADR-053-the-content-of-a-change.md) |
| **Tasks and the workspace** | A task is sensitive until a root key's signature says otherwise. A node hosts nothing of a sensitive task without one, and a rented node nothing at all. The deciding device's broker issues, renews and ends hosting decisions. Until security keys are here, a software root key signs. The workspace, the body of a task and folders of names are merge objects in a library, tested on two simulated stores and shown on the screen, below. | `BrokerCore/TaskDecisions.h`, `Encoding/Approval.h`, `WorkspaceCore`; [ADR-086](ADR/ADR-086-where-what-you-decide-about-a-task-lives.md), [ADR-087](ADR/ADR-087-the-workspace-as-merge-objects.md) |
| **Placement** | The scheduler filters the machines it is given by the six constraints, ranks the rest, and says why. The description of your machines, your weights and the machine you chose are a library. The runtime asks about the hosts of an active object only, and does not read that library's objects yet, so in practice this device comes first and then the reachable ones. No screen shows the explanation. | `PlacementCore`, `Placement`, `WorkspaceCore/Machines.h`, `WorkspaceCore/PlacementChoices.h`; [ADR-094](ADR/ADR-094-how-placement-chooses-and-says-why.md), [ADR-095](ADR/ADR-095-the-description-of-your-machines.md) |
| **Egress and the effects journal** | The broker reads an instance's task from its creation and holds every object a call names against it. A task's object is served by its deciding device's broker: it keeps export decisions and approvals of effects, takes each intent as a write before anything is sent, sends an effect once across a crash and an heir, and enforces an approved amount; a budget is only counted. Data leaves from the device that holds it, with the deciding device's permit, field by field. Tested on simulated machines with a stand-in for the outside: the product has nothing to send through yet, and no screen asks or shows any of it. The runtime does not hand orders over yet. | `BrokerCore/EffectsJournal.h`, `BrokerCore/Outside.h`, `Encoding/Effect.h`; [ADR-088](ADR/ADR-088-the-label-of-an-instance-and-the-effects-journal.md), [ADR-089](ADR/ADR-089-export-decisions-approvals-of-effects-and-amounts.md) |
| **Apps** | A first one, which prints a line, one with a view, and the demonstrator's three, which have run only on the interpreter with a test answering their calls. The runtime service provides the interfaces they import, and has not run them yet. | `Apps/Hello`, `Apps/Board`, `Apps/Tally`, `Apps/Ledger`, `Apps/Caller`; [ADR-027](ADR/ADR-027-building-an-app.md), [ADR-068](ADR/ADR-068-what-an-active-object-is-handed.md), [ADR-069](ADR/ADR-069-the-demonstrators-components.md) |
| **Launcher** | Built: it starts the services confined, starts instances for the runtime, starts again what ended, and stops everything. The system tests start two real ones with their services on one machine; between two machines they have not run. A service that hangs is not noticed. | `LauncherCore`, `Launcher`; [ADR-056](ADR/ADR-056-what-the-launcher-starts-and-grants.md), [ADR-057](ADR/ADR-057-what-is-started-again.md) |
| **Object store** | The service: what it keeps, the order it writes in and when it answers. It keeps epoch records and key grants and refuses unsealed content. It holds places in memory and reads items back, so it can be larger than its memory; opening still reads all of it ([ADR-080](ADR/ADR-080-the-index-holds-places-and-not-bytes.md)). Large content is cut by what it holds, under a secret, and padded ([ADR-081](ADR/ADR-081-how-large-content-is-cut.md)), but no app can write any yet. A cache device's store takes versions without their content, fetches what is read or pinned from any device, and says when a task is ready offline ([ADR-117](ADR/ADR-117-what-a-cache-device-keeps.md)); the runtime does not state yet what is pinned. Not yet: dropping what nothing needs | `ObjectStoreCore`, `ObjectStore`; [ADR-054](ADR/ADR-054-what-the-object-store-keeps.md), [ADR-055](ADR/ADR-055-when-the-object-store-answers.md) |
| **Sync** | Object stores of your devices take from each other what they lack, check all of it, and tell the runtime which devices hold a change. Tested on the simulated platform only: no two real machines yet. A node is sent only what is placed on it, which is tested with a stand-in for the broker. Stores that keep different key events, because the rules left some out, still end with the same changes; that too is tested with a stand-in. Not yet: the broker's side of either, large blobs | `Sync`, `ObjectStoreCore`; [ADR-062](ADR/ADR-062-what-object-stores-say-to-each-other.md), [ADR-063](ADR/ADR-063-how-a-sync-round-runs.md), [ADR-118](ADR/ADR-118-what-a-node-is-sent-by-sync.md), [ADR-119](ADR/ADR-119-how-sync-with-a-node-was-tested.md) |
| **Storage nodes, backup and recovery** | A machine without an identity serves the machines its person names as a storage node: it keeps what they send under its own byte store and reads none of it. A home device backs up to one node and tells a second, the checkpoint, how far it got; a manifest is a signed link of the device's chain and is published only after everything it names was read back. After the loss of every device, a new machine reads the nodes with a permission a root key signs, becomes a device, takes everything back through sync and judges the backup verified, stale, incomplete or unknown; anything but verified only reads until the person goes on. **Not built: the recovery key**, so what was encrypted for the lost devices comes back and can't be opened, and a new recovery key. A contested identity is not recovered. Built by g++ on Linux only; writing the backup and coming back have not had their security review. | `BrokerCore/NodeHost.h`, `BrokerCore/Backup.h`, `BrokerCore/Recovering.h`, `BrokerCore/Restoring.h`, `ObjectStoreCore/NodeKeeper.h`, `ObjectStoreCore/BackupReading.h`; [ADR-082](ADR/ADR-082-the-storage-node-and-who-may-use-it.md), [ADR-083](ADR/ADR-083-the-backup-and-coming-back-from-total-loss.md) |
| **System tests** | The demonstrator's four steps between two whole installations: on the simulated platform over many seeds, with processes ended and power cut, and once with two real launchers over loopback. Reconciling is shown from the edge to the center only. | `Tests/SystemTests`, and to watch it [Demonstrator.md](Demonstrator.md); [ADR-070](ADR/ADR-070-the-system-tests.md) |
| **The screen** | A confined process with the window, started with `--screen on`. It shows the tasks, their objects, names given apart side by side, and your devices, with each state on its object. You add tasks, name things, and decide who hosts what, which devices are suspended or removed, and what is sensitive. NeuronCore's own questions are marked where no app draws, and worded from the bytes that get signed. In them no two different names look the same, and a name that looks like one you have is said to be another. In the product nothing signs with a root key yet, so what takes one can't be approved. It writes with IBM Plex. An app that has a view shows it in a frame of its task, and gets the keys and presses that are its own; only a view the fixture tool set up can be opened. Tested on the simulated platform; nobody has sat at a real one. | `ScreenCore`, `Screen`, `Views`, `RuntimeServiceCore/WorkspaceHost.h`; [ADR-106](ADR/ADR-106-the-screens-process.md), [ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md), [ADR-133](ADR/ADR-133-names-that-look-alike.md) |
| **Drawing** | A list of what to draw becomes pixels, with its text laid out, a point traced back and the whole told in words. It reads fonts out of their files. The screen uses it. | `Drawing`; [ADR-120](ADR/ADR-120-what-a-view-hands-over-to-be-drawn.md), [ADR-121](ADR/ADR-121-from-a-list-to-pixels.md), [ADR-132](ADR/ADR-132-the-font.md) |
| **Fuzz targets** | The component reader and the description reader | `Fuzz`; [ADR-022](ADR/ADR-022-fuzzing-the-component-reader.md) |

### The Windows port

| Row | State |
|---|---|
| Waiting, clocks, randomness, memory, console, start-up | Built |
| Channels | Built |
| Processes and confinement | Built |
| UDP | Built, with the network grant ([ADR-037](ADR/ADR-037-udp-on-windows.md)) |
| Storage | Built ([ADR-035](ADR/ADR-035-byte-stores-on-windows.md), [ADR-112](ADR/ADR-112-a-damaged-store-is-refused.md), [ADR-113](ADR/ADR-113-reading-back-and-removing.md)) |
| Display and input | Built ([ADR-122](ADR/ADR-122-a-window-keys-and-the-pointer.md)). `Screen` uses it |
| Hardware keys | Not in the contract, and not in the first stage |

## What is design only

| Part | Document |
|---|---|
| Identity, capabilities and the key-event log | [Identity.md](Identity.md) |
| Objects, sync and consistency | [Objects.md](Objects.md) |
| Active objects and hosting | [ActiveObjects.md](ActiveObjects.md) |
| Egress and checking results | [Execution.md](Execution.md) |
| Intents, retries and the evidence for an outcome | [Failure.md](Failure.md) |
| The services | [Platform.md](Platform.md#what-neuroncore-is-on-a-machine) |
| Agents, the effects journal, approvals to spend, and opening the view of an app you publish | [Workspace.md](Workspace.md) |

## What the first prototype still needs

[ActiveObjects.md](ActiveObjects.md#what-the-first-stage-is-made-of) says what the first stage is
made of. Of that, the compiler, the verifier, the interpreter and confinement on Windows exist.
Still to be built:

- **The rules that decide authority and commitment, as code, with the harness that runs them
  against every ordering.** [Vision.md](Vision.md#open-topics) names this as the next design step.
  It needs no port.
- The canonical encodings of key events, tokens, changes and calls.

## Waiting for the owner

On 2026-12-22 the owner reviewed every point that ADR-001 to ADR-029 had left to confirm, the
sections that were still drafts, and the default sizes of a component's stack, call area and frame
slots in `Tools/NccCore/Compiler.h`, and accepted them as written.

An ADR written after those says in its status whether it still waits for the owner. What only the
owner can decide next is in [BuildPlan.md](BuildPlan.md#what-only-the-owner-can-decide).
