# The manual

**As of:** 2026-12-25, for what is on `main`. The work is paused since then. This is for whoever runs NeuronCore, not
for whoever builds it. It says what you can do today and where the steps are. The steps themselves are in
[Demonstrator.md](Demonstrator.md), and only there. A change that lets you do something new, or changes how, updates
this page.

## Before you start

**Use test data only.** Today everything you can run is a test installation:

- **Its keys are public.** They are made from a fixed number in this repository. Anyone who can reach the installation
  over the network can act as you, and the encryption protects nothing.
- **No independent expert has reviewed the cryptography.** Until one has, no real secret belongs in it, whatever else is
  finished.
- **A run starts from nothing.** The scripts delete what the run before left. Keep nothing in an installation that you
  want back.
- **Run it on a private network only**, between machines of your own. Never open it to the internet.

You can't yet set up an installation of your own, with keys of your own. The scripts make every installation.

## What you can do today

| You want to | How | What has been run |
|---|---|---|
| See two installations work on one PC, with the network cut and back | [On one PC](#on-one-pc) | In CI, without a keyboard |
| Let an empty second PC join the first, by numbers you type, and see both write | [On two PCs](#on-two-pcs) | By the owner on 2026-12-26, between an x64 and an ARM64 PC, who reported that it works |
| Suspend the second PC, lift that, and remove it | [On two PCs](#on-two-pcs) | In CI, both halves on one machine. Never between two |
| See two PCs work with the network cut and back, x64 or ARM64 | [On two PCs](#on-two-pcs) | In CI, both halves on one machine. Never between two |
| Back up, lose every device, and come back | [Backup and recovery](#backup-and-recovery) | In CI, all on one machine. Never between two |
| See old versions go on two PCs, with days of three seconds | [Old versions, with short days](Demonstrator.md#old-versions-with-short-days) | In CI, both halves on one machine. Never between two |
| Look at the workspace in a window | [The screen](#the-screen) | The pages for adding a device were used on two real PCs on 2026-12-26. The rest has run on a simulated display only |

## Words you will meet

- **Installation**: NeuronCore on one machine, in a folder of its own. One PC can hold several.
- **Center and edge**: the two installations of the test. The center is a home device, which keeps all your work and is
  the one you sit at. The edge is a node, which keeps a part of it.
- **Storage node**: a machine that keeps your backup and can't read it.
- **Synced**: your other devices have the change too. **Writes owed** counts the ones they don't have yet.
- **Root key**: the key that decides which devices are yours. Later it is a security key you touch. Today it is a public
  key in software.

## Get it ready

You need an x64 PC with Windows, Visual Studio 2026 and Python 3, and an administrator's rights on it.
[What you need](Demonstrator.md#what-you-need) has the details, and [Build](Demonstrator.md#build) the commands. Build
the whole solution, in Debug. There is no installer and nothing to download ready-made.

After fetching a newer version, build again. For two PCs, make the package again too and replace it on both.

## On one PC

Follow [Run](Demonstrator.md#run). One command starts two installations and is itself the network between them, which
starts cut. The edge records an amount while it can't reach the center. You type `restore`, and the center gets that
amount once. Type `stop` to end.

This is the one to start with: it needs no second machine, and it shows whether your build works.

## On two PCs

There are two ways to begin. **Start with the first.** It is the one that shows the product as you would use it.

1. [Two machines that share only the programs](Demonstrator.md#two-machines-that-share-only-the-programs). Each PC builds
   the software itself. The second starts empty and becomes a device of yours by short numbers that you type at both
   windows, within five minutes. On one network it finds the first by itself. Otherwise you type its address too. A test
   program signs in place of the security key. Then you
   [suspend it, lift that, and remove it](Demonstrator.md#suspend-lift-and-remove).
2. [With copied installations](Demonstrator.md#with-copied-installations). You make a package on the first PC, copy it to
   the second, and start one half on each. It shows the network cut and back.

[Backup and recovery](#backup-and-recovery) goes on from either.

For both:

- **The first PC is x64. The second may be x64 or ARM64**, such as a Snapdragon laptop. An ARM64 PC needs ARM64
  programs: the x64 ones do not start there. In the first run it builds them itself, with Visual Studio. In the second
  it gets the package that `--arm64` makes, and needs Python and nothing else.
- **The two scripts find each other**, and refuse to go on if the two PCs have different commits. If they don't find each
  other, [say where they are](Demonstrator.md#when-the-machines-dont-find-each-other).
- **The programs themselves are told one address, where to look first.** Each device keeps where it last saw your other devices and tells
  them where it saw the rest, so a device that has met the others once finds them again without it, and three devices
  find each other when only one of them was given an address. The product finds a machine on your network by itself only
  while you add it as a device: it then looks for the device that shows the number. That has not run on real machines
  yet.
- **A long silence is normal.** Windows can take a minute or more over the firewall rules, and longer on ARM64. The
  script says afterwards how long it took.

## Backup and recovery

Do one of the runs for [two PCs](#on-two-pcs) first, and type `stop` on both. Then follow [Backup and recovery](Demonstrator.md#backup-and-recovery). The second PC plays two storage nodes, and the
first backs up to them. The step `recover` then **deletes the installation in the package on the first PC**. That
is the loss it simulates, and it touches nothing else of yours.

It shows that your changes come back and open again, that the lost devices are removed, and that the new one writes on.
A test program does what the screen can't do yet, and the limits are in [What recovery does not do](Demonstrator.md#what-recovery-does-not-do).

## The screen

The screen is a window with your tasks, the names you gave and your devices. It is off unless you ask for it, and no
script asks for it yet. **These steps were read from the code, and nobody has followed them.**

1. Do [On one PC](#on-one-pc) once and type `stop`. The two installations stay behind.
2. In PowerShell, in the repository's folder, start the center again by itself, with a window:

   ```powershell
   x64\Debug\Launcher.exe --installation "$env:LOCALAPPDATA\NeuronCoreDemonstrator\Center" --address 127.0.0.1:4100 --screen on | Out-Host
   ```

The center runs alone here, so whatever waits for the edge stays *not yet synced*. The next run of
`RunDemonstrator.py` deletes what you did.

| In the window | You can |
|---|---|
| **Your tasks**, on the left | Type what you want to get done and press *Add*. Open a task to change its goal, mark it finished or sensitive, name what belongs to it, or say which device runs it. A new task is sensitive. An unfinished one says whether it is ready offline: whether this device has all it needs to open it alone |
| **Names** | See every name you gave. A name you gave to two things while your devices were apart is shown with both, until you choose |
| **Your devices** | See and name your devices, and suspend another one. The card of the device you sit at leads to *Its backup*: how old the last one is, what failed and the storage nodes it goes to. There you can press *Back up now*, add a storage node or stop using one. The page of the recovery key says which root keys can open your work after a loss; opening and locking it take a root key. The page of a root key replaces it with a new one: it lists everything that stops when you sign, and lets you approve with another root key first what should go on. All of that takes a root key as well. *Add a device* is on the page too. A storage node or a device needs a second machine: [Add a machine](#add-a-machine) |

- **What takes a root key can't be approved yet**: adding or removing a device, ending a suspension, and marking a task
  not sensitive. So **a device you suspend stays suspended, and a task you mark sensitive stays sensitive**, until you
  start again from step 1.
- **When NeuronCore itself asks you something, the band along the top of the window turns amber** and says *NeuronCore
  asks you*, with an amber edge around the whole window. An app can imitate the question, but not the band or the edge.
  You can't answer yes until you had the time to read it, and on a long question the yes is on the last page.
- **Closing the window stops the whole installation**, sync and backup included, until you start it again.

### Add a machine

An installation whose folder is empty is no device of yours yet, and its window shows a page of its own. There it can
become a storage node or one of your devices. To try the second, follow [the first run on two PCs](#on-two-pcs). There
are no written steps for a storage node, and its typing has run on simulated machines only. This is what the two screens
ask:

| | At the new machine | At your device |
|---|---|---|
| **A storage node** | *Serve a device*. It shows a number | *Its backup*, then *Add a storage node*. Type the new machine's address and that number |
| **One of your devices** | *Make it one of my devices*. Type the number your device shows. Type its address as well only if the two are not on one network, or if no code comes | *Your devices*, then *Add a device*. It shows a number |

- **Then each side shows a number that you type at the other**, within five minutes. If the code doesn't match, stop:
  something else answered.
- **The storage node asks how much room your device gets.** It can't read what it keeps. The backup itself and the note
  of which backup was the latest go to two different machines.
- **The last step of adding a device takes a root key.** In the first run on two PCs a test program signs for it. With
  the ordinary programs, as in the steps above, your device shows everything up to that step and can't go on. A storage
  node takes no root key.
- **A machine that was removed, or suspended, is recognized.** End a suspension on *Your devices*. A removed machine
  comes back only as another one, after *Make new keys* on its page. Both wait for a root key too.
- **After a loss, coming back is begun on the empty machine's page too.** That has run on simulated machines only, and
  it takes a root key. A device that came back shows what was found, and only
  reads until you say to go on, unless the backup was found complete and the latest.

## When something goes wrong

The scripts say in words what is missing and what to do about it. Read the last lines first.

| What you see | What to do |
|---|---|
| `python` or `msbuild` is not found | [What you need](Demonstrator.md#what-you-need) and [Build](Demonstrator.md#build) |
| `these are not built yet in ...` | Build the whole solution again, in Debug |
| `this needs an administrator once`, or `this changes the Windows firewall, which takes an administrator` | Start the command prompt or PowerShell with *Run as administrator* |
| `these programs are built for x64, and this PC is ARM64` | Unpack `TwoMachines-arm64.zip` there instead |
| `Windows calls this network public` | If it is your own network, set it to private in Windows' settings, as the message says |
| The two PCs don't find each other | [Say where they are](Demonstrator.md#when-the-machines-dont-find-each-other) |
| `the other machine's package was made from another commit` | Run `git pull` on both, build, and make the package again |
| `... is not an address of this machine, or another program uses the port` | Check that `--address` is the address of the PC you are typing on |
| `caller: gave up waiting for a change` | You typed `restore` after more than two minutes. Start both again |
| The edge stays at `writes owed: 1` after `restore` | [When nothing arrives](Demonstrator.md#when-nothing-arrives) |
| You closed a window instead of typing `stop` | On two PCs, run `python RunInstallation.py clean` as administrator. On one PC, see [Clean up](Demonstrator.md#clean-up) |

To report a problem, copy everything both sides printed, from the command you typed to the end, and say which commit you
built: `git rev-parse HEAD`.

## Remove it

Type `stop` everywhere first. Then remove what [Clean up](Demonstrator.md#clean-up) names, and on two PCs the
`TwoMachines` folders and zip files. The firewall rules are gone once each part has stopped. Windows keeps a small
profile for each confined program, and nothing removes those yet.

## What you can't do yet

- Set up an installation with keys of your own, add or remove a device, or come back after losing every device, without
  the test tools.
- Use a security key, or the chip in your PC, for your keys.
- Switch to new root keys after one was stolen, with keys of your own. The page is there, under *Your devices*, and the
  window takes a fallback key from paper: eight numbered lines, typed line by line, and a new one to write down and type
  back ([ADR-158](ADR/ADR-158-the-fallback-key-on-paper-and-at-the-screen.md)). **Type a fallback key only while the
  bar right under the window's title is green and begins with *Your fallback key***: only that page has it
  ([ADR-159](ADR/ADR-159-a-bar-that-only-the-screen-colours.md)). But the test tools sign with a key in
  software in its place, and say so in the question, and nothing yet sets up an installation whose fallback key is on
  paper. Nobody has typed one into the window on Windows.
- Bring in an app, or open one other than those the test tools put in. The programs for it are there, and the button is
  not.
- Lock NeuronCore with a PIN. Whoever sits at a device that runs can read what is on it.
- Bring in files from Windows, such as photos, or take files out.
- Give work to an agent, or read what one did. The parts below the screen are there.
- Run it on anything but Windows.

[Status.md](Status.md) says how much of each is there, and [BuildPlan.md](BuildPlan.md) what comes when.
