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

There are two runs. In the first, [the machines share only the programs](#two-machines-that-share-only-the-programs),
and the second one joins the first as a person would do it. In the older one, [with copied
installations](#with-copied-installations), one machine runs the center and the other the edge, from a package that is
made on the first and copied to the second. [Backup and recovery](#backup-and-recovery) starts from that one.

In both, **both machines write**, unlike the demonstrator on one machine, and each receives what the other wrote.

**What has been run.** CI prepares the package and runs every part from two copies of it, on one machine, in Debug: on
x64 with Windows Server 2025, and on ARM64 with Windows 11. **Nobody has run it on two machines.** In that rehearsal the network is a relay, because Windows'
firewall does not filter a machine's traffic to itself. So the firewall rules below are added and removed there, and
whether they let the two gates reach each other, and whether the block rules cut them, is not yet shown.

**Only on a private network, between machines of your own.** Every key in the package is public: whoever can reach a
gate can act as the other installation.

### Two machines that share only the programs

**Where this stands (2026-12-25).** The work on the two-machine test is paused. These steps are ready for a first run, and
nobody has reported one. They were given out with commit `aa431d084c1d6bd4cf4c55cf7bd68c3efc7886e4`, which all of CI's
Windows jobs passed on. Suspending, lifting and removing a device and unlocking the recovery key are not part of them
yet. A second set of steps will add those.

Nothing is copied between the machines. Each builds the software from the same commit, or gets the programs alone from
the other. Each draws its own device keys. The second machine starts with no identity and joins the first by short numbers
that you type at both screens. On one network it finds the first by those numbers, with no address typed
([ADR-153](ADR/ADR-153-adding-a-device-without-an-address.md)). **That part has never run on real machines.** The root keys are still the fixture's public ones: they stand for the
security key a person carries.

**What is not shown anywhere.** The pairing screens have never run in a real window: the system tests press and type at
them on the simulated platform. CI starts both parts with their screens and can't type into them.

On **each machine**, in the repository's folder, in Developer PowerShell. In the first line use the machine's own
platform, `x64` or `ARM64`. The second builds the apps, which are built for x64 on both
([ADR-027](ADR/ADR-027-building-an-app.md)).

```powershell
msbuild NeuronCore.slnx "/t:Launcher;ObjectStore;Gate;Broker;Placement;RuntimeService;Instance;Screen;SecurityKey;Tools\Fixture;Tools\StandIn;Tools\SigningRuntime" /p:Configuration=Debug /p:Platform=x64 /m
msbuild NeuronCore.slnx "/t:Apps\Tally;Apps\Ledger;Apps\Caller" /p:Configuration=Debug /p:Platform=x64 /m
python Build\PrepareInstallations.py
```

Then in the folder `TwoMachines`, in a PowerShell started as administrator:

1. **First machine:** `python RunInstallation.py first --address 192.168.1.10 --peer 192.168.1.20`. It opens a window
   and prints `> this machine listens on ...`, and its own program records an amount: `ledger: posted 1, total 1`.
2. **Second machine:** `python RunInstallation.py join --address 192.168.1.20 --peer 192.168.1.10`. Its window says
   *This machine is no device of yours yet*.
3. On the first machine's window: **Your devices**, **Add a device**, **Begin**. It shows eight digits.
4. On the second: **Make it one of my devices**, type the eight digits, **Ask it**. Leave the address empty: the
   second machine asks its network for the machine that shows that number. It shows a six-digit code within a few
   seconds. If none comes, the question did not get through: type the first machine's address
   (`192.168.1.10:4100`) as well and **Ask it** again. If it says that two machines answered, do the same.
5. Type the code on the first machine, **Compare**. It shows a second number: type that on the second machine,
   **Go on**.
6. On the first machine choose **A device with all my work**, **Add it …**, and then **Add it** on the question that shows what gets signed. All of steps 3
   to 6 has to fit in five minutes. The second window closes and opens again, and it prints
   `This machine is a device of yours now.`
7. Type `grant` in the first machine's console. It prints `> granted.` Wait ten seconds, then type `start` in the
   second machine's console. It prints `> the program is started`.

The second machine prints `caller: read: done, the tally is 1` (the first machine's write arrived),
`caller: record: done, the tally is 2` and `program 1 ended with status 0`. The first prints
`ledger: posted 1, total 2`: the second machine's write arrived. Type `stop` on the second, then on the first.

The test tool does two things that no screen can do yet: it gives the joined machine the demonstrator's program and the
capability to run it (`grant` and `start`). The first machine's identity also comes from the tool, since nothing on the
screen makes a first identity.

### With copied installations

The older run, which also shows the cut link, and which backup and recovery below start from. It needs what follows.

### What you need

- Two machines with Windows. The first is an x64 PC. The second is x64 or ARM64, and an ARM64 one needs the ARM64
  package (step 1): under emulation the launcher runs x64 programs, but the confined services do not start (status
  `0xc0000017`), and the script refuses them.
- Both on one network that Windows calls private on both, and an administrator on each. The first has built the
  solution ([Build](#build)).
- Python 3 on both. The second needs nothing else: the package carries the C runtime that the programs load. A Debug
  build and its libraries may be copied only to your own machines, to test it
  ([Microsoft's terms](https://learn.microsoft.com/cpp/windows/preparing-a-test-machine-to-run-a-debug-executable)).
- Each machine's address on that network: `ipconfig` prints it. An `fe80::` address does not work.
- Both clocks set automatically.

### Steps

1. **First machine**, in the repository's folder:

   ```powershell
   python Build\PrepareInstallations.py
   ```

   It prints how many programs and libraries it packed, and `the package is ...\TwoMachines, and ...\TwoMachines.zip
   to carry to the other machine`.

   **If the second machine is ARM64**, add the MSVC ARM64 build tools in the Visual Studio Installer, and run these
   two instead, in Developer PowerShell:

   ```powershell
   msbuild NeuronCore.slnx "/t:Launcher;ObjectStore;Gate;Broker;Placement;RuntimeService;Instance;Tools\Fixture;Tools\StandIn" /p:Configuration=Debug /p:Platform=ARM64
   python Build\PrepareInstallations.py --arm64
   ```

   They also make `TwoMachines-arm64.zip`: the same installations with ARM64 programs.

2. Copy `TwoMachines.zip`, or `TwoMachines-arm64.zip` for an ARM64 machine, to the second machine and unpack it in a
   folder of your own, not in a shared one. Either one holds a folder called `TwoMachines`.

3. **First machine**, in a PowerShell started as administrator, in `TwoMachines`, with the two addresses filled in:

   ```powershell
   python RunInstallation.py center --address 192.168.1.10 --peer 192.168.1.20
   ```

   It prints `center | Launcher: the installation is running.` and `> the center listens on ... Now start the edge.`
   Its own caller records one amount: `caller: record: done, the tally is 1` and `ledger: posted 1, total 1`.

4. **Second machine**, the same way:

   ```powershell
   python RunInstallation.py edge --address 192.168.1.20 --peer 192.168.1.10
   ```

   It prints `edge | Launcher: the installation is running.`, `> the link is cut.`, and after a few seconds the
   caller's lines, ending in `caller: the object is not yet synced, writes owed: 1`. Its tally is 1, its own write:
   the center's has not reached it, and the first machine prints no second line from `ledger`.

5. On the second machine type `restore`, within two minutes. The first prints `ledger: posted 1, total 2`: the
   edge's write arrived. The second prints `caller: the object is synced, writes owed: 0`,
   `caller: read: done, the tally is 2`, which is the center's write arriving, and `program 1 ended with status 0`.

6. Type `stop` on the second machine, then on the first. Each prints `stopped with status 0`, and the first also
   `the ledger was posted to 2 time(s)`.

Every run starts from the package's installations again, so start both afresh each time.

## Backup and recovery

The center backs up to two storage nodes, every device is then lost, and a new, empty installation comes back from the
nodes with one root key. Both nodes run on the second machine. **That shows that recovery works. It does not show that
the two nodes are independent of each other**, as the design has them.

**This part uses a test program.** The screen can add a storage node and begin a backup, and can't begin to come back
yet ([ADR-107](ADR/ADR-107-how-neuroncore-asks-you.md)). So the package has a second folder of programs,
`Programs-stand-in`, in which the runtime is replaced by a **stand-in**. It asks what a person would ask, and where a
root key has to sign, it signs with the fixture's software root key, which is public. The product's programs are
unchanged, and nothing is opened in them: whoever can put a program in the runtime's place already holds the
installation. Its lines begin with `stand-in:`.

It is a separate step because the real runtime cannot be asked, and it means what you see is not the product being
used by a person. It is the brokers, the stores and the sessions doing the work.

### Steps

Do the [demonstrator's steps](#steps) first, to the end, so that the center holds changes, and leave both of its halves
stopped. The same two PowerShell windows, started as administrator, in `TwoMachines`.

1. **Second machine**: start the two nodes, with this machine's address first:

   ```powershell
   python RunInstallation.py nodes --address 192.168.1.20 --peer 192.168.1.10
   ```

   Twice, it prints `stand-in: this node serves the center's device now`, and then stays. A node serves only a device
   that whoever runs it has named.

2. **First machine**: the center backs up.

   ```powershell
   python RunInstallation.py backup --address 192.168.1.10 --peer 192.168.1.20
   ```

   It prints how many changes the center holds, `stand-in: the two nodes are named. Backing up` and
   `stand-in: the backup is whole on the nodes, generation 1`, and stops by itself.

3. **First machine**: the devices are lost, and a new installation comes back.

   ```powershell
   python RunInstallation.py recover --address 192.168.1.10 --peer 192.168.1.20
   ```

   This deletes the center and the edge in this package on this machine, which is the loss. It prints that the root key
   signed, that the backup's key log was read, `The backup is verified, and this device may write. Lost devices to
   remove: 2`, and at the end `all ... change(s) that the center held are at the new device`.

4. **Second machine**: type `stop`.

### What recovery does not do

- **Content that was encrypted for the lost devices alone does not open again.** A device can unlock the recovery key
  for that ([ADR-136](ADR/ADR-136-the-locked-recovery-key.md)), and the stand-in doesn't ask it to; a system test does.
  The run above checks that the changes arrived, not that they open.
- The new device can't go on in an object that a lost device decided until that device is removed with the new one as
  its heir. These steps don't do that; the system tests do ([ADR-129](ADR/ADR-129-a-link-says-what-kind-of-item-it-is.md)).
- Coming back while the identity is contested is not built.
- It is shown with a software root key, not with a security key.
- A permit to read the nodes lasts 72 hours.
- After a recovery the new device backs up nowhere until whoever runs a node names its key.
- The lost devices are not removed by these steps. The stand-in counts them.

### What it changes on a machine

- **Firewall.** One inbound rule for each gate that runs: UDP, for `Gate.exe` in the programs folder that is used, on a private network, from the
  other machine's address and ports to this one's (4100 unless you say otherwise; the nodes are at 200 and 300 above
  it, the recovering installation at 400 above it). Outbound is left to Windows' default, which allows
  it; where a machine blocks outbound by default, the test does not work. On the edge, the cut is two rules that block
  the gate to and from the center. All are in the group `NeuronCore two-machine test` and are removed at the end.
- **The confined programs' rights.** Those of the demonstrator above: each may read and run its own executable, the
  store has the stores, and the gate alone has the network ([ADR-037](ADR/ADR-037-udp-on-windows.md)). Added here:
  every confined program on the machine may read the C runtime's libraries in the programs folders, and nothing else in it.
- **No loopback exemption.** It is added only when the peer is `127.0.0.1`, as in the rehearsal.

If a window was closed instead of stopped, `python RunInstallation.py clean`, as administrator, removes the rules.
The package's folder can then be deleted. Windows keeps the confined programs' profiles, as above.

### When nothing arrives

The center says nothing and the edge stays at `writes owed: 1` after `restore`. Check that both addresses are right and
that both machines can ping each other. A firewall of another maker, or a company's policy that ignores local rules,
also does this.

### A rehearsal on one machine

```powershell
python Build\PrepareInstallations.py --rehearse
```

As administrator. It makes the package, unpacks it twice, runs every part without a keyboard and ends with
`the rehearsal passed`.
