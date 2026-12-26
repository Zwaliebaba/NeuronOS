#!/usr/bin/env python3
"""RunInstallation.py: one machine's part of the two-machine test (Design/Demonstrator.md, "On two machines").

It runs from the package that Build/PrepareInstallations.py makes, on each of the two machines, as an administrator. It
starts from a fresh copy of that machine's installation, opens the Windows firewall for the network gate alone and only
to the other machine, starts Launcher.exe, and takes what it opened back when it ends. Every part first prints the commit
that the package was made from.

Two machines that share nothing but the programs, the second joining the first by short numbers typed on their screens:

  python RunInstallation.py first     makes its own installation
  python RunInstallation.py join      on the second machine: starts with no identity

Once the second is a device of yours, type grant on the first, wait a moment, and type write on the second. Then the
first machine takes the words suspend, lift and remove, which are about the second one, and the second takes write.

Then the backup, the loss of every device and the way back. They go on with what first and join left:

  python RunInstallation.py nodes     on the second machine: the two storage nodes
  python RunInstallation.py backup    the first machine backs up
  python RunInstallation.py recover   all devices are lost, and a new one comes back
  python RunInstallation.py clean     what a closed window left

These put a test program, the stand-in, in the runtime's place (Programs-stand-in): it asks the identity broker what a
person would ask at a screen, and signs with the fixture's software root key. Nothing else is changed.

The parts center and edge do what first and join do, from two installations that PrepareInstallations.py wrote and the
machines copy. The edge starts with the link cut, by two firewall rules that block its gate, and takes cut and restore.

The two scripts find each other on the network by themselves, and the later parts remember where. Or say it, on both:
--address <this machine> --peer <the other one>, as 192.168.1.10 or [2001:db8::10], with :port after it if not 4100.
--unattended, on the edge, restores the link by itself and fails if a step does not come. A peer on this machine
(127.0.0.1) is a rehearsal: its gate is also exempted from loopback isolation, and the firewall rules filter nothing.

EVERY KEY IN THE PACKAGE IS PUBLIC. Run it on a private network only, between machines you own.

Exit 0 when the installation stopped as asked; 1 when something did not start or did not come; 2 on a usage error.
Nothing beyond the Python standard library.
"""
import argparse
import ctypes
import ipaddress
import pathlib
import re
import shutil
import socket
import subprocess
import sys
import time

sys.dont_write_bytecode = True
import RunDemonstrator as demonstrator  # beside this file, in Build/ and in the package
from RunDemonstrator import Failure, note

PACKAGE = pathlib.Path(__file__).resolve().parent
PROGRAMS = PACKAGE / "Programs"
STAND_IN_PROGRAMS = PACKAGE / "Programs-stand-in"  # the same, with the stand-in under the runtime's name
SIGNING_PROGRAMS = PACKAGE / "Programs-signing"  # the same, with a runtime that signs with the fixture's root keys
TOOL = PACKAGE / "Tool"  # Fixture.exe and the components, which leaves the stand-in its questions
RUN = PACKAGE / "Run"
ADDRESSES = RUN / "addresses.txt"  # of both machines, as they were last
HELD = RUN / "held.txt"  # what was backed up: the ledger's total, and the names of the changes
PAPER = RUN / "identity.txt"  # what the person has on paper: the name of the identity, which no lost device tells
ROLES = ("first", "join", "center", "edge", "nodes", "backup", "recover")
PAIRING = ("first", "join")  # the parts with a screen, where one machine joins the other
FIRST_MACHINE = ("first", "center")  # what either leaves is the installation that the later parts back up
SECOND_MACHINE = ("join", "edge")
# Which installation each part runs, and how far from the given port number its gate listens.
INSTALLATIONS = {"first": (("first", 0),), "join": (("join", 0),), "center": (("center", 0),), "edge": (("edge", 0),), "nodes": (("backup-node", 200), ("checkpoint-node", 300)),
                 "backup": (("center", 0),), "recover": (("newcomer", 400),)}
