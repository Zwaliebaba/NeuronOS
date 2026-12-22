# Running the demonstrator

This is how to start two installations of NeuronCore on one Windows PC and watch the four steps of
[ActiveObjects.md](ActiveObjects.md#the-demonstrator). Everything here is for tests: the keys are public,
and nothing between the two installations is encrypted.

**What has been run.** CI runs the script below without a keyboard, in Debug on Windows Server 2025, for
every change to the code. Nobody has yet run it with a keyboard, on Windows 11, or in Release, and nobody has run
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

Build the whole solution. The programs (`Launcher.exe`, `Fixture.exe` and the six the launcher
starts) and the components (`Tally.component`, `Ledger.component`, `Caller.component`) all end up in
`x64\Debug`.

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
- What you see reconcile is the edge's write reaching the center. The code for the other direction is there, but no test
  has yet shown it between two whole installations.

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
