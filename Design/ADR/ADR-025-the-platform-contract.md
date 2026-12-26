# ADR-025 — The platform contract, and how Windows provides it

**Status:** accepted by the owner, 2026-12-20, in four rounds of questions: the scope, the shape and
the concurrency of the contract; confinement; the IPC and its backpressure; one executable per kind
of process; the layout; the loopback exemption; the framing of a store's records; the clock; how a
process learns its configuration; who starts an instance; and the oldest Windows supported. This
change writes the contract down as headers, in `Platform/`, with no port behind them yet. Each
row's Windows implementation lands in a change of its own, with its tests, and corrects this ADR
where the platform turns out to differ from what is written here. They have since, but for hardware keys:
[Status.md](../Status.md#the-windows-port) lists them.

The first rows landed on 2026-12-20, with the owner's answers to a fifth round: waiting, the clocks,
randomness, memory, the console and the request to stop, chosen because every process needs them
and none needs another process. With them came how a process gets its port, the event that
closes the console's gap, and the suite that tests the port.

Channels landed on 2026-12-20, with the owner's answers to a sixth round: channels first, in a
change of their own, and processes with confinement after them; where the port finds a program;
who lets a confined process load its own executable; and how a test proves confinement. The last
three are written below now, and land with the processes row.

Processes landed on 2026-12-20: starting a confined process, its start-up record, handing a channel
to a running process, stopping one, and the probe that proves confinement. The network and storage
grants answer `Failed` until their rows. What the platform made exact is written under
"Processes on Windows" below.

Storage landed on 2026-12-22. [ADR-035](ADR-035-byte-stores-on-windows.md) says in which order a
store is written, cut and flushed, and corrects the storage row below where it differs. So does
[ADR-112](ADR-112-a-damaged-store-is-refused.md): a store with a damaged record is refused, on the
owner's decision, and the file has a new version. [ADR-113](ADR-113-reading-back-and-removing.md) adds
reading a record back and removing a store.

Display and input landed on 2026-12-22 ([ADR-122](ADR-122-a-window-keys-and-the-pointer.md)). With them, a
process without a window is kept from that part of Windows altogether
([ADR-123](ADR-123-who-holds-the-window.md)), which "Processes and confinement" below doesn't say.

UDP landed on 2026-12-22, with the network grant. What it found and decided is
[ADR-037](ADR-037-udp-on-windows.md).

## Context

[Platform.md](../Platform.md#the-platform-contract) lists what a port provides and leaves "the exact
interface" to an ADR written with the first port. Nothing in the tree touches the platform yet: the
P-code machine, the writer and the compiler run in the test process and in the tools' fronts. The
services, the system tests and confinement all wait on this contract.

[Vision.md](../Vision.md#scope-of-the-first-design) names the rules that decide authority and
commitment, and their harness, as the next design step. The owner chose to take the platform
contract first (2026-12-20). The harness needs no port, so neither blocks the other.

## Decision

### The shape

- **The first stage's rows only.** The memory, processes with confinement, time, randomness, UDP,
  byte stores, IPC and console rows are in the contract, plus a start-up row: the bytes and
  channels a process is handed. Hardware keys wait for their design
  ([Platform.md](../Platform.md#deferred)), because the first stage uses software device keys
  ([ActiveObjects.md](../ActiveObjects.md#what-the-first-stage-is-made-of)). Display and input wait
  too, because the first stage's console is output only.
- **One object, handed in.** `Neuron::Platform::Port` (`Platform/Port.h`) is an abstract class. A
  process's `main` calls `OpenPort()` (`Platform/OpenPort.h`) once and hands what it returns by
  reference to the code that runs there. `OpenPort` is declared in the contract and defined by each
  port, and the linker takes the one the process is built with, so no `main` names a platform. At
  most one port is open in a process at a time, and a second `OpenPort` fails `Invalid`. Nothing reaches the port through a global (AGENTS.md R19). Platform.md
  asks that a simulated platform stay possible, and this shape is what lets one stand in for the
  real port.
- **One thread, and one queue of events.** A process calls its port from one thread. Every call
  returns at once. Whatever takes longer, such as a datagram arriving, a store becoming durable or
  a process ending, comes back as an `Event` (`Platform/Event.h`) from `Wait(deadline)`, in the
  order it happened. A port may run threads of its own inside, and none of them shows above it.
  This is the rule "a service never waits inside the port" made exact.
- **Numbers, not handles.** A process names what its port gave it by a number of the port's own:
  `ChannelId`, `ProcessId`, `RegionId`, `SocketId` or `StoreId`, each a distinct type
  (AGENTS.md R6). A number is never a platform's handle value, and is never given twice in one
  process's life.
- **Six faults.** `PortFault` is the small fixed set Platform.md promises: `Full`, `Closed`,
  `Invalid`, `Denied`, `Exhausted` and `Failed`. [ADR-112](ADR-112-a-damaged-store-is-refused.md) added a
  seventh, `Damaged`. A port maps whatever its platform said to one of them, and the platform's own words
  stay in the port. `Denied` is what confinement looks like from inside: every row is declared for every
  process, and a call the process was not granted is refused by the platform.
- **The port knows no service by name** (AGENTS.md R9). A program and a store are named by short
  strings of ASCII letters and digits that the launcher chooses. What each process is granted is
  stated by the launcher in `ProcessStart`, and the port confines the process to exactly that.
- **The ceilings are chosen, not measured.** There is nothing yet to measure them against. They
  are constants in the contract so that both ends of a channel and every port agree on them
  (AGENTS.md R16):

  | Ceiling | Value | Why that much |
  |---|---|---|
  | `CHANNEL_MESSAGE_BYTES_MAX` | 1 MiB | A component is today's largest message, and ncc's are about 73 KB. The IPC above splits anything larger |
  | `CHANNEL_MESSAGE_COUNT_IN_FLIGHT_MAX`, `CHANNEL_BYTES_IN_FLIGHT_MAX` | 64 messages, 4 MiB | Enough to keep a channel busy, and little enough to hold for every instance |
  | `UDP_DATAGRAM_BYTES_MAX` | 65,507 bytes | The largest UDP payload over IPv4, used for IPv6 too so that one number holds |
  | `UDP_BYTES_IN_FLIGHT_MAX` | 1 MiB | For each socket |
  | `STORE_RECORD_BYTES_MAX`, `STORE_BYTES_IN_FLIGHT_MAX` | 4 MiB, 16 MiB | Until chunking by content is designed |
  | `STARTUP_BYTES_MAX`, `STARTUP_CHANNEL_COUNT_MAX` | 64 KiB, 8 | What a service needs at start, and its channels to the other processes |
  | `CONSOLE_LINE_BYTES_MAX`, `CONSOLE_BYTES_IN_FLIGHT_MAX` | 4 KiB, 64 KiB | Lines for a person to read |

### Processes and confinement

- **Every process the launcher starts runs in a less privileged AppContainer (LPAC), in a job of
  its own.** The AppContainer is made from the installation and the program's name, so each
  program of each installation has its own SID. An LPAC process reaches only what grants its SID
  or a capability it holds, and holds no capability unless the launcher grants one: the network
  gate gets the network capabilities, and the object store gets an access-control entry on the
  installation's store directory. Each job ends its process when the launcher's handle to the job
  closes, and allows it no children (`PROC_THREAD_ATTRIBUTE_CHILD_PROCESS_POLICY`). Microsoft
  documents that this restriction holds only for sandboxed processes that cannot reach privileged
  process handles, which is the case here. A process inherits exactly the handles it is handed,
  through `PROC_THREAD_ATTRIBUTE_HANDLE_LIST` and nothing else. Its process and thread objects
  carry a DACL that leaves out its own AppContainer SID, so that one instance cannot open another
  through the SID the two share (below).
- **The launcher is the one unconfined process, and it stays running** (a second, for one question to a
  security key, is proposed in [ADR-146](ADR-146-who-reaches-the-chip-and-the-security-keys.md)). It starts the services and
  the instances, holds the jobs, and reports each process's end. Microsoft documents that a job's
  completion-port messages are not guaranteed to arrive, so the port does not rely on them. It
  learns that a process ended by waiting on the process's handle, and posts that to its queue as
  `ProcessEnded`.
- **The launcher starts each instance, at the runtime's request.** Microsoft documents that the
  child of a process in an AppContainer typically inherits its parent's token, AppContainer SID
  and all. An instance started by the confined runtime would therefore share the runtime's SID, and a
  fault in the interpreter could reach the process that holds the content keys and the handle
  tables. So the runtime asks the launcher over their channel. The launcher makes a channel pair,
  starts the instance with one end, and hands the runtime the other with `HandChannel`. The end
  arrives in the runtime as `ChannelHandedIn`, labelled with the number the runtime's request
  carried. This narrows Platform.md's rule that a channel is handed over only when a process
  starts: an instance still gets its one channel only at start, and the runtime is the one process
  that receives channels later. It does so only because the launcher granted it
  `receivesChannels`, and only from the launcher. The request the launcher reads from the runtime
  has a fixed shape. *(Widened by the owner, 2026-12-22,
  [ADR-057](ADR-057-what-is-started-again.md): the broker receives a channel too, to a gate that was replaced.)*
- **Instances of one installation share one AppContainer**, the instance program's. A profile for
  each instance would mean a write to the registry for each one started. They are kept apart by
  the DACL on their process and thread objects, and by holding nothing to open: an instance has no
  file, no socket and no name for anything. They could still signal each other through named
  objects in their shared namespace. Apps are trusted for now
  ([Identity.md](../Identity.md#trust-and-threats)), so that is accepted and written down here. A
  profile for each instance is the answer if it ever is not. *(Changed by
  [ADR-142](ADR-142-bringing-in-an-app.md), before a stranger's app can come in: each instance that runs has a profile of
  its own, from 256 that are used again.)*
- **How a process learns its start.** The launcher passes each process a start-up record through
  an inherited pipe that is private to the port. The record holds the handles of its channels, the
  port's own fields (for the object store, the store directory, which comes with the storage row)
  and the start-up bytes. The child's port reads the record in `OpenPort`, before `main`'s code
  uses the port. For a process granted
  `receivesChannels`, the pipe stays open and carries each handed channel's handle value and
  label. The launcher has already duplicated the handle into that process, which it can do because
  it created the process.
- **Configuration comes in on the launcher's command line.** The port hands the launcher its
  command line as UTF-8 start-up bytes. The launcher reads the installation, its UDP address and
  its peer's address from them, and passes each service, over its channels, what its row needs.
  *(Changed by [ADR-056](ADR-056-what-the-launcher-starts-and-grants.md): it comes in the service's start-up
  bytes.)*
  The installation's bytes go back to the launcher's port through `OpenInstallation`, unread, so
  no path is ever interpreted above the port. The fixture keys reach the identity broker as
  records in the installation's byte stores, written there by the fixture tool.
- **One executable per kind of process:** the launcher, the identity broker, the network gate, the
  object store, the runtime service, the placement scheduler and the instance, and since
  [ADR-106](ADR-106-the-screens-process.md) the screen. The first stage's placement scheduler is the stub
  ([ActiveObjects.md](../ActiveObjects.md#what-the-first-stage-is-made-of)), and it is a process from the
  start, as the gate is, so that the launcher hands it its channels in the shape that will stay. Each
  executable's project name is settled when it is added. The runtime service's project cannot be called
  `Runtime`, because the library already is.
- **A program is found beside the port's own binary** *(owner's decision, 2026-12-20)*. A
  program named `Gate` is `Gate.exe`, in the folder of the binary the port is linked into: the
  launcher's executable, or in a test the suite's DLL. The installation is data only, such as the
  store directory, and nothing is copied into it to install. In a developer's build every
  program is already in `x64\Debug\`. A name that is not 1 to `PROGRAM_NAME_BYTES_MAX` ASCII
  letters and digits is `Invalid`, so a name never reaches a path above the port.
- **The port lets each program load its own executable** *(owner's decision, 2026-12-20)*. An
  LPAC process cannot load an image unless its file grants the process's AppContainer SID, or
  every restricted app on the machine, read and execute, and a folder of build output grants
  neither. When it starts a program, the port adds one entry to that executable's ACL, if it is
  not there yet: read and execute, for that program's SID and no other. Granting every restricted
  app was considered and refused: every LPAC on the machine, such as a browser's renderers, could
  then read and run NeuronCore's programs. The ACL entries are a visible side effect on a
  developer's build output, and they are harmless there.

### Processes on Windows

- **The start-up pipe** is a channel pair of the port's own, made as every channel is. The launcher
  keeps one end and the child inherits the other, whose handle value reaches it in its
  environment as `NEURONCORE_STARTUP`, eight hexadecimal digits. The environment holds that,
  `SystemRoot`, and `LOCALAPPDATA`, `TEMP` and `TMP`, which Windows rewrites to point into the
  AppContainer's profile: without them `CreateProcessW` failed with "environment variable not
  found" on the CI runner.
  The record is one message, all little-endian: a `u32` version (2, since ADR-035), a `u32` of
  flags (1 for `receivesChannels`), a `u32` channel count, a `u32` length of the start-up bytes, a
  `u32` length of the store directory's path, then each channel's handle value as a `u32`, then the
  bytes, then the path as UTF-8, which is empty without the storage grant. A handle value fits in 32 bits, because
  Windows shares handles with 32-bit processes. The child reads it synchronously and gives up
  after 10 seconds, and a record that is short, long, of another version or over a ceiling makes
  `OpenPort` fail `Invalid`. A process whose environment has no such variable was started by a
  person, and its start-up bytes are its command line after the program's name, as UTF-8.
- **A handed channel** is duplicated into the running process and announced on the start-up pipe
  as 16 bytes: the handle value as a `u32`, a zero `u32`, and the label as a `u64`. The child's
  port turns each into `ChannelHandedIn` as it waits.
- **Only an unused end can be handed.** An end is joined to its port's completion port the first
  time it is read or written, and Windows keeps that joining with the end's file object, which a
  handle handed to another process shares. So the port joins an end lazily: a new end posts its
  first read at the next `Wait`. An end that has been sent on, or waited on since it was made, is
  `Invalid` to `StartProcess` and to `HandChannel`, and so is a hand to a process not started with
  `receivesChannels`. The launcher makes a pair and hands one end on at once, so this costs it
  nothing.
- **The AppContainer** is named `NeuronCore.`, sixteen hexadecimal digits of the FNV-1a 64-bit
  hash of the installation's bytes, a dot, and the program's name. **Each has a profile**, made
  with `CreateAppContainerProfile` the first time a program of an installation starts and found by
  its name after that. Starting a process in an AppContainer that has none was tried first:
  `CreateProcessW` failed with "file not found" on the CI runner, and Microsoft documents the
  profile as the way to launch one and nothing else. A profile is a registry key and a folder
  under the account's local application data, one for each program of each installation, and it
  stays after the process ends, like the entry on the program's file. Windows grants the
  AppContainer its profile's folder, which would give every process of the program a place to
  write and find again (AGENTS.md R26), so on each start the port gives that folder, and the
  package folder above it, a protected access-control list for the account alone, and the probe
  checks that it can write nothing there. The profile's key in the registry is closed in the same
  way *(2026-12-24)*. The probe had tried it only through `GetAppContainerRegistryLocation`, which is
  refused. Asked for by its path, the key opened for reading and writing on the CI runner, so until
  then a program that was broken into could leave something there for its next start. A profile whose
  key the port has not closed yet is therefore deleted and made anew, which happens once for those
  from before. Where Windows keeps the key is not documented, so a start fails when it is not found.
  **Two more keys are closed with it**, both called `Children`, for AppContainers that this one would make: one below
  the profile's key and one below `AppContainer\Mappings` and the AppContainer's SID. Each has a list of its own that
  lets the AppContainer write, so closing the key above it changes nothing there. A test that holds every key of the
  account against a confined process's token found them, and it now fails for any other. A profile that was deleted
  has to be gone with all three, or the start fails.
  **In the machine's own part of the registry an AppContainer alone lets a process write where Windows lets every
  AppContainer write**, and the port can't close such a key, because that takes an administrator. Since
  [ADR-147](ADR-147-a-second-fence-around-a-confined-process.md) a second fence keeps confined processes from it, unless
  the key also names *Everyone*, the account or its logon, or belongs to the account and lets every AppContainer change
  its list. On the CI runners the only such key is
  `PlayReady\Troubleshooter`, below `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion`, and once more for 32-bit
  programs. Another PC can have other such keys, since drivers and programs bring their own. What that gives away:
  - **It is a way past the gate.** A process that was broken into can leave content there, and another program on that
    PC that works with it can send it on.
  - **What is written stays**, in the clear, in a file of Windows: after the process has ended, after the device was
    locked and after the app is gone. On the runners the key's list lets every account of the PC read and change it.
    Only encryption of the whole disk helps against a stolen one.
  - **It can be filled.** The key is in the whole machine's registry, and the limits of the job don't count what is
    written there. How far Windows lets that go was not measured.

  That key admits the account as one of the PC's users, and the container as one of all containers. A token that no longer
  counts as one of the users was tried first and starts no program. What does work is in ADR-147.

  Removing profiles belongs with installing, which is deferred. The hash names the container; it is not a
  defence, and two installations whose hashes collide would share their programs' SIDs.
- **The job** kills its process when the launcher's handle closes, ends it on an unhandled
  exception rather than reporting it, and allows one active process. **The process** starts
  suspended, is put in its job by `PROC_THREAD_ATTRIBUTE_JOB_LIST` before its first instruction,
  and gets `System32` as its working directory and an inheritable copy of the launcher's output
  handle as its standard output and error, which is where its console lines go. **It is started
  with `DETACHED_PROCESS`**, with no console of its own. A console program given
  `CREATE_NO_WINDOW` still gets a console host, a process Windows starts in the program's job;
  with one active process allowed and no child process, the host cannot start, and the program
  died in its libraries' start with `STATUS_DLL_INIT_FAILED` on the CI runner. Started detached it
  needs no host, and both limits stay. Whether a detached process can write to the launcher's
  console when that is a real console, rather than a pipe as on the CI runner, is not yet shown.
  The launcher finds the profile functions of `userenv.dll` and `combase.dll` when it starts a
  process, rather than linking them, so that no confined process loads them. `StopProcess` ends
  the job, and the process ends with status 1.
- **`OpenInstallation`** takes UTF-8 bytes naming a folder that exists: 1 to 1,024 bytes, no
  control character, once. Anything else is `Invalid`. The port reads the folder to check that it exists,
  and for the byte stores in it.

### The other rows on Windows

- **Waiting.** One I/O completion port per process, read one completion at a time with
  `GetQueuedCompletionStatus` up to the deadline. The deadline is rounded up to whole
  milliseconds, and a wait that wakes early waits again, so `TimedOut` never comes before it. What does not complete through it is posted to it by the port with
  `PostQueuedCompletionStatus`: a flush, a process's end, the console's interrupt.
- **Time.** The monotonic clock is `QueryInterruptTimePrecise`, which keeps counting while the
  machine sleeps, so a deadline that passed during sleep has passed. Microsoft documents its
  import library as `mincore.lib` and no other, so the port names that library. Asking
  `kernel32.dll` for the function by name was tried first: every call failed on the CI runner,
  because the function is reached through the API set `api-ms-win-core-realtime-l1-1-1`. The wall clock is
  `GetSystemTimePreciseAsFileTime`, counted from 1970.
- **Randomness.** `BCryptGenRandom` with the system's preferred generator. The port's own source
  names `bcrypt.lib` with `#pragma comment(lib)`, so the platform's libraries are named in the port
  and in no project file (AGENTS.md R12). That it works inside an LPAC is still to be shown, with
  the processes row.
- **Memory.** `VirtualAlloc` reserves and commits the region as read-write and never executable,
  and the platform gives it zeroed. The port rounds the size up to whole pages for the platform,
  and `RegionBytes` shows exactly the size asked for.
- **IPC.** A channel is one duplex named pipe in message mode, overlapped, that refuses remote
  clients. It is made with `FILE_FLAG_FIRST_PIPE_INSTANCE` and one instance under a name of 16
  random bytes, with a DACL that grants read and write to the account the process runs as and
  nothing to anyone else. The process that made it opens it at once, with `SECURITY_IDENTIFICATION`,
  which takes the one instance, so nothing else can. After that the name is never used again, and
  both ends are handles. **Backpressure is at the sender.** The sending port holds what the pipe
  has not yet accepted, up to the ceilings, and beyond them `Send` answers `Full`. A
  `ChannelWritable` follows once there is room for a message of the largest size. The pipe's own
  buffer, 64 KiB each way, is the platform's and adds to that. A message counts as in flight
  until the port has seen its write finish, which it does only while its process waits.
  **The receiving port reads one message at a time, as its process waits**, so a slow reader
  slows its sender down. Each end keeps one read posted, into 64 KiB at first. A longer message
  grows the buffer to its whole length, and back once it has been delivered, so an end holds the
  ceiling only while a message that large is arriving. A message longer than the ceiling comes
  only from something that is not a port keeping the contract, and the end that receives it
  reports `ChannelClosed` (AGENTS.md R16). A message's bytes stay as they were until the next
  `Wait`, because the end's next read is posted only then. **What `Send` accepted is still sent
  after `CloseChannel`.** A closed end stays inside the port until its last write has finished
  and the platform has let go of its operations, and only then is its pipe closed. The other end
  sees every message, and then `ChannelClosed`. A closed end that nobody reads holds what it had
  queued, at most the ceilings, until its port closes. A port that closes cancels every
  operation still in flight and waits for each to finish before it frees anything.
- **Network.** One `AF_INET6` datagram socket, overlapped, with `IPV6_V6ONLY` off so that it
  carries IPv4 as well, unless the address to bind is IPv4. `SIO_UDP_CONNRESET` is turned off, so
  that an ICMP "port unreachable" does not fail the next receive. The port keeps several receives
  posted on each socket, each with a buffer of `UDP_DATAGRAM_BYTES_MAX`, and drops a datagram that
  arrives cut short.
- **The local network**, added on 2026-12-26 for [ADR-152](ADR-152-finding-a-device-without-an-address.md).
  `SendToLocalNetwork` sends one datagram to IPv4's limited broadcast address, `255.255.255.255`, at a port
  number, from a socket that was allowed to when it was opened (`SO_BROADCAST`). No router passes it on. It
  promises nothing about who hears it. A socket bound to an IPv6 address alone fails it. Whether a socket
  bound to one IPv4 address hears such a datagram, and what the firewall makes of it, **was not tried on a
  real machine**: the contract's test holds the port only to taking or refusing the send.
- **Loopback, for the first stage.** An AppContainer cannot reach the loopback interface, and no
  capability lifts that. The first stage runs two installations on one machine, so a one-time
  setup by an administrator exempts each installation's gate SID, and no other, with
  `NetworkIsolationSetAppContainerConfig`, which Microsoft documents for debugging. That setup is
  for a developer's machine. The second stage runs on two machines and needs none. Microsoft's
  per-app loopback rules were considered and do not serve, because they cover TCP and not UDP.
- **Storage.** (Corrected by ADR-035 and, for the file and for damage, by ADR-112.) The store directory is inside the installation, and its access-control list grants
  the object store's SID. A store is one file, opened for appending only, overlapped and shared
  with no one. `FlushFileBuffers` runs on a thread of the port's, and `StoreDurable` follows it.
  **The port frames each record**, so that a torn end is found and cut, the same way on every
  port. The file starts with 16 bytes: `NCSTORE\0`, a format version (1) as a little-endian `u32`,
  and a zero `u32`. Each record after that is its length as a little-endian `u32`, at most
  `STORE_RECORD_BYTES_MAX`; then a CRC-32C (Castagnoli) of the length's four bytes and the
  record's bytes, as a little-endian `u32`; then the record's bytes, with no padding. On opening,
  the records are read in order. The first one whose header is short, whose length is above the
  ceiling or runs past the end, or whose CRC does not match ends the store there. Everything from
  it to the end is cut off and flushed before `StoreOpened`, which reports how much was cut. The
  CRC finds a torn or damaged write. It is not a defence against anyone, which is in line with
  what Platform.md says is trusted.
- **Console.** The launcher's console, whose output handle every process it starts inherits.
  Writes run on a thread of the port's, because a console handle is not overlapped. A line with a
  line break or another control character in it, or that is not UTF-8, is `Invalid`. **A console
  that answered `Full` says when it has room again, with `ConsoleWritable`** *(owner's decision,
  2026-12-20)*. The contract first had no such event, so a writer told `Full` had no way to learn
  when to try again. Nothing written is dropped while the console works. A real console is given
  each line as UTF-16 through `WriteConsoleW`, which shows it whatever the console's code page is,
  so the port changes nothing about a console it shares. Anything else, such as a pipe or a file,
  is given UTF-8. A process with no output handle is answered `Closed`, and so is every line after
  a write that failed.
- **Stopping.** The launcher's port turns the console's interrupt and close events into
  `StopAsked`. `StopProcess` ends a process through its job. Asking a service to stop cleanly is
  a message over its channel, above the port. When a console is closed, Windows ends the process as
  soon as the port's handler returns, or after a time limit, five seconds by default. So the handler
  does not return, and the program has that long to stop; it is never removed either, because a
  removal could wait for a handler that waits. The handler treats a logoff and a shutdown the same
  way, but Windows documents that it does not send those to an interactive program that has loaded
  `user32.dll` or `gdi32.dll`, so they may end an installation without `StopAsked`. That is a crash
  as far as its stores are concerned, and loses nothing durable (ADR-035).

### Where it lives, and what it runs on

- **One project, `Platform`.** The contract's headers sit directly in `Platform/` and name no
  platform. The Windows port goes in `Platform/Windows/`, which is AGENTS.md §2's one sanctioned
  subdirectory. `Build/CheckProjectFiles.py` now has `PLATFORM_SUBDIRECTORIES =
  {"Platform": {"Windows"}}`, and only files in that directory may include the Windows SDK's
  headers. `.clang-tidy`'s filter matches headers at both depths. `Platform/Port.cpp` defines the
  virtual destructor, so the headers are compiled and checked from today. A port's own headers,
  such as `Platform/Windows/WindowsPort.h`, are included by the files beside them and by nothing
  else, and the checker holds that. A file in `Platform/Windows/` includes its project's `pch.h`,
  which is not beside it: MSVC never opens that file under `/Yu`, and `Build/RunClangTidy.py`
  tells clang where it is.
- **A row not yet written answers `Failed`**, gives no number and raises no event, until the
  change that writes it.
- **The port is tested on the machine the suite runs on** *(owner's decision, 2026-12-20)*.
  `Tests/PlatformTests` opens the real port through `OpenPort`, as a process would. It checks that
  a wait ends at its deadline and not before, that the monotonic clock never moves back, and that
  a region is zero and exactly the size asked for. It checks that randomness fills what it is
  given, and that the console refuses what is not a line. It runs in Debug and in `Asan` like
  every suite. Channels are tested with both ends in the suite's process. **Confinement is
  proved by a probe** *(owner's decision, 2026-12-20)*: `Tests/PortProbe`, a program the suite
  starts through `StartProcess`. It tries to open a file, read the account's profile, write in its
  own profile's folder and in its own registry storage, read the account's registry, open its
  parent, start a process and send a datagram, and reports each answer over its channel. The
  suite holds each answer to a refusal. Two refusals are not "access denied": a child process is
  refused by its own error, and Winsock does not start at all inside an LPAC with no capability,
  which leaves the probe without a socket as surely. That second fact matters to the UDP row: the
  network gate will need more than the network capabilities to start Winsock, or to be something
  other than an LPAC, and that row finds out which. The probe is an application, so it has no `Asan`
  configuration, and the suite's `Asan` run skips the tests that need it. AGENTS.md §2 makes room
  for it in `Tests/` as a test program. The suite does not reference the probe's project, because
  a reference would ask MSBuild to build the probe in `Asan`; the solution builds it beside the
  suite, and a suite run on its own needs the probe built first. NeuronCore's own processes
  get system tests too, which start real installations under a hard timeout.
- **Windows 11 and Windows Server 2022 are the oldest supported.** That covers everything named
  here, with room for the later rows: LPAC came with Windows 10 1703, and
  `QueryInterruptTimePrecise` with Windows 10. The port's own header,
  `Platform/Windows/WindowsSdk.h`, sets `NTDDI_VERSION` to Windows Server 2022's release, the older
  of the two, alongside the rest of the Windows macro family (AGENTS.md §4). `_WIN32_WINNT` is left
  to the SDK, which already gives it Windows 10's value for both. CI runs on Windows Server 2025, which is above
  the floor, so CI shows nothing about the floor itself.

## What this forecloses

- **A process that exits while its console is stalled.** The port writes what is queued before it
  closes, so that the last lines are not lost. A console that has stopped taking output, as
  Windows's console does while text is selected in it, holds the process's exit until it takes
  output again.

- **Waiting inside a call, and threads above the port.** A service that wants a second thread is a
  change to this ADR.
- **Instances that start themselves, and an instance with a second channel.** An instance gets one
  channel, at start, from the launcher.
- **A launcher that exits once the services run**, as Platform.md's process table said it would.
  It stays, because it is the one process allowed to start another.
- **Telling damage in the middle of a store from a torn end.** This no longer holds. ADR-112 tells the
  two apart, in version 2 of the file, and refuses the damaged store.
- **A second encoding of a store's records on another port.** The framing above is the same on
  every port, so the code that reads it is platform-neutral, in `Platform/`. It is a parser of
  bytes from storage, so it gets a fuzz target (AGENTS.md §3), and CRC-32C gets known-answer tests,
  written here (AGENTS.md R14), with the storage row.
- **Loopback inside a confined installation, without an administrator, on one machine.** Two
  installations on one machine need the exemption, and a machine whose owner will not grant it
  runs the first stage on two machines.
