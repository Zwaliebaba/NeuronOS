# ADR-147 — A second fence around a confined process

**Status:** proposed for package P62, 2026-12-25. **Not yet reviewed by the owner.** A security review passed the fence
on 2026-12-26, before the owner's two PCs showed the limit about [what the account owns](#what-it-doesnt-stop). The choice of token rests on a trial that ran on two CI machines. What that trial could not show is under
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
- **It is no administrator's**, has the integrity of an ordinary program and gives up its privileges, also when the
  launcher was started as administrator. This is the lowered token of
  [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md) with the three names added.
- **If the token can't be made, or lacks one of the names, the process isn't started.** Windows leaves a name out when the
  launcher's own token is held to others. There is no start without the second fence.

The process that asks a security key is in no AppContainer, and its token stays as ADR-146 has it.

**The folder of the stores gets an entry for the account.** The store's process writes there, and the account must now be
admitted by name. A folder in the account's profile does that already. One at the root of a disk admits it only as one
of those who signed in, and there every write would be refused. So the port adds the account's entry where it adds the
container's ([ADR-035](ADR-035-byte-stores-on-windows.md)). **That can widen who writes the stores.** Where only
administrators could write to the folder and the launcher was started as one, the account's ordinary programs can write
there from then on. The store's process is an ordinary one now, so it can't have the folder without them.

## What was measured

