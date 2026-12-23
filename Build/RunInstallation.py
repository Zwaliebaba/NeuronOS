#!/usr/bin/env python3
"""RunInstallation.py: one machine's half of the two-machine test (Design/Demonstrator.md, "On two machines").

It runs from the package that Build/PrepareInstallations.py makes, on each of the two machines, as an administrator. It
starts from a fresh copy of that machine's installation, opens the Windows firewall for the network gate alone and only
to the other machine, starts Launcher.exe, and takes what it opened back when it ends. The edge's half also cuts the
link, with two firewall rules that block its gate, and the link starts cut.

  python RunInstallation.py center --address <this machine> --peer <the edge's machine>
  python RunInstallation.py edge   --address <this machine> --peer <the center's machine>   then type restore
  python RunInstallation.py clean                                                            what a closed window left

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
ROLES = ("center", "edge")
PORT_DEFAULT = 4100
RULE_GROUP = "NeuronCore two-machine test"
# ALL RESTRICTED APPLICATION PACKAGES: every less privileged AppContainer, which every process of an installation is.
RESTRICTED_PACKAGES_SID = "*S-1-15-2-2"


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
  return subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", "$ErrorActionPreference='Stop'; " + command],
                        capture_output=True, text=True, errors="replace", check=False)


def quote(text):
  return "'" + str(text).replace("'", "''") + "'"


def rule_name(role, what):
  return f"{RULE_GROUP}: {role} {what}"


def add_rule(role, what, arguments):
  result = powershell(f"New-NetFirewallRule -DisplayName {quote(rule_name(role, what))} -Group {quote(RULE_GROUP)} "
                      f"-Protocol UDP -Program {quote(PROGRAMS / 'Gate.exe')} {arguments} | Out-Null")
  if result.returncode != 0:
    raise Failure(f"Windows did not add the firewall rule for {what}. A company's policy may forbid it. It says:\n{result.stderr.strip()}")


def remove_rules(role, whats=("in", "cut out", "cut in")):
  names = ",".join(quote(rule_name(role, what)) for what in whats)
  powershell(f"Get-NetFirewallRule -DisplayName {names} -ErrorAction SilentlyContinue | Remove-NetFirewallRule")


def open_gate(role, own, peer):
  """Lets the other machine's gate, and nothing else, send to this machine's gate. Outbound is allowed by default."""
  profile = "Any" if peer[0].is_loopback else "Private"
  add_rule(role, "in", f"-Direction Inbound -Action Allow -Profile {profile} -LocalAddress {own[0]} -LocalPort {own[1]} "
                       f"-RemoteAddress {peer[0]} -RemotePort {peer[1]}")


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


def grant_libraries():
  """A confined program loads the C runtime beside it only if it may read it (ADR-025). The port grants each program its
  own executable, and these libraries are nobody's secret."""
  for library in sorted(PROGRAMS.glob("*.dll")):
    result = subprocess.run(["icacls.exe", str(library), "/grant", f"{RESTRICTED_PACKAGES_SID}:(RX)"], capture_output=True, check=False)
    if result.returncode != 0:
      raise Failure(f"can't let the confined programs read {library}")


# ── The installation ──


class Half:
  """What RunDemonstrator's Installation and exemption take: a name, a folder and the launcher's arguments."""

  def __init__(self, role, own, peer):
    self.name = role
    self.folder = PACKAGE / "Run" / role
    self._own = own
    self._peer = peer

  def launcher_arguments(self):
    return ["--installation", str(self.folder), "--address", written(self._own), "--peer", written(self._peer)]


def fresh_copy(half):
  """Each run starts from what was prepared. Both machines must: one that remembers the last run doesn't fit a fresh one."""
  prepared = PACKAGE / "Installations" / half.name
  if not prepared.is_dir():
    raise Failure(f"{prepared} is not there. Run this from the package that PrepareInstallations.py made, whole")
  if half.folder.exists():
    try:
      shutil.rmtree(half.folder)
    except OSError as error:
      raise Failure(f"can't empty {half.folder}: {error}\nIf a Launcher.exe is still running, end it in Task Manager") from error
  shutil.copytree(prepared, half.folder)