NODE_PORTS = (200, 300)
SEED = 1
PORT_DEFAULT = 4100
BOTH_WRITES = "caller: read: done, the tally is 2"  # one write of each machine, as the edge reads them
BROKER_IS_READY = "The identity broker is ready."
CARRY_OUT_SECONDS = 5  # an identity broker carries out what was left for it soon after its start, and prints nothing
CARRY_OUT_TRIES = 4
CALLER_ENDED = "ended with status 0"
LEDGER = re.compile(r"ledger: posted 1, total (\d+)")
SLOW_POWERSHELL_SECONDS = 5
BACKUP_SECONDS_MAX = 600
RECOVERY_SECONDS_MAX = 900
FINDING_PORT = 4099  # where the two scripts find each other
FINDING_WORD = "NeuronCoreTwoMachines"
RULE_GROUP = "NeuronCore two-machine test"
# ALL RESTRICTED APPLICATION PACKAGES: every less privileged AppContainer, which every process of an installation is.
RESTRICTED_PACKAGES_SID = "*S-1-15-2-2"


def check_processor(programs):
  """Fails on a PC whose processor the programs were not built for. An ARM64 PC starts x64 programs under emulation, and
  the launcher starts, but the confined services then end with status 3221225495 (0xC0000017) before their first line."""
  built, here = demonstrator.program_machine(programs / "Launcher.exe"), demonstrator.native_machine()
  if built != here:
    built_name, here_name = (demonstrator.MACHINE_NAMES.get(value, f"machine {value:#x}") for value in (built, here))
    why, instead = "", f"Use an {built_name} PC for this part"
    if here_name == "ARM64":
      why = " NeuronCore's confined services do not start under emulation."
      instead = "Unpack TwoMachines-arm64.zip here instead, which PrepareInstallations.py --arm64 makes"
    raise Failure(f"these programs are built for {built_name}, and this PC is {here_name}.{why} {instead}")


def read_endpoint(text):
  """'192.168.1.10', '192.168.1.10:4100' or '[2001:db8::10]:4100' as (address, port)."""
  host, port = text, ""
  if text.startswith("["):
    host, _, rest = text[1:].partition("]")
    if rest and not rest.startswith(":"):
      raise argparse.ArgumentTypeError(f"not an address: {text}")
    port = rest[1:]
  elif text.count(":") == 1:
    host, port = text.split(":")
  try:
    address = ipaddress.ip_address(host)
    number = int(port) if port else PORT_DEFAULT
  except ValueError:
    raise argparse.ArgumentTypeError(f"not an address: {text}") from None
  if "%" in host or address.is_link_local or address.is_unspecified or address.is_multicast:
    raise argparse.ArgumentTypeError(f"{host} can't name a machine here. Use its address on the network, not an fe80:: one")
  if not 1 <= number <= 65535:
    raise argparse.ArgumentTypeError(f"not a port number: {port}")
  return address, number


def written(endpoint):
  address, port = endpoint
  return f"[{address}]:{port}" if address.version == 6 else f"{address}:{port}"


# ── The firewall ──


def powershell(command):
  """Runs one command of PowerShell's. Every value put in it here is an address, a number, or a quoted path."""
  started = time.monotonic()
  result = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", "$ErrorActionPreference='Stop'; " + command],
                          capture_output=True, text=True, errors="replace", check=False)
  seconds = time.monotonic() - started
  if seconds > SLOW_POWERSHELL_SECONDS:
    note(f"Windows took {seconds:.0f} seconds over its network settings")  # so that a long silence has a reason
  return result


def quote(text):
  return "'" + str(text).replace("'", "''") + "'"


def rule_name(role, what):
  return f"{RULE_GROUP}: {role} {what}"


def add_rule(role, what, arguments, programs=PROGRAMS):
  result = powershell(f"New-NetFirewallRule -DisplayName {quote(rule_name(role, what))} -Group {quote(RULE_GROUP)} "
                      f"-Protocol UDP -Program {quote(programs / 'Gate.exe')} {arguments} | Out-Null")
  if result.returncode != 0:
    raise Failure(f"Windows did not add the firewall rule for {what}. A company's policy may forbid it. It says:\n{result.stderr.strip()}")


def remove_rules(role, whats=("in", "in backup-node", "in checkpoint-node", "cut out", "cut in", "finding")):
  names = ",".join(quote(rule_name(role, what)) for what in whats)
  powershell(f"Get-NetFirewallRule -DisplayName {names} -ErrorAction SilentlyContinue | Remove-NetFirewallRule")


