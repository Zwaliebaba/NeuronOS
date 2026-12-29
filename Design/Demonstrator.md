# Running the demonstrator

This is how to start two installations of NeuronCore on one Windows PC and watch the four steps of
[ActiveObjects.md](ActiveObjects.md#the-demonstrator). Everything here is for tests: the keys are public,
so the encryption between the two installations protects nothing. For two machines, see [On two machines](#on-two-machines).

**What has been run.** CI runs the script below without a keyboard, in Debug, for every change to the code: on x64
with Windows Server 2025, and on ARM64 with Windows 11. Nobody has yet run it with a keyboard or in Release, and nobody has run
[the steps by hand](#by-hand).

## What you need

- Windows on x64, with Visual Studio 2026, toolset `v145` and the Windows SDK (AGENTS.md §3).
- Python 3. The script needs no packages. If PowerShell says that `python` is not found, or opens the
  Microsoft Store, install it from python.org or with `winget install Python.Python.3.12`, and open a
  new window.
- An administrator's rights, for one Windows setting: a confined program may not send to its own
  machine until an administrator allows it ([ADR-037](ADR/ADR-037-udp-on-windows.md)).

## Build

In *Developer PowerShell for VS 2026*, from the Start menu. An ordinary PowerShell does not find
`msbuild`.

```powershell
git clone https://github.com/Zwaliebaba/NeuronOS.git
cd NeuronOS
msbuild NeuronCore.slnx /p:Configuration=Debug /p:Platform=x64 /m /v:minimal /nologo
```

Build the whole solution. The programs (`Launcher.exe`, `Fixture.exe` and those the launcher starts) and the components
(`Tally.component`, `Ledger.component`, `Caller.component`) all end up in `x64\Debug`.

## Run

In a PowerShell **started as administrator**, in the same folder:

```powershell
python Build\RunDemonstrator.py
```

It empties and fills `%LOCALAPPDATA%\NeuronCoreDemonstrator`, allows the two network gates to use the
loopback interface, starts the center and then the edge, and is itself the network between them. Each
line begins with the installation that wrote it. The link starts cut.

| Step | What to do | What you see |
|---|---|---|
| 1 and 2. Both run, and the network is cut | Nothing | `center \| Launcher: the installation is running.` and the same for `edge`. Each identity broker says that it is a first-stage build. |
| 3. The edge keeps answering | Nothing. It takes a few seconds. | `edge \| caller: read: done, the tally is 0`<br>`edge \| caller: record: done, the tally is 1, the post is owed`<br>`edge \| caller: read: done, the tally is 1`<br>`edge \| caller: the object is not yet synced, writes owed: 1`<br>Nothing from `ledger` at the center. |
| 4. The network returns | Type `restore` and press Enter, **within two minutes** | `center \| ledger: posted 1, total 1`, once<br>`edge \| tally: the kept post of 1 ended with outcome 1, detail 0`<br>`edge \| caller: the object is synced, writes owed: 0`<br>`edge \| program 1 ended with status 0` |
| Stop | Type `stop`, or press Ctrl+C | `edge stopped with status 0`, then the same for the center |

- After `restore`, the last lines can take about fifteen seconds: each side waits a while between tries.
  That figure comes from the simulated platform.
- After two minutes without a change the caller gives up watching: `caller: gave up waiting for a
  change`, and `program 1 ended with status 1`. Start the script again.
- `cut` cuts the link again. The caller has only one write to make, so nothing new happens after step 4.
- What you see reconcile is the edge's write reaching the center. The system tests show the other direction too, on the
  simulated platform, and [on two machines](#on-two-machines) you see both.

When something is missing, the script says what to do. Each run starts from nothing. If something does not come, `python Build\RunDemonstrator.py --unattended`
does the same with a check on every step and says which one failed.

## Clean up

The script takes the loopback setting back when it ends. If its window was closed instead, that did not
happen: `CheckNetIsolation LoopbackExempt -s` shows what is still allowed, and the commands below remove it.
The installations stay behind until you remove them:

```powershell
Remove-Item -Recurse -Force "$env:LOCALAPPDATA\NeuronCoreDemonstrator"
```

Windows also keeps a small profile for each confined program, named `NeuronCore.` and 16 hexadecimal
digits. Nothing removes those yet ([ADR-025](ADR/ADR-025-the-platform-contract.md)).

## By hand

This does the same without the script around the programs. **Nobody has run it.** Windows knows each
gate by a number made from the folder's path, so the commands differ from one PC to the next. This starts
nothing and prints them all, filled in, in order:

```powershell
python Build\RunDemonstrator.py --commands
```

They come down to this, with `<folder>` for `%LOCALAPPDATA%\NeuronCoreDemonstrator`:

```powershell
# Elevated, once for each gate. The number is what --commands prints.
CheckNetIsolation.exe LoopbackExempt -a -p=<S-1-15-2-...>

# Two empty folders have to be there. The fixture tool refuses a store that holds anything.
x64\Debug\Fixture.exe --seed 1 --center "<folder>\Center" --edge "<folder>\Edge" --merge x64\Debug\Tally.component --central x64\Debug\Ledger.component --caller x64\Debug\Caller.component

# Each in a window of its own: the network, which takes cut, restore and stop, then the center, then the edge.
python Build\RunDemonstrator.py --link-only
x64\Debug\Launcher.exe --installation "<folder>\Center" --address 127.0.0.1:4100 --peer 127.0.0.1:4101 | Out-Host
x64\Debug\Launcher.exe --installation "<folder>\Edge" --address 127.0.0.1:4102 --peer 127.0.0.1:4103 | Out-Host

# Elevated, afterwards, once for each gate.
CheckNetIsolation.exe LoopbackExempt -d -p=<S-1-15-2-...>
```

- **Start the edge once the center says that it is running.** Two launchers that start at the same
  moment write to the same files' access lists, and one entry could be lost
  ([ADR-070](ADR/ADR-070-the-system-tests.md)).
- **Keep `| Out-Host`.** The services write through the launcher's output, and it has not been shown
  that they can when that is a console window itself (ADR-025). Through a pipe they can.
- **Ctrl+C in a launcher's window stops it**, as `stop` does. PowerShell may end the line before the last
  words are shown.

## On two machines

There are two ways to begin. In the first, [the machines share only the programs](#two-machines-that-share-only-the-programs),
and the second one joins the first as a person would do it. In the older one, [with copied
installations](#with-copied-installations), one machine runs the center and the other the edge, from a package that is
made on the first and copied to the second. That one also shows the cut link. After either of them come
[suspend, lift and remove](#suspend-lift-and-remove) and [backup and recovery](#backup-and-recovery).

In both, **both machines write**, unlike the demonstrator on one machine, and each receives what the other wrote.

**What has been run.** On 2026-12-26 the owner ran the joining of two machines that share only the programs, between an
x64 and an ARM64 PC, with the steps of commit `aa431d08`, and reported that it works. Nobody has read what the programs
printed there. The rest has not been run between two PCs: suspending, lifting and removing a device, the cut link,
backup and recovery.

CI prepares the package and runs every part from two copies of it, on one machine, in Debug: on x64 with Windows Server
2025, and on ARM64 with Windows 11. It can't type into the windows, so it starts `first` and `join` and stops them, and
the words after that run on the copied installations. In that rehearsal the network is a relay, because Windows'
firewall does not filter a machine's traffic to itself, and the search for the other machine does not run. System tests
show the whole order from a machine that joined, on the simulated platform.

**Only on a private network, between machines of your own.** Every key in the package is public: whoever can reach a
gate can act as the other installation.

### Two machines that share only the programs

Nothing is copied between the machines. Each builds the software from the same commit, or gets the programs alone from
the other. Each draws its own device keys. The second machine starts with no identity and joins the first by short numbers
that you type at both screens. On one network it finds the first by those numbers, with no address typed
([ADR-153](ADR/ADR-153-adding-a-device-without-an-address.md)). **That part has never run on real machines.** The root
keys are still the fixture's public ones: they stand for the security key a person carries.

Use **one window on each machine** for everything: *Developer Command Prompt for VS 2026*, started with *Run as
administrator*, in the repository's folder. The first `msbuild` line has the machine's own platform, `x64` or `ARM64`. The
second builds the apps, which are built for x64 on both ([ADR-027](ADR/ADR-027-building-an-app.md)).

```bat
git switch main
git pull
msbuild NeuronCore.slnx "/t:Launcher;ObjectStore;Gate;Broker;Placement;RuntimeService;Instance;Screen;SecurityKey;Tools\Fixture;Tools\StandIn;Tools\SigningRuntime" /p:Configuration=Debug /p:Platform=x64 /m /v:minimal /nologo
msbuild NeuronCore.slnx "/t:Apps\Tally;Apps\Ledger;Apps\Caller" /p:Configuration=Debug /p:Platform=x64 /m /v:minimal /nologo
python Build\PrepareInstallations.py
cd TwoMachines
```

`PrepareInstallations.py` ends by saying which commit the package is and when its programs were built. It empties
`TwoMachines` first, with everything that earlier runs left there. If Windows can't delete the folder, leave it with
`cd ..` in every window.

1. **First machine:** `python RunInstallation.py first`. **Second machine:** `python RunInstallation.py join`. In either
   order. Each prints `> this package was made from commit ...`, looks for the other, and prints
   `> found: this machine is ..., the other one is ...`. They refuse to go on if their packages are from different
   commits. If they don't find each other, see [below](#when-the-machines-dont-find-each-other).
2. Each opens a window. The first machine's own program records an amount: `ledger: posted 1, total 1`. The second's
   window says *This machine is no device of yours yet*.
3. On the first machine's window: **Your devices**, **Add a device**, **Begin**. It shows eight digits.
4. On the second: **Make it one of my devices**, type the eight digits, **Ask it**. Leave the address empty: the
   second machine asks its network for the machine that shows that number. It shows a six-digit code within a few
   seconds. If none comes in twenty seconds, the question did not get through: type the first machine's address, as the
   second's console names it (`192.168.1.10:4100`), as well and **Ask it** again. If it says that two machines answered,
   do the same. Write down whether the code came with the address empty, and whether Windows asked anything.
5. Type the code on the first machine, **Compare**. It shows a second number: type that on the second machine,
   **Go on**.
6. On the first machine choose **A device with all my work**, **Add it …**, and then **Add it** on the question that
   shows what gets signed. All of steps 3 to 6 has to fit in five minutes. The second window closes and opens again, and
   its console prints `This machine is a device of yours now.`
7. Type `grant` in the first machine's console. It prints `> granted.` Wait ten seconds, then type `write` in the
   second machine's console.

The second machine prints `caller: read: done, the tally is 1` (the first machine's write arrived),
`caller: record: done, the tally is 2` and `program 1 ended with status 0`. The first prints
`ledger: posted 1, total 2`: the second machine's write arrived.

Every word stops the installation, has the test tool leave something in its store, and starts it again, so the window
closes and opens each time. If you want to stop here, type `stop` on the second, then on the first.

### Suspend, lift and remove

Go on in the same two consoles. The ledger's total on the first machine is what to look at: it counts what that machine
took from the other one. **Before each step, wait until the last one's lines have come.**

| Type | At | What must be printed |
|---|---|---|
| `suspend` | the first machine | `> suspended: this machine takes nothing from the other one now` |
| `write` | the second | `caller: record: done, the tally is 3, the post is owed`, and then `writes owed: 1`. **No new `ledger` line** on the first |
| `lift` | the first | `> lifted, signed by the root key`. Nothing is typed at the second machine: it prints that `a suspension of this device was lifted, and it starts again under a new working key`, and then the first prints `ledger: posted 1, total 3` |
| `write` | the second | `program 1 ended with status 0`, and on the first `ledger: posted 1, total 4` |
| `remove` | the first | `> removed, signed by the root key, with this machine as the heir` |
| `write` | the second | `This device was removed from your devices.`, and then `caller: record: needs checking (detail 13)`: the first machine told it of the removal ([ADR-144](ADR/ADR-144-unlocking-a-device.md#a-suspended-or-removed-device)), and it refuses the write itself. Where the write is quicker than the news, it prints `the post is owed` and `writes owed: 1` as after `suspend`. Either way **no new `ledger` line** on the first |
| `restart` | both | `> started again`, and in the minute after it still no new `ledger` line on the first |

Then type `stop` on the second machine and on the first. The first prints `> the ledger says 4`.

**After the lift the second machine's own tally is one lower than you may expect.** The lift accepts nothing that was
signed while the device was suspended, which is the safe answer
([Identity.md](Identity.md#held-for-review)). So the write that the device made meanwhile is held and no longer
counts in the tally. The post that this write still owed to the ledger is sent all the same, under the new key, and the
ledger counts it.

### With copied installations

The older way, which also shows the cut link.

#### What you need

- Two machines with Windows. The first is an x64 PC. The second is x64 or ARM64, and an ARM64 one needs the ARM64
  package (step 1): under emulation the launcher runs x64 programs, but the confined services do not start (status
  `0xc0000017`), and the script refuses them.
- Both on one network that Windows calls private on both, and an administrator on each. The first has built the
  solution ([Build](#build)).
- Python 3 on both. The second needs nothing else: the package carries the C runtime that the programs load. A Debug
  build and its libraries may be copied only to your own machines, to test it
  ([Microsoft's terms](https://learn.microsoft.com/cpp/windows/preparing-a-test-machine-to-run-a-debug-executable)).
- Both clocks set automatically.

#### Steps

1. **First machine**, in the repository's folder: `python Build\PrepareInstallations.py`. It prints how many programs
   and libraries it packed, and `the package is ...\TwoMachines, and ...\TwoMachines.zip to carry to the other machine`.

   **If the second machine is ARM64**, add the MSVC ARM64 build tools in the Visual Studio Installer, and run these
   two instead, in a Developer Command Prompt:

   ```bat
   msbuild NeuronCore.slnx "/t:Launcher;ObjectStore;Gate;Broker;Placement;RuntimeService;Instance;Screen;SecurityKey;Tools\Fixture;Tools\StandIn;Tools\SigningRuntime" /p:Configuration=Debug /p:Platform=ARM64
   python Build\PrepareInstallations.py --arm64
   ```

   They also make `TwoMachines-arm64.zip`: the same installations with ARM64 programs.

2. Copy `TwoMachines.zip`, or `TwoMachines-arm64.zip` for an ARM64 machine, to the second machine and unpack it in a
   folder of your own, not in a shared one. Either one holds a folder called `TwoMachines`.

3. In a command prompt started as administrator, in `TwoMachines`: `python RunInstallation.py center` on the **first
   machine**, and `python RunInstallation.py edge` on the **second**. The first prints
   `center | Launcher: the installation is running.` and its own caller records one amount:
   `caller: record: done, the tally is 1` and `ledger: posted 1, total 1`.

   The second prints `edge | Launcher: the installation is running.`, `> the link is cut.`, and after a few seconds the
   caller's lines, ending in `caller: the object is not yet synced, writes owed: 1`. Its tally is 1, its own write:
   the center's has not reached it, and the first machine prints no second line from `ledger`.

4. On the second machine type `restore`, within two minutes. The first prints `ledger: posted 1, total 2`: the
   edge's write arrived. The second prints `caller: the object is synced, writes owed: 0`,
   `caller: read: done, the tally is 2`, which is the center's write arriving, and `program 1 ended with status 0`.

5. Go on with [suspend, lift and remove](#suspend-lift-and-remove), or type `stop` on the second machine, then on the
   first. Each prints `stopped with status 0`.

`first`, `join`, `center` and `edge` always begin anew, so start both machines afresh each time.

## Backup and recovery

The first machine backs up to two storage nodes, every device is then lost, and a new, empty installation comes back
from the nodes with one root key. It unlocks the recovery key, removes the lost devices and writes on. Both nodes run on
the second machine. **That shows that recovery works. It does not show that the two nodes are independent of each
other**, as the design has them.

**This part uses a test program.** The screen has pages for coming back, which have run on the simulated platform only,
and the package's `newcomer` has no window: this part is one that CI runs too, where nobody presses anything
([ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md)). So the package has a second folder of programs,
`Programs-stand-in`, in which the runtime is replaced by a **stand-in**. It asks what a person would ask, and where a
root key has to sign, it signs with the fixture's software root key, which is public. The product's programs are
unchanged, and nothing is opened in them: whoever can put a program in the runtime's place already holds the
installation. Its lines begin with `stand-in:`.

It means that what you see is not the product being
used by a person. It is the brokers, the stores and the sessions doing the work.

### Steps

Do either of the runs above first, and leave both machines stopped. In the same two consoles, in `TwoMachines`. Nothing
is copied and no address is typed: the scripts remember where the other machine was.

1. **Second machine**: `python RunInstallation.py nodes` starts the two nodes. Twice, it prints
   `stand-in: this node serves the device now`, and then stays. A node serves only a device that whoever runs it has
   named. Here the tool reads the first machine's key in what the second one kept when it joined.

2. **First machine**: `python RunInstallation.py backup`. It prints how many changes the machine holds and what its
   ledger says, `stand-in: the two nodes are named. Backing up` and
   `stand-in: the backup is whole on the nodes, generation 1`, and stops by itself.

3. **First machine**: `python RunInstallation.py recover`. This deletes the installation of this machine in the package,
   with every key it had, which is the loss. The second machine's device is lost too: nothing asks it. A new
   installation then prints, in this order:

   | Line | What it shows |
   |---|---|
   | `recovered. The backup is verified, and this device may write` | It came back, by one root key and what is on the paper |
   | `content keys that do not open here, because the lost devices had them:` and a number that is not 0 | What was encrypted for the lost devices alone is still shut |
   | `the recovery key is unlocked` and `every content key opens here now` | It opens |
   | `a lost device is removed, and this one is its heir`, for each lost device, and `no lost device is left to remove` | The root key signed for each. A device you removed before is not among them |
   | `all ... change(s) that were backed up are at the new device` | Nothing is missing |
   | `newcomer \| ledger: posted 1, total ...`, one more than the backup had | The product's own runtime writes on in the ledger that the lost device decided |

   The last line is `> the test passed`, with what it doesn't show.

4. **Second machine**: type `stop`.

### What the test tool does that a person can't do yet

- It makes the first machine's identity: nothing on the screen makes a first identity.
- It gives the joined machine the demonstrator's program and the capability to run it (`grant` and `write`).
- It asks for `suspend`, `lift` and `remove` in the console. The page *Your devices* has them too, and on this package's
  first machine a test runtime signs there. The product has no root key to sign with before P36.
- It begins the recovery, unlocks the recovery key and removes the lost devices. It takes the root key's part in all of
  it. The secret that unlocks the recovery key stands in for what a security key would give.
- It makes the new device the host of the lost one's objects.
- It tells the nodes whom to serve. With the ordinary screens, a person introduces the two by numbers.

### What recovery does not do

- Coming back while the identity is contested is not built.
- It is shown with a software root key, not with a security key.
- A permit to read the nodes lasts 72 hours.
- After a recovery the new device backs up nowhere until whoever runs a node names its key.
- A lost device that comes to light again is not told that it was removed. The others refuse it.

### What it changes on a machine

- **Firewall.** One inbound rule for each gate that runs: UDP, for `Gate.exe` in the programs folder that is used, on a
  private network, from the other machine's address and ports to this one's (4100 unless you say otherwise; the nodes
  are at 200 and 300 above it, the recovering installation at 400 above it). While the two scripts look for each other,
  one more: UDP port 4099, from the same network only. While they pair, the rule names no address of this machine, since
  the second machine's question goes to the whole network. Outbound is left to Windows' default, which allows
  it; where a machine blocks outbound by default, the test does not work. On the edge, the cut is two rules that block
  the gate to and from the center. All are in the group `NeuronCore two-machine test` and are removed at the end.
- **The confined programs' rights.** Those of the demonstrator above: each may read and run its own executable, the
  store has the stores, and the gate alone has the network ([ADR-037](ADR/ADR-037-udp-on-windows.md)). Added here:
  every confined program on the machine may read the C runtime's libraries in the programs folders, and nothing else in it.
- **No loopback exemption.** It is added only when the peer is `127.0.0.1`, as in the rehearsal.

If a window was closed instead of stopped, `python RunInstallation.py clean`, as administrator, removes the rules.
The package's folder can then be deleted. Windows keeps the confined programs' profiles, as above.

### When the machines don't find each other

It is the two scripts that look for each other, not the product. They call out on every network the machine is on, which a
guest network, a company's network or a firewall of another maker may not pass on. Then name the addresses yourself, on
both, each the mirror of the other. `ipconfig` prints them, and an `fe80::` address does not work:

```bat
python RunInstallation.py first --address 192.168.1.10 --peer 192.168.1.20
python RunInstallation.py join --address 192.168.1.20 --peer 192.168.1.10
```

`nodes`, `backup` and `recover` take the same two if an address changed since.

### When nothing arrives

The center says nothing and the edge stays at `writes owed: 1` after `restore`. Check that both addresses are right and
that both machines can ping each other. A firewall of another maker, or a company's policy that ignores local rules,
also does this.

### A rehearsal on one machine

`python Build\PrepareInstallations.py --rehearse`, as administrator. It makes the package, unpacks it twice, runs every
part without a keyboard and ends with `the rehearsal passed`.

## Old versions, with short days

The content of a version goes 90 days after the version was replaced, unless it was itself the value for 90 days
([ADR-130](ADR/ADR-130-old-versions-go-after-a-time.md)). This run shows both on two machines in half an hour, with a
store whose day lasts three seconds.

**It uses two test programs.** `Tools/ShortDayStore` is the object store as it is, with that day written in its code. The
product's store has no such setting, and nothing a program is started with changes it. `Tools/WorkspaceRuntime` is the
runtime as it is, and makes the workspace that a person would make at a screen: before there is one, a store lets nothing go.
It runs on the first machine alone. The package holds both under the names of the programs they stand for, in a folder of its
own, `OldVersions`. **Never start its programs on an installation you want to keep.**

**What has been run.** CI runs both parts every night on one machine, on x64 and on ARM64. It has never run between two.

You need what [the runs above](#what-you-need) need, on both machines, each of which builds for itself. Use one *Developer
Command Prompt for VS 2026* on each, started with *Run as administrator*, in the repository's folder. On an ARM64 machine
write `/p:Platform=ARM64` in the first `msbuild` line, and leave the second as it is.

```bat
git switch main
git pull
msbuild NeuronCore.slnx "/t:Launcher;ObjectStore;Gate;Broker;Placement;RuntimeService;Instance;Tools\Fixture;Tools\ShortDayStore;Tools\WorkspaceRuntime" /p:Configuration=Debug /p:Platform=x64 /m /v:minimal /nologo
msbuild NeuronCore.slnx "/t:Apps\Tally;Apps\Ledger;Apps\Caller" /p:Configuration=Debug /p:Platform=x64 /m /v:minimal /nologo
python Build\PrepareOldVersions.py
cd OldVersions
```

Then `python RunOldVersions.py first` on the one machine and `python RunOldVersions.py second` on the other, within a
minute of each other. They find each other, refuse to go on if they were made from different commits, and need nobody
after that. Keep both machines awake.

1. Each machine writes four times, and starts its installation again for each write. The first machine decides the ledger,
   which keeps each version as a whole value, so that makes eight versions, seven of them replaced within moments.
2. They wait ten minutes. Each then prints what its store holds: `gone` for the versions that were replaced
   quickly. The very first ones may stay: a store gives up nothing of which it did not see how long it stood.
3. Each writes once more. Version 8 was the value for 90 of the short days before that, so it has to stay. Version 9 was
   replaced at once, so it has to go.
4. They wait again, print again, start once more without those versions, read the value and write on it.

Each ends with `> the run passed on this machine`, or with a line that says what was not as it should be. If they don't find
each other, give `--address` and `--peer` [as above](#when-the-machines-dont-find-each-other). If a window was closed before
the end, `python RunOldVersions.py clean`, as administrator, removes the firewall rules.

`python Build\PrepareOldVersions.py --rehearse`, as administrator, runs both parts on one machine.