def attend(role, peer):
  while True:
    try:
      word = input().strip().lower()
    except EOFError:
      return
    if word == "stop":
      return
    if role == "edge" and word in ("cut", "restore"):
      set_cut(peer, word == "cut")
      note(f"the link is {'cut' if word == 'cut' else 'whole'}")
    elif word:
      note("type cut, restore or stop" if role == "edge" else "type stop. The link is cut and restored on the edge's machine")


def watch_edge(edge, peer):
  if not edge.wait_for(demonstrator.OWED, demonstrator.STEP_SECONDS_MAX):
    raise Failure("the edge did not say that a write is owed")
  time.sleep(demonstrator.CUT_SECONDS_UNATTENDED)
  if edge.count(demonstrator.SYNCED) != 0:
    raise Failure("the edge synced over a cut link")
  set_cut(peer, False)
  note("the link is whole")
  if not edge.wait_for(demonstrator.CALLER_ENDED + " 0", demonstrator.STEP_SECONDS_MAX) or edge.count(demonstrator.SYNCED) != 1:
    raise Failure("the edge did not say that it is synced and owes nothing")


def run(role, own, peer, is_unattended):
  ctypes.WinDLL("kernel32").AllocConsole()  # fails if there is a console, which is what stopping an installation needs
  half = Half(role, own, peer)
  missing = [name for name in demonstrator.PROGRAMS if name != "Fixture.exe" and not (PROGRAMS / name).exists()]
  if missing:
    raise Failure(f"not in {PROGRAMS}: {', '.join(missing)}. Copy the whole package")
  remove_rules(role)  # what an earlier run left, if its window was closed
  check_network(own, peer)
  installation = None
  added = []
  status = 0
  try:
    fresh_copy(half)
    grant_libraries()
    if peer[0].is_loopback:
      added = demonstrator.exempt_gates((half,))
    open_gate(role, own, peer)
    if role == "edge":
      set_cut(peer, True)
    installation = demonstrator.start(half, PROGRAMS)
    if role == "center":
      note(f"the center listens on {written(own)} for {written(peer)}. Now start the edge. Type stop when the edge is done")
    else:
      note(f'the link is cut. When the edge says "{demonstrator.OWED}", type restore, within two minutes')
    if is_unattended:
      watch_edge(installation, peer)
    else:
      attend(role, peer)
    if role == "center":
      note(f"the ledger was posted to {installation.count('ledger: posted')} time(s)")
  except KeyboardInterrupt:
    pass
  finally:
    if installation is not None:
      status = installation.stop()
      note(f"the {role} " + ("had to be ended" if status is None else f"stopped with status {status}"))
    remove_rules(role)
    demonstrator.remove_exemptions(added)
  return 0 if status == 0 else 1


def clean():
  for role in ROLES:
    remove_rules(role)
    folder = PACKAGE / "Run" / role
    if folder.exists():
      sid = demonstrator.gate_sid(Half(role, None, None))
      if demonstrator.is_exempt(sid):
        demonstrator.remove_exemptions([sid])
  note("the firewall rules and loopback exemptions of this package are gone")
  return 0


def main():
  parser = argparse.ArgumentParser(description="One machine's half of the two-machine test.")
  parser.add_argument("role", choices=(*ROLES, "clean"))
  parser.add_argument("--address", type=read_endpoint, help="this machine's address on the network, with :port if not 4100")
  parser.add_argument("--peer", type=read_endpoint, help="the other machine's")
  parser.add_argument("--unattended", action="store_true", help="on the edge: restore the link without a keyboard and check each step")
  arguments = parser.parse_args()
  if arguments.role != "clean":
    if arguments.address is None or arguments.peer is None:
      parser.error("--address and --peer are needed")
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
    return run(arguments.role, arguments.address, arguments.peer, arguments.unattended)
  except Failure as failure:
    print(f"RunInstallation: {failure}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  sys.exit(main())
