# ADR-146 — Who reaches the chip and the security keys

**Status:** proposed for package P36, 2026-12-24. **Not yet reviewed by the owner, and it needs an attack review before
any code.** Nothing is built. What was measured, and what was only read, is under
[What was tried](#what-was-tried).

## Context

The identity broker holds the device's keys and is confined as tightly as any service: no file, no socket, no part of
Windows beyond its channels ([Platform.md](../Platform.md#confinement)). It is also the process that reads what
other devices send, once it has checked who sent it. Two kinds of key hardware now have to be reached, and trials
showed that the broker can reach neither as it is:

- **The chip**, for the device's own keys ([ADR-105](ADR-105-reaching-the-tpm-through-windows.md)). Windows's key store
  refuses a confined process until it is given two capabilities and a folder that it can write.
- **A security key** ([ADR-145](ADR-145-reaching-a-security-key-through-windows.md)). Windows refuses every process in
  an AppContainer, whatever it is given.

They differ in how they are used. The chip signs for every change the device makes, all day. A security key is asked a
few times a year, with the person sitting there.

## Decision

**Each gets a process of its own, and the broker stays as confined as it is.**

| Process | Runs | Confined | Channels, beside the launcher's | Holds |
|---|---|---|---|---|
| **`Chip`** | As long as the broker | Yes, with two capabilities and its own folder more than the others | The broker | Nothing between two asks |
| **`SecurityKey`** | For one ask | **Not in an AppContainer.** With what else a process can give up | The broker | Nothing: it ends with its answer |

A machine without a chip has no `Chip`. Only an installation that a person sits at ever starts a `SecurityKey`
(`--screen on`), and only while its `Screen` runs.

### The chip's process

- **It is granted the key store** (`ProcessGrants::keyStore`), and no other process is. On Windows that is the
  capabilities `lpacCryptoServices` and `registryRead`, and the folder of its AppContainer's profile, where Windows
  keeps such a process's keys. The profile's registry key stays closed.
- **It answers five asks, each of one fixed size:** make a key of a named use with an authorization, sign 32 bytes,
  agree a secret with a point, delete a key, and say how the chip stands. A key is named by 16 bytes that the broker
  drew. Whatever else arrives ends the process.
- **It carries out ADR-105's checks**: the named provider, that it says hardware, that the key can't be exported. A
  use is fixed when the key is made, so a key for signing never agrees a secret and the other way round.
- **A key's use says whether it has an authorization**, and stands in the key's name in the key store. There are five
  uses: the device's signing key, its unwrapping key and the lock key of a PIN have one; the standing key and the lock
  key of a device that unlocks itself have none (ADR-144). An ask to make or to use one of the first three without an
  authorization is refused before the chip is asked, and so is one of the last two with one. So a mistake in the
  broker can't make a device key that works for anybody, and doesn't cost one of the chip's tries.
- **It keeps no authorization.** The broker sends it with each ask ([ADR-144](ADR-144-unlocking-a-device.md)), and the
  process wipes it before it answers. An agreed secret is wiped likewise. Its memory gets the same two duties as the
  broker's: locked in memory, left out of dumps.
- **It ends when the device locks, and starts again with the broker.** A locked device needs it too: the standing key
  signs for its sessions. All authorizations are then gone from both processes and from the channel between them.
- **An authorization travels between the broker and `Chip` and nowhere else.** It is never in a message to the
  launcher or the runtime. The PIN itself comes through the `Screen` and the runtime, as ADR-144 has it.
- **Its profile is never made anew.** Windows keeps the keys in it, and a trial showed that they go with it. The port
  makes a profile anew today when it finds one that it hasn't closed. For this program it refuses to start and says why,
  because the other way ends the device without asking anybody.
- **It isn't replaced alone.** When it ends by itself, everything is started again, as when the broker ends
  ([ADR-057](ADR-057-what-is-started-again.md)). The device is then locked.

### The security key's process

**It starts for one ask and ends with it.** The broker asks the launcher for one (`AskSecurityKeyProcess`, 11 bytes with
a number, as the runtime asks for an instance), and gets the channel to it. The launcher refuses while one runs, while
no `Screen` runs, and after the sixth in a minute.

**It reads one record from the broker, always of one size.** There are three:

| Ask | The broker gives | It gives back |
|---|---|---|
| **Make a root key** | 32 random bytes, as the name of the key's owner | What the security key said, unread |
| **Sign** | The hash to sign, whether the PIN is required, and the IDs of the keys that may, at most 8 of 255 bytes | The same |
| **Give a secret** | The salt, 32 bytes, and the IDs. ADR-136 and ADR-144 each say how theirs is made, under labels that differ | The secret, and the same |

- **The name the keys are made for is a constant in this program**, and no ask carries it. So no broker, taken over or
  not, can use this process to have a person sign in to a web site.
- **Asked for a secret, it names a fixed challenge of its own** beside the salt, a text that says so and is no hash. A signature that
  comes with a secret can therefore never be one on an event, and that no longer rests on the broker. It replaces the
  hash that ADR-145 had for this. Asked for a signature, it never asks the key for a secret.
- **It writes the client data itself**, from a fixed text and the hash.
- **It doesn't read what the security key said.** A USB stick can say what it likes, and this is the last place to
  parse it. It checks each size against a bound and passes the bytes on. The strict readers of ADR-103, for DER and
  COSE, run in the broker, and not in the port as ADR-103 and ADR-104 have it. The one thing it looks at is which way
  the answer came, which Windows says (ADR-145): anything but USB or NFC is refused.
- **Windows's window belongs to the `Screen`'s.** The launcher gives the process the number of the `Screen` process, and
  it looks up that process's window itself. No window's number passes through a confined process.
- **It gives up what it can:** administrator rights and every privilege, starting other processes, code made at run
  time, code of other programs loaded into it, the clipboard. It inherits its channel and nothing else, in a job that
  ends it.
- **It ends after two minutes, or when the broker's channel closes**, and takes Windows's window with it.

### What each is worth to an attacker

| Taken over | What they can do |
|---|---|
| **The broker** | With `Chip`: use the device's keys, as they could if it held them, delete them, and lock the chip with wrong authorizations, for everything on the machine. With `SecurityKey`: have Windows ask for a touch and a PIN, six times a minute, under NeuronCore's name. **A person who answers signs whatever hash the broker chose, or hands it the recovery secret.** That is so in any design in which the broker names what is signed. The screen says what is asked, and somebody who asked for nothing should press *Cancel*: the manual has to say so |
| **`Chip`** | Use the keys whose authorization passes through it, while the device is unlocked. Keep something in its folder over a restart. Not reach the network, the store or another process |
| **`SecurityKey`** | Everything a program of this account can: read its files, use the network, open the memory of NeuronCore's other processes. **That is as bad as the launcher.** So it reads one record of one size, and what comes from outside it doesn't read |

**So the launcher is no longer the one process that isn't confined.** There are two, and the second is there only while
a person is asked for a security key.

### What the launcher reads now

One call from the broker, of the same size and shape as the runtime's. It holds no key and no secret still, and what is
signed never passes through it.

## What was tried

On 2026-12-24, on GitHub's machines, whose account is an administrator: Windows Server 2025 on x64 and Windows 11 25H2
on ARM64, and for the security key Windows Server 2022 as well.

**The key store, with software keys. None of these machines has a chip**, so whether the chip's provider asks for the
same is open:

| A process confined as the broker, and | |
|---|---|
| Nothing more, or one of the two capabilities | Can't open the key store |
| Both capabilities, its folder closed | Opens it, and can't make a key (`0x80090011`) |
| Both capabilities, its folder open, its registry key closed | Makes a key, finds it again in a later process, agrees a raw secret |
| The same, with its profile made anew | The key is gone |
| A key made outside | Can't be opened |

**A security key, with none plugged in.** What counts is that Windows's window appeared, and that the asker got an
answer when it cancelled:

| The asking process | |
|---|---|
| In a less privileged AppContainer, with up to five capabilities | Refused: not supported in an app container |
| Not confined, naming no window | Refused |
| Not confined, naming a window of a process confined as `Screen` | Works |
| The same, in a job, giving up what is listed above but the rights | Works |
| The same, without administrator rights and privileges, at medium integrity | **Works. This is `SecurityKey`** |
| The same at low integrity, which would keep it from writing the account's files | The window appears, and no answer ever comes back |

**Not tried:** anything on a chip, an answer from a real security key in any of these, and whether Windows's window
comes to the front of a full screen.

## If the chip says otherwise

`TryKeyChip.py` tries the confined process on the owner's machine (H2). If the chip's provider wants more than the
software one, this ADR is opened again. The next candidate is a `Chip` that has given up what `SecurityKey` has and
isn't in an AppContainer. That would be a process of that kind that runs all day, and it needs a review of its own.

## Alternatives rejected

| Alternative | Why not |
|---|---|
| **The launcher asks the security key** | It holds no key, no secret and no content, on purpose. The recovery secret would pass through the process that starts everything and lives as long as the installation, and the launcher would read answers from hardware |
| **The broker opens the key store itself** | One process and one channel fewer. But the broker reads what other devices send, and it would get a folder to write, a part of the registry to read and Windows's key service to talk to. Each is a way out for whoever takes it over, or a place to stay in |
| **One process for both** | The one that isn't confined would run all day and see every authorization |
| **A `SecurityKey` that runs all the time** | An unconfined process that waits for the broker's bytes, for a few asks a year |
| **The `Screen` asks the security key** | Windows refuses it too. It is confined |
| **Low integrity for `SecurityKey`** | It would be the better process, and Windows's answer doesn't reach it |
| **A packaged app's container** | Not tried. NeuronCore would have to be installed as a package, which isn't designed |
| **Keeping a chip key as a sealed blob in our own store, with no folder** | Windows can export some keys that way. It would end the dependence on the profile. Not tried on a chip, and it can replace the folder later without another process changing |

## What this doesn't give

- **Protection from other programs of your account.** They can ask a security key too, under any name,
  and can open the memory of a NeuronCore process
  ([Platform.md](../Platform.md#what-is-trusted)).
- **A window that says what is signed.** Windows's says that NeuronCore asks, and no more (ADR-145).
- **A way to tell the two uses of a secret apart for the person.** Unlocking a device and opening the recovery key look
  the same in Windows's window. Only the screen says which it is.

## What this forecloses

- An installation that nobody sits at never asks a security key.
- Two asks at once.

## How it is to be checked

- In CI: a wrong size, an unknown ask and a second ask each end `SecurityKey`; the launcher refuses the seventh start in
  a minute, a start without a `Screen` and one from any process but the broker; the port refuses the key store to every
  other program, and doesn't make the profile of `Chip` anew; a probe started with each grant shows from the inside what
  it can and can't reach, as `Tests/PortProbe` does for the others; the readers of DER and COSE are fuzzed.
- On the owner's machine: the chip, confined; then both security keys, with each of the three asks.
