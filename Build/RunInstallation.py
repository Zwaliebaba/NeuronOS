#!/usr/bin/env python3
"""RunInstallation.py: one machine's part of the two-machine test (Design/Demonstrator.md, "On two machines").

It runs from the package that Build/PrepareInstallations.py makes, on each of the two machines, as an administrator. It
starts from a fresh copy of that machine's installation, opens the Windows firewall for the network gate alone and only
to the other machine, starts Launcher.exe, and takes what it opened back when it ends. The edge's half also cuts the
link, with two firewall rules that block its gate, and the link starts cut.

Two machines that share nothing but the programs, the second joining the first by short numbers typed on their screens:

  python RunInstallation.py first --address <this machine> --peer <the other machine>   makes its own installation
  python RunInstallation.py join  --address <this machine> --peer <the first machine>   starts with no identity

Once the second is a device of yours, type grant on the first, wait a moment, and type start on the second.

The other parts start from the installations that PrepareInstallations.py wrote, and the machines copy them:

  python RunInstallation.py center --address <this machine> --peer <the edge's machine>
  python RunInstallation.py edge   --address <this machine> --peer <the center's machine>   then type restore
  python RunInstallation.py nodes   --address <this machine> --peer <the center's machine>   the two storage nodes
  python RunInstallation.py backup  --address <this machine> --peer <the nodes' machine>     the center backs up
  python RunInstallation.py recover --address <this machine> --peer <the nodes' machine>     all devices are lost
  python RunInstallation.py clean                                                            what a closed window left

The last three put a test program, the stand-in, in the runtime's place (Programs-stand-in): it asks the identity broker
what a person would ask at a screen, and signs with the fixture's software root key. Nothing else is changed.

An address is 192.168.1.10 or [2001:db8::10], with :port after it if not 4100. --unattended, on the edge, restores the
link by itself and fails if a step does not come. A peer on this machine (127.0.0.1) is a rehearsal: its gate is also
exempted from loopback isolation, and the firewall rules then filter nothing.

EVERY KEY IN THE PACKAGE IS PUBLIC. Run it on a private network only, between machines you own.

Exit 0 when the installation stopped as asked; 1 when something did not start or did not come; 2 on a usage error.
Nothing beyond the Python standard library.
"""
import argparse
import ctypes
import ipaddress
import pathlib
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
ROLES = ("first", "join", "center", "edge", "nodes", "backup", "recover")
PAIRING = ("first", "join")  # the parts with a screen, where one machine joins the other
# Which installation each part runs, and how far from the given port number its gate listens.
INSTALLATIONS = {"first": (("first", 0),), "join": (("join", 0),), "center": (("center", 0),), "edge": (("edge", 0),), "nodes": (("backup-node", 200), ("checkpoint-node", 300)),
                 "backup": (("center", 0),), "recover": (("newcomer", 400),)}
NODE_PORTS = (200, 300)
SEED = 1
PORT_DEFAULT = 4100
BOTH_WRITES = "caller: read: done, the tally is 2"  # one write of each machine, as the edge reads them
SLOW_POWERSHELL_SECONDS = 5
BACKUP_SECONDS_MAX = 600
RECOVERY_SECONDS_MAX = 900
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


def remove_rules(role, whats=("in", "in backup-node", "in checkpoint-node", "cut out", "cut in")):
  names = ",".join(quote(rule_name(role, what)) for what in whats)
  powershell(f"Get-NetFirewallRule -DisplayName {names} -ErrorAction SilentlyContinue | Remove-NetFirewallRule")