def open_gate(role, what, own, peer_address, peer_ports, programs=PROGRAMS):
  """Lets the other machine's gates, and nothing else, send to this machine's gate. Outbound is allowed by default. While
  two machines pair, the rule names no address of this machine: a machine that looks for the other sends to the whole
  network, and Windows takes the address a datagram was sent to for the local one."""
  profile = "Any" if peer_address.is_loopback else "Private"
  local = "" if role in PAIRING else f"-LocalAddress {own[0]} "
  add_rule(role, what, f"-Direction Inbound -Action Allow -Profile {profile} {local}-LocalPort {own[1]} "
                       f"-RemoteAddress {peer_address} -RemotePort {','.join(str(port) for port in peer_ports)}", programs)


def set_cut(peer, is_cut):
  """A rule that blocks wins over one that allows, so these two are the cut, whatever else the firewall holds."""
  if is_cut:
    add_rule("edge", "cut out", f"-Direction Outbound -Action Block -Profile Any -RemoteAddress {peer[0]}")
    add_rule("edge", "cut in", f"-Direction Inbound -Action Block -Profile Any -RemoteAddress {peer[0]}")
  else:
    remove_rules("edge", ("cut out", "cut in"))


def check_network(own, peer):
  """What can be seen before anything starts: that the address is this machine's and free, and that Windows calls the
  network private."""
  family = socket.AF_INET6 if own[0].version == 6 else socket.AF_INET
  with socket.socket(family, socket.SOCK_DGRAM) as probe:
    try:
      probe.bind((str(own[0]), own[1]))
    except OSError as error:
      raise Failure(f"{written(own)} is not an address of this machine, or another program uses the port. The system says: {error}") from error
  if peer[0].is_loopback:
    return
  result = powershell(f"(Get-NetConnectionProfile -InterfaceIndex (Get-NetIPAddress -IPAddress {own[0]}).InterfaceIndex).NetworkCategory")
  category = result.stdout.strip()
  if category == "Public":
    raise Failure("Windows calls this network public, and this test is for a private one only. If it is your own, say so in\n"
                  "Settings > Network & internet > the connection > Private network, and run this again")
  if category not in ("Private", "DomainAuthenticated"):
    note(f"could not learn what kind of network this is ({category or result.stderr.strip()}). The rule is for private networks")


def grant_libraries(programs=PROGRAMS):
  """A confined program loads the C runtime beside it only if it may read it (ADR-025). The port grants each program its
  own executable, and these libraries are nobody's secret."""
  for library in sorted(programs.glob("*.dll")):
    result = subprocess.run(["icacls.exe", str(library), "/grant", f"{RESTRICTED_PACKAGES_SID}:(RX)"], capture_output=True, check=False)
    if result.returncode != 0:
      raise Failure(f"can't let the confined programs read {library}")


# ── The installation ──


class Half:
  """What RunDemonstrator's Installation and exemption take: a name, a folder and the launcher's arguments."""

  def __init__(self, name, own, peer, has_screen=False):
    self.name = name
    self._has_screen = has_screen
    self.folder = RUN / name
    self._own = own
    self._peer = peer

  def launcher_arguments(self):
    peer = ["--peer", written(self._peer)] if self._peer is not None else []
    screen = ["--screen", "on"] if self._has_screen else []
    return ["--installation", str(self.folder), "--address", written(self._own), *peer, *screen]


def fresh_copy(half):
  """Each run starts from what was prepared. Both machines must: one that remembers the last run doesn't fit a fresh one."""
  prepared = PACKAGE / "Installations" / half.name
  if not prepared.is_dir():
    raise Failure(f"{prepared} is not there. Run this from the package that PrepareInstallations.py made, whole")
  remove_folder(half.folder)
  shutil.copytree(prepared, half.folder)


def remove_folder(folder):
  if folder.exists():
    try:
      shutil.rmtree(folder)
    except OSError as error:
      raise Failure(f"can't empty {folder}: {error}\nIf a Launcher.exe is still running, end it in Task Manager") from error


# ── The tool ──


def fixture(arguments):
  result = subprocess.run([str(TOOL / "Fixture.exe"), *arguments], capture_output=True, text=True, errors="replace", check=False)
  if result.returncode != 0:
    raise Failure(f"Fixture.exe did not do what was asked: {result.stderr.strip() or result.stdout.strip()}")
  return result.stdout


def changes(folder):
  """The names of the changes that a stopped installation's store holds."""
  return set(fixture(["--changes", str(folder)]).split())


def hexadecimal(address, port):
  packed = address.packed if address.version == 6 else bytes(10) + b"\xff\xff" + address.packed
  return f"{packed.hex()}:{port}"


