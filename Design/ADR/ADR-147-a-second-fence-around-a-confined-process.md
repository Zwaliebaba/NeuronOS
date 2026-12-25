# ADR-147 — A second fence around a confined process

**Status:** proposed for package P62, 2026-12-25. **Not yet reviewed by the owner**, and not yet reviewed for security.
The choice of token rests on a trial that ran on two CI machines. What that trial could not show is under
[What is not known](#what-is-not-known).

## Context

On Windows a confined process runs in a less privileged AppContainer ([ADR-025](ADR-025-the-platform-contract.md)). To
open something, it needs an entry for the account that runs it *and* one for its container. Some registry keys of the
whole machine have both for everybody: `PlayReady\Troubleshooter` admits the PC's users, and every AppContainer. So a
process that was broken into could leave content there, and another program could send it on, past the gate. The port
can't close such a key, because that takes an administrator, and another PC can have others.

What the port can change is the token that the process starts with. It has two ways to narrow it. A group can be made to
count *for denying only*. Or the token can be *held to* a list of names: whatever it opens must then also admit one of
those, either for everything or, with `WRITE_RESTRICTED`, for writing only.

## Decision

**Every process in an AppContainer starts with a narrowed copy of the launcher's token:**

- **It is held, for writing only, to three names:** the account, this logon, and *Everyone*. A key that admits the PC's
  users doesn't admit any of those by name, so the process may read it and no more. Reading stays as it was, which a
  program needs to load Windows's own libraries.
- **It is no administrator's**, and has the integrity of an ordinary program, also when the launcher was started as
  administrator. This is the lowered token of [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md), but its
  privileges are left to the AppContainer, as in the trial.
- **If the token can't be made, the process isn't started.** There is no start without the second fence.

The process that asks a security key is in no AppContainer, and its token stays as ADR-146 has it.

**The folder of the stores gets an entry for the account.** The store's process writes there, and the account must now be
admitted by name. A folder in the account's profile does that already. One at the root of a disk admits it only as one
of those who signed in, and there every write would be refused. So the port adds the account's entry where it adds the
container's ([ADR-035](ADR-035-byte-stores-on-windows.md)). The account could reach the folder already.

## What was measured

A suite started a probe as the port does, but for the token, and the probe said in its exit status what still worked. CI
ran it on x64 (Windows Server 2025, 10.0.26100) and on ARM64 (Windows 11, 10.0.26200), with the same outcome on both. The
suite is no longer in the tree: it is `Tests/PlatformTests/SecondFenceTests.cpp` in commit bae6fcb, and its last run is
[of 2026-12-25](https://github.com/Zwaliebaba/NeuronOS/pull/193/checks?sha=bae6fcbeba7bf7059cac2347ab43130c497b7816).

The runner's account is an administrator, and the key admits administrators too. So the kinds that mattered ran a second
time with an ordinary account's token, which was made from the runner's own.

| The token | Starts? | Can change the open key? |
|---|---|---|
| As it was | Yes | Yes, also as an ordinary account |
| *Users* only for denying | As administrator yes. As an ordinary account no, `0xC0000135` | As administrator yes |
| *Everyone* only for denying, with or without *Users* | No, `0xC0000142` | |
| Every group but the logon only for denying | No, `0xC0000022` | |
| Held to the account and the logon for everything | No, `0xC0000022` | |
| Held for writing to the account and the logon | No, `0xC0000142` | |
| The same, and the first thread begins with a wider token | Yes | No |
| **Held for writing to the account, the logon and *Everyone*** | **Yes** | **No** |

- **With the chosen token everything that the probe tries still works**: random numbers, a second thread, loading a
  library late, a socket that sends, and a file that admits the account and the container.
- **A pipe that the process makes itself can be opened by its name only once the administrator is gone.** As
  administrator that failed, and as an ordinary account it worked. The likely reason, not checked, is that what an
  administrator's process makes admits the administrators and not the account. That is why both halves of the decision
  belong together.
- **Over the whole registry nothing was left to write.** Each key's list was held against the token with Windows's own
  `AccessCheck`: 557,822 keys on x64, of which the suite couldn't read 726, and 525,607 on ARM64, of which 425. With the
  token as it was, the same walk found the key, its 32-bit twin, and the one that the suite had opened on purpose.

Windows holds services of type `SERVICE_SID_TYPE_RESTRICTED` in much the same way: to the service's own name, *Everyone*,
the logon, and one more name for this purpose
([SERVICE_SID_INFO](https://learn.microsoft.com/windows/win32/api/winsvc/ns-winsvc-service_sid_info)). No privilege is
needed to start a process with a narrowed copy of one's own token
([CreateRestrictedToken](https://learn.microsoft.com/windows/win32/api/securitybaseapi/nf-securitybaseapi-createrestrictedtoken)).

## What it doesn't stop

- **A key or a file that admits *Everyone* and every AppContainer for writing stays open.** So does one that names the
  account and every AppContainer. The runners have none, and a program that a person installs can bring one. The registry
  walk in `PlatformTests` fails on a machine that has such a key.
- **Reading is as wide as before.** Whatever admits the PC's users and every AppContainer can still be read.
- **It is one more check in the same kernel.** Someone who breaks Windows's kernel passes both fences.

## What is not known

- **An account that really is an ordinary one.** The trial only imitated one. The owner's two machines have to show it,
  as P62 asks.
- **The key store for `Chip`**, which isn't built. ADR-146's trials ran without this fence, so they have to be repeated
  with it before `Chip` is built on them.
- **A launcher without a logon of its own**, such as one that Windows starts as a service. The token then holds the other
  two names. Nothing starts a launcher that way today.

## Rejected

- **Starting with a wider token and laying it down.** It lets *Everyone* be left out, which would close a little more.
  But the first thread then runs with the rights that the fence should take away until the program gives them up, and it
  takes a second, suspended process for each start. It buys a kind of key that neither runner has.
- **Leaving out the account's name.** Then no process could write its stores.
- **Taking the rights off the key itself.** It takes an administrator, changes Windows for every other program, and
  closes one key and not its kind.

## What it forecloses

- A confined process can write only to what admits the account, the logon or *Everyone* by name. Whoever gives one a new
  place to write has to add such an entry beside the container's.
- The registry walk now asserts the machine's part too. A Windows update that opens a new key of the wider kind turns CI
  red, and that is meant.