def open_gate(role, what, own, peer_address, peer_ports, programs=PROGRAMS):
  """Lets the other machine's gates, and nothing else, send to this machine's gate. Outbound is allowed by default."""
  profile = "Any" if peer_address.is_loopback else "Private"
  add_rule(role, what, f"-Direction Inbound -Action Allow -Profile {profile} -LocalAddress {own[0]} -LocalPort {own[1]} "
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
    self.folder = PACKAGE / "Run" / name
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


def leave_questions(half, stand_in_role, nodes):
  made = (PACKAGE / "Time.txt").read_text(encoding="ascii").strip()
  arguments = ["--stand-in", stand_in_role, "--installation", str(half.folder), "--seed", str(SEED), "--time", made,
               "--merge", str(TOOL / "Tally.component"), "--central", str(TOOL / "Ledger.component"),
               "--caller", str(TOOL / "Caller.component")]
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
      words = ["cut", "restore"] if role == "edge" else list(actions)
      note(f"type {', '.join([*words, 'stop'])}" if words else "type stop. The link is cut and restored on the edge's machine")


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


def joined_step(half, step):
  """Fixture.exe --joined at a stopped installation. False when the installation does not hold yet what the step reads."""
  arguments = ["--joined", step, "--installation", str(half.folder), "--merge", str(TOOL / "Tally.component"),
               "--caller", str(TOOL / "Caller.component")]
  result = subprocess.run([str(TOOL / "Fixture.exe"), *arguments], capture_output=True, text=True, errors="replace", check=False)
  if result.returncode == 1:
    return False
  if result.returncode != 0:
    raise Failure(f"Fixture.exe did not do what was asked: {result.stderr.strip() or result.stdout.strip()}")
  return True


def prepare_role(role, halves, nodes):
  """Puts in place what a part starts from."""
  if role in PAIRING:
    remove_folder(halves[0].folder)
    halves[0].folder.mkdir(parents=True)
    if role == "first":  # keys drawn here and now, on this machine alone (the root keys stay the fixture's)
      fixture(["--seed", str(SEED), "--alone", "--both-ways", "--center", str(halves[0].folder),
               "--merge", str(TOOL / "Tally.component"), "--central", str(TOOL / "Ledger.component"),
               "--caller", str(TOOL / "Caller.component")])
  elif role in ("center", "edge", "nodes"):
    for half in halves:
      fresh_copy(half)
    if role == "nodes":
      for half in halves:
        leave_questions(half, half.name, None)
  elif role == "backup":
    if not halves[0].folder.is_dir():
      raise Failure("this machine has not run the center yet: there is nothing to back up")
    held = changes(halves[0].folder)
    if not held:
      raise Failure("the center's store holds no change. Run the center and the edge first")
    (PACKAGE / "Run" / "held.txt").write_text("\n".join(sorted(held)) + "\n", encoding="ascii")
    note(f"the center holds {len(held)} change(s)")
    leave_questions(halves[0], "center", nodes)
  else:
    if not (PACKAGE / "Run" / "held.txt").is_file():
      raise Failure("no backup was made from this machine: run backup first")
    for name in ("center", "edge"):
      remove_folder(PACKAGE / "Run" / name)  # the devices are lost, and every key they had with them
    note("the center and the edge of this machine are deleted. A new, empty installation comes back from the two nodes")
    fresh_copy(halves[0])
    leave_questions(halves[0], "recover", nodes)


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


def compare_changes(half):
  held = set((PACKAGE / "Run" / "held.txt").read_text(encoding="ascii").split())
  missing = held - changes(half.folder)
  if missing:
    raise Failure(f"{len(missing)} of the {len(held)} changes the center held did not come back")
  note(f"all {len(held)} change(s) that the center held are at the new device")
  note("what this did not show: content that was encrypted for the lost devices alone does not open again, because no build")
  note("can make the recovery key's private half yet. Here both nodes are one machine, so they are not independent")


def do_joined_step(role, half, installations, programs):
  """Stops this machine's installation, has the tool add what the joined machine needs, and starts it again."""
  if installations[0].stop() != 0:
    raise Failure(f"the {half.name} did not stop as asked")
  done = joined_step(half, "grant" if role == "first" else "start")
  installations[0] = demonstrator.start(half, programs)
  if not done:
    note("nothing to do yet: on the first machine the other has to be a device of yours, and on the second the first's "
         "grant has to have arrived. Wait a little and type it again")
  elif role == "first":
    note("granted. Wait ten seconds, then type start on the other machine")
  else:
    note("the program is started")


def run(role, own, peer, nodes, is_unattended):
  ctypes.WinDLL("kernel32").AllocConsole()  # fails if there is a console, which is what stopping an installation needs
  programs = {"first": SIGNING_PROGRAMS, "join": PROGRAMS, "center": PROGRAMS, "edge": PROGRAMS}.get(role, STAND_IN_PROGRAMS)
  nodes = nodes or peer
  missing = [name for name in demonstrator.PROGRAMS if name != "Fixture.exe" and not (programs / name).exists()]
  if missing:
    raise Failure(f"not in {programs}: {', '.join(missing)}. Copy the whole package")
  check_processor(programs)
  halves = []
  for name, offset in INSTALLATIONS[role]:
    address = (own[0], own[1] + offset)
    has_peer = role in ("center", "edge", "backup", *PAIRING)
    halves.append(Half(name, address, peer if has_peer else None, role in PAIRING))
  remove_rules(role)  # what an earlier run left, if its window was closed
  for name, offset in INSTALLATIONS[role]:
    check_network((own[0], own[1] + offset), peer)
  installations = []
  added = []
  is_stopped = True
  is_done = False
  try:
    prepare_role(role, halves, nodes)
    grant_libraries(programs)
    if peer[0].is_loopback:
      added = demonstrator.exempt_gates(tuple(halves))
    open_network(role, own, peer, nodes, programs)
    if role == "edge":
      set_cut(peer, True)
    # One after the other: two launchers that start at one moment write the same access lists (ADR-070).
    for half in halves:
      installations.append(demonstrator.start(half, programs))
    if role == "center":
      note(f"the center listens on {written(own)} for {written(peer)}. Now start the edge. Type stop when the edge is done")
    elif role == "edge":
      note(f'the link is cut. When the edge says "{demonstrator.OWED}", type restore, within two minutes')
    elif role == "first":
      note(f"this machine listens on {written(own)}. Now run join on the other, and add it on the screen. Then type grant")
    elif role == "join":
      note("add this machine to your devices on the screen. When it says it is one, wait for grant on the first, then type start")
    elif role == "nodes":
      note("the two storage nodes serve the center's device. Leave them running, and type stop when the recovery is done")
    if role == "backup":
      finish_backup(installations[0])
    elif role == "recover":
      finish_recovery(installations[0])
    elif is_unattended:
      watch_edge(installations[0], peer)
    elif role in PAIRING:
      attend(role, peer, {"grant" if role == "first" else "start": lambda: do_joined_step(role, halves[0], installations, programs)})
    else:
      attend(role, peer, {})
    if role == "center":
      note(f"the ledger was posted to {installations[0].count('ledger: posted')} time(s)")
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
  return 0 if is_done and is_stopped else 1


def clean():
  for role in ROLES:
    remove_rules(role)
    for name, _ in INSTALLATIONS[role]:
      if (PACKAGE / "Run" / name).exists():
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
    if arguments.address is None or arguments.peer is None:
      parser.error("--address and --peer are needed")
    if arguments.nodes is not None and arguments.nodes[0].version != arguments.address[0].version:
      parser.error("--address and --nodes are both IPv4 or both IPv6")
    if arguments.address[1] > 65535 - 400:
      parser.error("the port number leaves no room for the other installations: take one below 65135")
    if arguments.address[0].version != arguments.peer[0].version:
      parser.error("--address and --peer are both IPv4 or both IPv6")
  if arguments.unattended and arguments.role != "edge":
    parser.error("--unattended is for the edge")
  try:
    if sys.platform != "win32":
      raise Failure("NeuronCore runs on Windows only")
    if not ctypes.WinDLL("shell32").IsUserAnAdmin():
      raise Failure("this changes the Windows firewall, which takes an administrator. Right-click PowerShell in the Start menu,\n"
                    "choose 'Run as administrator', go to this folder and run this again")
    if arguments.role == "clean":
      return clean()
    return run(arguments.role, arguments.address, arguments.peer, arguments.nodes, arguments.unattended)
  except Failure as failure:
    print(f"RunInstallation: {failure}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  sys.exit(main())