def left_by(roles):
  """The installation that one of these parts left on this machine, or None. A machine keeps one of them at a time."""
  return next((RUN / role for role in roles if (RUN / role).is_dir()), None)


def leave_questions(half, stand_in_role, nodes, more=()):
  arguments = ["--stand-in", stand_in_role, "--installation", str(half.folder), "--seed", str(SEED), *more]
  if nodes is not None:
    address, port = nodes
    arguments += ["--backup", hexadecimal(address, port + NODE_PORTS[0]), "--checkpoint", hexadecimal(address, port + NODE_PORTS[1])]
  fixture(arguments)


def attend(role, peer, actions):
  """Takes words from the keyboard until stop. `actions` are the part's own words, each with what it does."""
  while True:
    try:
      word = input().strip().lower()
    except EOFError:
      return
    if word == "stop":
      return
    if word in actions:
      actions[word]()
    elif role == "edge" and word in ("cut", "restore"):
      set_cut(peer, word == "cut")
      note(f"the link is {'cut' if word == 'cut' else 'whole'}")
    elif word:
      words = [*(["cut", "restore"] if role == "edge" else []), *actions, "stop"]
      note(f"type {', '.join(words)}")


def watch_edge(edge, peer):
  if not edge.wait_for(demonstrator.OWED, demonstrator.STEP_SECONDS_MAX):
    raise Failure("the edge did not say that a write is owed")
  time.sleep(demonstrator.CUT_SECONDS_UNATTENDED)
  if edge.count(demonstrator.SYNCED) != 0:
    raise Failure("the edge synced over a cut link")
  set_cut(peer, False)
  note("the link is whole")
  if not edge.wait_for(demonstrator.CALLER_ENDED + " 0", demonstrator.STEP_SECONDS_MAX) or edge.count(demonstrator.SYNCED) == 0:
    raise Failure("the edge did not say that it is synced and owes nothing")
  if edge.count(BOTH_WRITES) == 0:
    raise Failure("the center's write did not reach the edge")
  note("both machines' writes arrived")


def joined_step(half, step):
  return fixture_step(["--joined", step, "--installation", str(half.folder), "--merge", str(TOOL / "Tally.component"),
                       "--caller", str(TOOL / "Caller.component")])


def fixture_step(arguments):
  """One step of Fixture.exe at a stopped installation. False when that does not hold yet what the step reads."""
  result = subprocess.run([str(TOOL / "Fixture.exe"), *arguments], capture_output=True, text=True, errors="replace", check=False)
  if result.returncode == 2:
    return False
  if result.returncode != 0:
    raise Failure(f"Fixture.exe did not do what was asked: {result.stderr.strip() or result.stdout.strip()}")
  return True


def prepare_role(role, halves, nodes):
  """Puts in place what a part starts from."""
  if role in (*FIRST_MACHINE, *SECOND_MACHINE):
    for left in FIRST_MACHINE if role in FIRST_MACHINE else SECOND_MACHINE:
      remove_folder(RUN / left)
  if role in PAIRING:
    halves[0].folder.mkdir(parents=True)
    if role == "first":  # keys drawn here and now, on this machine alone (the root keys stay the fixture's)
      fixture(["--seed", str(SEED), "--alone", "--both-ways", "--center", str(halves[0].folder),
               "--merge", str(TOOL / "Tally.component"), "--central", str(TOOL / "Ledger.component"),
               "--caller", str(TOOL / "Caller.component")])
  elif role in ("center", "edge", "nodes"):
    for half in halves:
      fresh_copy(half)
    if role == "nodes":
      own_device = left_by(SECOND_MACHINE)
      if own_device is None:
        raise Failure("this machine has run neither join nor edge yet, so it knows no device whose backup to take")
      for half in halves:
        leave_questions(half, half.name, None, ("--serves", str(own_device)))
  elif role == "backup":
    held = changes(halves[0].folder)
    total = RUN / "total.txt"
    if not held or not total.is_file():
      raise Failure(f"the installation {halves[0].name} has done no work yet. Run it first, to the end")
    HELD.write_text("\n".join([total.read_text(encoding="ascii").strip(), *sorted(held)]) + "\n", encoding="ascii")
    PAPER.write_text(fixture(["--name-of", str(halves[0].folder)]), encoding="ascii")
    note(f"this machine holds {len(held)} change(s), and its ledger says {total.read_text(encoding='ascii').strip()}")
    leave_questions(halves[0], "center", nodes)
  else:
    if not HELD.is_file():
      raise Failure("no backup was made from this machine: run backup first")
    for name in (*FIRST_MACHINE, *SECOND_MACHINE):
      remove_folder(RUN / name)  # the devices are lost, and every key they had with them
    note("this machine's device is deleted, with every key it had, and the other machine's is not asked. A new, empty")
    note("installation comes back from the two nodes")
    fresh_copy(halves[0])
    leave_questions(halves[0], "recover", nodes, ("--identity-name", PAPER.read_text(encoding="ascii").strip()))