A suite started a probe as the port does, but for the token, and the probe said in its exit status what still worked. CI
ran it on x64 (Windows Server 2025, 10.0.26100) and on ARM64 (Windows 11, 10.0.26200), with the same outcome on both. The
suite is no longer in the tree: it is `Tests/PlatformTests/SecondFenceTests.cpp` in commit bae6fcb, and its last run is
[of 2026-12-25](https://github.com/Zwaliebaba/NeuronOS/pull/193/checks?sha=bae6fcbeba7bf7059cac2347ab43130c497b7816).

The runner's account is an administrator, and the key admits administrators too. So the kinds that mattered ran a second
time with an ordinary account's token, which was made from the runner's own. The tokens of the trial kept the privileges that
an AppContainer leaves them. The port's gives them up, which came after the review.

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
- **In the parts of the registry that were walked nothing was left to write.** Those were `HKEY_USERS`, and `SOFTWARE` and
  `SYSTEM` of the machine. Each key's list was held against the token with Windows's own `AccessCheck`: 557,822 keys on
  x64, of which the suite couldn't read 726, and 525,607 on ARM64, of which 425. With the token as it was, the same walk
  found the key, its 32-bit twin, and the one that the suite had opened on purpose.
- **The walk that stays in `PlatformTests` goes further, and found nothing either.** It ran behind the port itself at commit
  fafd14f, and took the machine's whole part too: 558,318 keys on x64 and 525,960 on ARM64. It fails if it runs out of
  time. The probe tried each key that the suite couldn't read, 780 and 450 of them, and none opened for a change. What
  lies below a key that can't be listed stays unseen.
- **Nor was there anything on the system's drive.** A test that ran once, at the same commit, held the list of every folder
  and file on `C:` against the token: 215,162 folders and 1,234,535 files on x64, and 136,456 and 813,039 on ARM64. It
  found the one folder that it had opened itself. On x64 it couldn't read the lists of 17 folders and 14 files, nor list
  18 folders; on ARM64 that was 19, 39 and 20. What it would have found without the fence was not measured. It left the
  tree because it takes five to six minutes.
- **On the owner's two PCs the fence held in the registry, and showed one limit.** Both ran `PlatformTests` from `main`
  (956b2d2d) on 2026-12-26 as an ordinary account, and it passed on both. The walk took 667,456 keys on the x64 PC and
  492,247 on the ARM64 one, and as many with the network, less one on x64. Only the keys that the test opens on purpose
  were found. The probe tried the 1,443 and 1,541 keys that the suite couldn't read, and none opened for a change. Without
  the fence, runs of the same day had found the open key and its twin on both.
- **The limit is about what the account owns.** A first run stopped at a key that the test had made for the PC's users:
  the process could change its list, because there the account owned it. On CI the administrators had owned it, whom the
  token holds for denying only. The test now makes one key of each kind on every machine. Where the container may only
  read, the process can't change the list of a key that the account owns.
- **A registry link was refused** on both PCs, also below a key where the process has every right.
- **On the owner's PCs nothing on `C:` was open either.** The walk of the drive ran to its end on both: 347,136 folders and
  2,650,297 files on the x64 PC, 97,687 and 410,314 on the ARM64 one. It found only the two folders that the test had
  opened. One of those showed the limit for files: the account owned it, and the process could change its list. On x64 it
  couldn't read the lists of 581 folders and 371 files, nor list 587 folders; on ARM64 that was 191, 258 and 200.

Windows holds services of type `SERVICE_SID_TYPE_RESTRICTED` in much the same way: to the service's own name, *Everyone*,
the logon, and one more name for this purpose
([SERVICE_SID_INFO](https://learn.microsoft.com/windows/win32/api/winsvc/ns-winsvc-service_sid_info)). No privilege is
needed to start a process with a narrowed copy of one's own token
([CreateRestrictedToken](https://learn.microsoft.com/windows/win32/api/securitybaseapi/nf-securitybaseapi-createrestrictedtoken)).

## What it doesn't stop

- **A key or a file that admits *Everyone* and every AppContainer for writing stays open.** So does one that names the
  account and every AppContainer. The runners have none, and a program that a person installs can bring one. The registry
  walk in `PlatformTests` fails on a machine that has such a key.
- **What the account owns can be opened up, if the list admits every AppContainer to do that.** Windows lets an owner
  change who may do what with an object, whether or not its list names the owner
  ([owner of a new object](https://learn.microsoft.com/windows/win32/secauthz/owner-of-a-new-object)), and the account
  is one of the three names. The container still has to be admitted for that right. Where it is, a process that was broken
  into first gives itself the right to write and then writes. This is Windows's common rule, and it was seen on
  a key and on a folder. The stores are not opened further by it, since they admit the account by name anyway. Only what a
  test had made was open in this way: the walks on the owner's PCs looked for this right too and found nothing else. CI's
  walk of `C:` could not show it, because what an administrator makes there mostly belongs to the administrators.
  `PlatformTests` holds a skipped test that walks the drive, for a build with
  `/p:DriveWalk=WALK_THE_DRIVE`.
- **What is in a folder can be deleted**, if the folder's list admits the PC's users and every AppContainer to do that.
  Windows doesn't count that right as writing either. It destroys and carries nothing out. The walks looked for it and
  found it only on a folder that a test had made.
- **The right to make a link stays.** Windows doesn't count `KEY_CREATE_LINK` as writing, so the process keeps it on a key
  that admits the PC's users and every AppContainer. A link could carry something in its name and in where it leads. That
  is closed by Windows and not by the fence: it refuses
  [every registry link made in an AppContainer](https://projectzero.google/2015/08/windows-10hh-symbolic-link-mitigations.html).
  `PlatformTests` measured that on x64 and ARM64, and fails if one is made.
- **Reading is as wide as before.** Whatever admits the PC's users and every AppContainer can still be read.
- **Rights that Windows doesn't count as writing are as before too**, such as asking one of Windows's services something.
  Only the AppContainer holds those. For a registry key, deleting it and changing who may do what count as writing. For
  other kinds of object that was not checked.
- **It is one more check in the same kernel.** Someone who breaks Windows's kernel passes both fences.

## What is not known

- **Pipes, named objects and devices** that Windows opens to everybody. Nobody looked for one that a confined process
  can still write to.
- **The registry of accounts that are not signed in**, which Windows hasn't loaded.
- **Folders and files on another PC.** Only the runners' and those of the owner's two PCs were looked at, and only
  drive `C:`. The programs that a person installs bring their own.
- **What the walk of the drive couldn't see.** Where it couldn't read a list, it says nothing about that folder or file,
  and where it couldn't list a folder, nothing about all that lies below. The walk runs as the account, and the process
  has a narrowed copy of that account's token. That makes it unlikely that the process can write there, and it isn't
  proof: the right to write can be given without the right to read the list. Unlike for the registry, the probe did not
  try them. A folder that leads elsewhere was not followed, and a walk shows one moment.
- **The key store for `Chip`**, which isn't built. ADR-146's trials ran without this fence, so they have to be repeated
  with it before `Chip` is built on them.
- **A launcher without a logon of its own**, such as one that Windows starts as a service. The token then holds the other
  two names. Nothing starts a launcher that way today.

## Rejected

- **Starting with a wider token and laying it down.** It lets *Everyone* be left out, which would close a little more.
  But the first thread then runs with the rights that the fence should take away until the program gives them up, and it
  takes a second, suspended process for each start. It buys a kind of key that neither runner has.
- **Leaving out the account's name.** Then no process could write its stores. The container's own name might take its
  place, which would also close what the account owns. That was not tried, and Windows might then not start the program.
- **Taking the rights off the key itself.** It takes an administrator, changes Windows for every other program, and
  closes one key and not its kind.

## What it forecloses

- A confined process can write only to what admits the account, the logon or *Everyone* by name, or to what the account
  owns and the container may open up. Whoever gives one a new
  place to write has to add such an entry beside the container's.
- The registry walk now asserts the machine's part too. A Windows update that opens a new key of the wider kind turns CI
  red, and that is meant.