def open_network(role, own, peer, nodes, programs):
  """The firewall rules of one part. `own` and `peer` are this machine's address and the other's, with their port bases."""
  if role in ("center", "edge", *PAIRING):
    open_gate(role, "in", own, peer[0], (peer[1],), programs)
  elif role == "nodes":
    for name, offset in INSTALLATIONS[role]:
      open_gate(role, f"in {name}", (own[0], own[1] + offset), peer[0], (peer[1], peer[1] + INSTALLATIONS["recover"][0][1]), programs)
  else:
    offset = INSTALLATIONS[role][0][1]
    open_gate(role, "in", (own[0], own[1] + offset), nodes[0], tuple(nodes[1] + node for node in NODE_PORTS), programs)


def finish_backup(installation):
  if not installation.wait_for("the backup is whole on the nodes", BACKUP_SECONDS_MAX):
    raise Failure("the backup did not become whole. The lines above say what the stand-in saw")


def finish_recovery(installation):
  if not installation.wait_for("recovered. The backup is", RECOVERY_SECONDS_MAX):
    raise Failure("the recovery did not finish. The lines above say what the stand-in saw")
  if installation.count("recovered. The backup is verified, and this device may write") != 1:
    raise Failure("the backup was not found whole")
  if not installation.wait_for("no lost device is left to remove", RECOVERY_SECONDS_MAX):
    raise Failure("the recovery key was not unlocked, or a lost device was not removed. The lines above say how far it came")


def write_on(half):
  """The new device takes over what the lost ones decided, with the product's own runtime, and its ledger counts on."""
  if not joined_step(half, "takeover") or not joined_step(half, "start"):
    raise Failure("the new device does not hold what it needs to take the objects over")
  note("the stand-in has done its part. The product's own runtime starts, and writes on where the lost device stopped")
  before = int(HELD.read_text(encoding="ascii").split()[0])
  installation = demonstrator.start(half, PROGRAMS)
  try:
    if not installation.wait_for(f"ledger: posted 1, total {before + 1}", demonstrator.STEP_SECONDS_MAX):
      raise Failure(f"the new device did not write on. Its ledger had to come to {before + 1}")
    time.sleep(CARRY_OUT_SECONDS)
  finally:
    status = installation.stop()
  if status != 0:
    raise Failure(f"the {half.name} did not stop as asked")
  note(f"the ledger was at {before} when every device was lost, and the new device brought it to {before + 1}")
  note("the test passed. Here both nodes are one machine, so this does not show that they are independent")


def compare_changes(half):
  held = set(HELD.read_text(encoding="ascii").split()[1:])
  missing = held - changes(half.folder)
  if missing:
    raise Failure(f"{len(missing)} of the {len(held)} changes that were backed up did not come back")
  note(f"all {len(held)} change(s) that were backed up are at the new device")


class Words:
  """What the person can type at a machine while its installation runs. Each word stops the installation, has the tool
  leave something in its store, and starts it again. No screen of the product can do these for a program yet."""

  def __init__(self, half, installations, programs):
    self._half = half
    self._installations = installations
    self._programs = programs
    self.total = 0  # the ledger's, as this machine printed it last

  def actions(self, role):
    if role in SECOND_MACHINE:
      return {"write": self.write, "restart": self.restart}
    return ({"grant": self.grant} if role == "first" else {}) | {"suspend": self.suspend, "lift": self.lift, "remove": self.remove,
                                                                 "restart": self.restart}

  def stopped(self, step):
    """Does `step` while the installation is stopped, starts it again, and says what the step gave."""
    if self._installations[0].stop() != 0:
      raise Failure(f"the {self._half.name} did not stop as asked")
    self.look()
    done = step()
    self._installations[0] = demonstrator.start(self._half, self._programs)
    return done

  def look(self):
    self.total = max([self.total, *self._installations[0].numbers(LEDGER)])

  def grant(self):
    if self.stopped(lambda: joined_step(self._half, "grant")):
      note("granted. Wait ten seconds, then type write on the other machine")
    else:
      note("nothing to grant yet: the other machine has to be a device of yours. Add it on the screen, and type grant again")

  def restart(self):
    self.stopped(lambda: True)
    note("started again")

  def write(self):
    if self.stopped(lambda: joined_step(self._half, "start")):
      note(f'the program writes once more. "{CALLER_ENDED}" below means that the other machine took it. If "writes owed: 1"')
      note("stays the last line, the other machine takes nothing from this one now. The program gives up after two minutes")
    else:
      note("nothing to write with yet: what the first machine granted has not arrived. Wait a little and type write again")

  def identity(self, *steps):
    """What a person does to the other device, carried out by this machine's identity broker. The broker prints nothing
    when it has, so the installation is stopped again to ask the tool. A broker that can't do it yet refuses, and then
    it is asked anew: a root key signs only what the broker prepared last."""
    for _ in range(CARRY_OUT_TRIES):
      for step in steps:
        note(f"{step}: starting again to have it done, and once more to see that it is")
        if not self.stopped(lambda step=step: fixture_step(self.arguments(step))):
          return False
        if not self._installations[0].wait_for(BROKER_IS_READY, demonstrator.START_SECONDS_MAX):
          raise Failure("the identity broker did not start")
        time.sleep(CARRY_OUT_SECONDS)
        if not self.stopped(lambda: fixture_step(self.arguments("check"))):
          note(f"the broker has not done {step} yet")
          break
      else:
        return True
    return False

  def arguments(self, step):
    return ["--identity", step, "--installation", str(self._half.folder), "--seed", str(SEED)]

  def suspend(self):
    if self.identity("suspend"):
      note("suspended: this machine takes nothing from the other one now. Type write there: no new line from the ledger comes here")
    else:
      note("nothing was suspended. Is the other machine a device of yours, and not removed?")

  def lift(self):
    if self.identity("lift", "submit"):
      note("lifted, signed by the root key. The other machine hears of it by itself, and starts again under a new working key.")
      note("What it still owed then arrives: the ledger here counts on")
    else:
      note("nothing was lifted")

  def remove(self):
    if self.identity("remove", "submit"):
      note("removed, signed by the root key, with this machine as the heir. Type write on the other one: it is refused from now on,")
      note("also after both have started again")
    else:
      note("nothing was removed")


# ── Finding the other machine ──


def package_commit():
  """The commit the package was made from, or unknown. A + at the end: with changes that were not committed."""
  try:
    text = (PACKAGE / "Commit.txt").read_text(encoding="ascii").strip()
  except OSError:
    return "unknown"
  return text if re.fullmatch(r"[0-9a-f]{40}\+?", text) else "unknown"


def own_addresses():
  found = {ipaddress.ip_address(info[4][0]) for info in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET)}
  return sorted(address for address in found if not (address.is_loopback or address.is_link_local))


def find_other(is_first, commit, addresses, seconds_max=None):
  """The address of this machine and of the other one, both on one network, once both scripts look for each other. The
  second calls to everyone on every network it is on, the first answers with where it heard it, and the second agrees.
  Whoever answers learns nothing and proves nothing: the numbers on the two screens are what tells one machine from
  another. None when it takes longer than `seconds_max`."""
  started = time.monotonic()
  has_told = False
  with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as hearing:
    hearing.bind(("", FINDING_PORT))
    hearing.settimeout(1)

    def send(source, target, *words):
      with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sending:
        try:
          sending.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
          sending.bind((str(source), 0))
          sending.sendto(" ".join((FINDING_WORD, commit, *map(str, words))).encode("ascii"), (str(target), FINDING_PORT))
        except OSError:
          pass  # a network that is gone, or takes no broadcast: there are others, and it is tried again

    while seconds_max is None or time.monotonic() - started < seconds_max:
      if not is_first:
        for address in addresses:
          send(address, "255.255.255.255", "hello")
      if not has_told and time.monotonic() - started > 30:
        has_told = True
        note("the other machine is not found yet. Does its script run too? If Windows calls either network public, it hears")
        note("nothing. You can also stop here with Ctrl+C and give --address and --peer on both")
      try:
        data, (source, _) = hearing.recvfrom(512)
        word, other_commit, what, *more = data.decode("ascii").split(" ")
        source = ipaddress.ip_address(source)
      except (TimeoutError, OSError, ValueError):
        continue
      if word != FINDING_WORD or not source.is_private or what not in (("hello", "agreed") if is_first else ("here",)):
        continue
      if is_first:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
          probe.connect((str(source), FINDING_PORT))  # sends nothing: Windows picks the address that reaches it
          own = ipaddress.ip_address(probe.getsockname()[0])
        send(own, source, "here", source)
      else:
        own = next((address for address in addresses if [str(address)] == more), None)
        if own is None:
          continue
        for _ in range(5):
          send(own, source, "agreed")
          time.sleep(0.1)
      if other_commit != commit:
        raise Failure(f"the other machine's package was made from another commit.\n  this machine:  {commit}\n"
                      f"  the other one: {other_commit}\n"
                      "Run git pull, build and prepare on both, so that both say the same")
      if what != "hello":
        return own, source
  return None


def where(role, own, peer):
  """This machine's address and the other's: as given, as remembered, or found."""
  if own is not None:
    return own, peer
  if role not in (*PAIRING, "center", "edge"):
    if not ADDRESSES.is_file():
      raise Failure("where the other machine is was not found out here yet: give --address and --peer")
    return tuple(read_endpoint(line) for line in ADDRESSES.read_text(encoding="ascii").split())
  note(f"looking for the other machine. Start its part there now: python RunInstallation.py "
       f"{ {'first': 'join', 'join': 'first', 'center': 'edge', 'edge': 'center'}[role] }")
  result = powershell(f"New-NetFirewallRule -DisplayName {quote(rule_name(role, 'finding'))} -Group {quote(RULE_GROUP)} -Protocol UDP "
                      f"-Direction Inbound -Action Allow -Profile Private,Domain -LocalPort {FINDING_PORT} "
                      "-RemoteAddress LocalSubnet | Out-Null")
  if result.returncode != 0:
    raise Failure(f"Windows did not add a firewall rule. Give --address and --peer on both. It says:\n{result.stderr.strip()}")
  try:
    own, peer = find_other(role in FIRST_MACHINE, package_commit(), own_addresses())
  finally:
    remove_rules(role, ("finding",))
  note(f"found: this machine is {own}, the other one is {peer}")
  return (own, PORT_DEFAULT), (peer, PORT_DEFAULT)


def remember(own, peer):
  RUN.mkdir(exist_ok=True)
  ADDRESSES.write_text(f"{written(own)}\n{written(peer)}\n", encoding="ascii")


def run(role, own, peer, nodes, is_unattended):
  ctypes.WinDLL("kernel32").AllocConsole()  # fails if there is a console, which is what stopping an installation needs
  programs = {"first": SIGNING_PROGRAMS, "join": PROGRAMS, "center": PROGRAMS, "edge": PROGRAMS}.get(role, STAND_IN_PROGRAMS)
  nodes = nodes or peer
  missing = [name for name in demonstrator.PROGRAMS if name != "Fixture.exe" and not (programs / name).exists()]
  if missing:
    raise Failure(f"not in {programs}: {', '.join(missing)}. Copy the whole package")
  check_processor(programs)
  halves = []
  names = INSTALLATIONS[role]
  if role == "backup":
    left = left_by(FIRST_MACHINE)
    if left is None:
      raise Failure("this machine has run neither first nor center yet: there is nothing to back up")
    names = ((left.name, 0),)
  for name, offset in names:
    address = (own[0], own[1] + offset)
    has_peer = role in ("center", "edge", "backup", *PAIRING)
    halves.append(Half(name, address, peer if has_peer else None, role in PAIRING))
  remove_rules(role)  # what an earlier run left, if its window was closed
  for name, offset in INSTALLATIONS[role]:
    check_network((own[0], own[1] + offset), peer)
  remember(own, peer)
  installations = []
  words = Words(halves[0], installations, programs)
  added = []
  is_stopped = True
  is_done = False
  try:
    prepare_role(role, halves, nodes)
    grant_libraries(programs)
    if role == "recover":
      grant_libraries(PROGRAMS)  # it ends with the product's own runtime
    if peer[0].is_loopback:
      added = demonstrator.exempt_gates(tuple(halves))
    open_network(role, own, peer, nodes, programs)
    if role == "edge":
      set_cut(peer, True)
    # One after the other: two launchers that start at one moment write the same access lists (ADR-070).
    for half in halves:
      installations.append(demonstrator.start(half, programs))
    if role == "center":
      note(f"the center listens on {written(own)} for {written(peer)}. Now start the edge")
      note("When the edge has synced, type suspend, lift or remove here, or stop")
    elif role == "edge":
      note(f'the link is cut. When the edge says "{demonstrator.OWED}", type restore, within two minutes')
    elif role == "first":
      note(f"this machine listens on {written(own)}: that is the address to type on the other one's screen. Add it as a device of")
      note("yours on the two screens. Then type grant")
    elif role == "join":
      note(f"on the screen, make this one of your devices. The address it asks for is {written(peer)}")
      note("When it says that it is one, type grant on the first machine, wait ten seconds, and type write here")
    elif role == "nodes":
      note("the two storage nodes serve the first machine's device. Leave them running, and type stop when the recovery is done")
    if role == "backup":
      finish_backup(installations[0])
    elif role == "recover":
      finish_recovery(installations[0])
    elif is_unattended:
      watch_edge(installations[0], peer)
    if role in (*FIRST_MACHINE, *SECOND_MACHINE):
      attend(role, peer, words.actions(role))
    elif role == "nodes":
      attend(role, peer, {})
    if role in FIRST_MACHINE:
      words.look()
      (RUN / "total.txt").write_text(f"{words.total}\n", encoding="ascii")
      note(f"the ledger says {words.total}")
    is_done = True
  except KeyboardInterrupt:
    pass
  finally:
    for installation in reversed(installations):
      status = installation.stop()
      note(f"the {installation.name} " + ("had to be ended" if status is None else f"stopped with status {status}"))
      is_stopped = is_stopped and status == 0
    remove_rules(role)
    demonstrator.remove_exemptions(added)
  if is_done and role == "recover":
    compare_changes(halves[0])
    write_on(halves[0])
  return 0 if is_done and is_stopped else 1


def clean():
  for role in ROLES:
    remove_rules(role)
    for name, _ in INSTALLATIONS[role]:
      if (RUN / name).exists():
        sid = demonstrator.gate_sid(Half(name, None, None))
        if demonstrator.is_exempt(sid):
          demonstrator.remove_exemptions([sid])
  note("the firewall rules and loopback exemptions of this package are gone")
  return 0


def main():
  parser = argparse.ArgumentParser(description="One machine's part of the two-machine test.")
  parser.add_argument("role", choices=(*ROLES, "clean"))
  parser.add_argument("--address", type=read_endpoint, help="this machine's address on the network, with :port if not 4100")
  parser.add_argument("--peer", type=read_endpoint, help="the other machine's")
  parser.add_argument("--nodes", type=read_endpoint, help="where the two storage nodes are, if not at --peer")
  parser.add_argument("--unattended", action="store_true", help="on the edge: restore the link without a keyboard and check each step")
  arguments = parser.parse_args()
  if arguments.role != "clean":
    if (arguments.address is None) != (arguments.peer is None):
      parser.error("--address and --peer go together")
  if arguments.role != "clean" and arguments.address is not None:
    if arguments.nodes is not None and arguments.nodes[0].version != arguments.address[0].version:
      parser.error("--address and --nodes are both IPv4 or both IPv6")
    if arguments.address[1] > 65535 - 400:
      parser.error("the port number leaves no room for the other installations: take one below 65135")
    if arguments.address[0].version != arguments.peer[0].version:
      parser.error("--address and --peer are both IPv4 or both IPv6")
  elif arguments.nodes is not None:
    parser.error("--nodes needs --address and --peer")
  if arguments.unattended and arguments.role != "edge":
    parser.error("--unattended is for the edge")
  try:
    if sys.platform != "win32":
      raise Failure("NeuronCore runs on Windows only")
    if not ctypes.WinDLL("shell32").IsUserAnAdmin():
      raise Failure("this changes the Windows firewall, which takes an administrator. Right-click your command prompt in the\n"
                    "Start menu, choose 'Run as administrator', go to this folder and run this again")
    if arguments.role == "clean":
      return clean()
    note(f"this package was made from commit {package_commit()}")
    own, peer = where(arguments.role, arguments.address, arguments.peer)
    return run(arguments.role, own, peer, arguments.nodes, arguments.unattended)
  except Failure as failure:
    print(f"RunInstallation: {failure}", file=sys.stderr)
    return 1
  except KeyboardInterrupt:
    return 1


if __name__ == "__main__":
  sys.exit(main())
