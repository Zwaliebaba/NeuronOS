#!/usr/bin/env python3
"""Build/RunDemonstrator.py: the demonstrator's four steps between two installations on this machine, to watch and to
cut the link of (Design/Demonstrator.md; ADR-070).

It does what Tests/SystemTests/RealInstallationsTests.cpp does, with somebody at the keyboard: it writes the two
installations with Fixture.exe, exempts their two gates from Windows' loopback isolation, starts Launcher.exe twice, and
is itself the network between the two. Each installation is given one of this script's sockets as its peer, and what
arrives at one leaves from the other. Cutting the link is dropping what arrives. The link starts cut.

What it leaves behind is the folder of the two installations, %LOCALAPPDATA%\\NeuronCoreDemonstrator, which the next run
empties, and the profiles Windows keeps for their AppContainers. An exemption it added it takes out again.

  python Build\\RunDemonstrator.py                 the four steps; type cut, restore or stop
  python Build\\RunDemonstrator.py --unattended    the same without a keyboard, as CI runs it; fails if a step does not come
  python Build\\RunDemonstrator.py --commands      starts nothing, and prints the commands that do the same by hand
  python Build\\RunDemonstrator.py --link-only     the network alone, for installations that are started by hand

Exempting a gate takes an administrator. Without one, the script prints the two commands to run once, elevated.

Exit 0 when both installations stopped as asked; 1 when something did not start or did not come; 2 on a usage error.
Nothing beyond the Python standard library.
"""
import argparse
import ctypes
import os
import pathlib
import selectors
import shutil
import signal
import socket
import subprocess
import sys
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
PROGRAMS = ("Fixture.exe", "Launcher.exe", "ObjectStore.exe", "Gate.exe", "Broker.exe", "Placement.exe", "RuntimeService.exe",
            "Instance.exe")
COMPONENTS = ("Tally.component", "Ledger.component", "Caller.component")
LOOPBACK = "127.0.0.1"
FIRST_PORT_DEFAULT = 4100
START_SECONDS_MAX = 60
STEP_SECONDS_MAX = 120
STOP_SECONDS_MAX = 30
CUT_SECONDS_UNATTENDED = 5
DATAGRAM_BYTES_MAX = 65535
# The processors a program can be built for, or a PC can have (IMAGE_FILE_MACHINE_*), by the names MSBuild gives them.
MACHINE_NAMES = {0x8664: "x64", 0xAA64: "ARM64"}

RUNNING = "the installation is running"
OWED = "caller: the object is not yet synced, writes owed: 1"
SYNCED = "caller: the object is synced, writes owed: 0"
CALLER_ENDED = "program 1 ended with status"


class Failure(Exception):
  """What went wrong, in words for whoever runs this."""


class Side:
  """One installation: its folder, its own port number, and the one it takes for its peer's."""

  def __init__(self, name, folder, own_port, peer_port):
    self.name = name
    self.folder = folder
    self.own_port = own_port
    self.peer_port = peer_port

  def launcher_arguments(self):
    return ["--installation", str(self.folder), "--address", f"{LOOPBACK}:{self.own_port}", "--peer", f"{LOOPBACK}:{self.peer_port}"]


# ── The network between them ──


class Link:
  """Two sockets and a thread. What one installation sends to its socket leaves from the other's, so each sees every
  datagram come from the address it was told is its peer's. It starts cut."""

  def __init__(self, center, edge):
    self.is_cut = True
    self.dropped_count = 0
    self.passed_count = 0
    self._is_closing = False
    self._selector = selectors.DefaultSelector()
    self._sockets = []
    try:
      ends = [(self._open(side.peer_port), (LOOPBACK, side.own_port)) for side in (center, edge)]
    except OSError as error:
      self._close_sockets()
      raise Failure(f"another program uses a port number the link needs: try --first-port 5100. The system says: {error}") from error
    for index, (own, _) in enumerate(ends):
      self._selector.register(own, selectors.EVENT_READ, ends[1 - index])
    self._thread = threading.Thread(target=self._run, daemon=True)
    self._thread.start()

  def _open(self, port):
    opened = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    self._sockets.append(opened)
    opened.bind((LOOPBACK, port))
    return opened

  def _close_sockets(self):
    for opened in self._sockets:
      opened.close()

  def _run(self):
    while not self._is_closing:
      for key, _ in self._selector.select(0.05):
        other, installation = key.data
        try:
          datagram = key.fileobj.recv(DATAGRAM_BYTES_MAX)
          if self.is_cut:
            self.dropped_count += 1
          else:
            other.sendto(datagram, installation)
            self.passed_count += 1
        except OSError:
          pass  # an earlier datagram found nobody at that address, which is what a network does too

  def close(self):
    self._is_closing = True
    self._thread.join()
    self._selector.close()
    self._close_sockets()


# ── The loopback exemption ──


def gate_sid(side):
  """The SID of the AppContainer the port gives this installation's gate (ADR-025), whose profile is made here, as the
  port makes it, so that there is something to exempt."""
  tag = 0xCBF29CE484222325
  for byte in str(side.folder).encode("utf-8"):
    tag = ((tag ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
  name = f"NeuronCore.{tag:016x}.Gate"
  userenv = ctypes.WinDLL("userenv")
  advapi32 = ctypes.WinDLL("advapi32")
  kernel32 = ctypes.WinDLL("kernel32")
  advapi32.FreeSid.argtypes = [ctypes.c_void_p]
  advapi32.ConvertSidToStringSidW.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_void_p)]
  kernel32.LocalFree.argtypes = [ctypes.c_void_p]
  create = userenv.CreateAppContainerProfile
  create.argtypes = [ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_wchar_p, ctypes.c_void_p, ctypes.c_uint32,
                     ctypes.POINTER(ctypes.c_void_p)]
  derive = userenv.DeriveAppContainerSidFromAppContainerName
  derive.argtypes = [ctypes.c_wchar_p, ctypes.POINTER(ctypes.c_void_p)]

  sid = ctypes.c_void_p()
  if create(name, name, "NeuronCore", None, 0, ctypes.byref(sid)) != 0 and derive(name, ctypes.byref(sid)) != 0:
    raise Failure(f"Windows gives no AppContainer for {name}")
  text = ctypes.c_void_p()
  if not advapi32.ConvertSidToStringSidW(sid, ctypes.byref(text)):
    raise Failure(f"Windows gives no SID for {name}")
  value = ctypes.wstring_at(text)
  kernel32.LocalFree(text)
  advapi32.FreeSid(sid)
  return value


def exemption_command(option, sid):
  return ["CheckNetIsolation.exe", "LoopbackExempt", option, f"-p={sid}"]


def is_exempt(sid):
  listed = subprocess.run(["CheckNetIsolation.exe", "LoopbackExempt", "-s"], capture_output=True, check=False)
  return sid.lower().encode("ascii") in listed.stdout.replace(b"\0", b"").lower()


def exempt_gates(sides):
  """Lets the two gates send to this machine, and returns the SIDs it added."""
  missing = [sid for sid in map(gate_sid, sides) if not is_exempt(sid)]
  if missing and not ctypes.WinDLL("shell32").IsUserAnAdmin():
    commands = "\n".join("  " + " ".join(exemption_command("-a", sid)) for sid in missing)
    raise Failure("this needs an administrator once. Windows does not let a confined program send to its own machine, and only an\n"
                  "administrator can allow it. Right-click PowerShell in the Start menu, choose 'Run as administrator', go to this\n"
                  "folder and run this script again. Or run only these two lines there, and then this script here as you did now:\n"
                  f"{commands}")
  added = []
  for sid in missing:
    subprocess.run(exemption_command("-a", sid), capture_output=True, check=False)
    if not is_exempt(sid):
      remove_exemptions(added)
      raise Failure(f"Windows did not allow a gate to use the loopback interface ({sid}). A company's policy may forbid it")
    added.append(sid)
  return added


def remove_exemptions(sids):
  for sid in sids:
    subprocess.run(exemption_command("-d", sid), capture_output=True, check=False)
    if is_exempt(sid):
      print("An exemption is still there. To remove it: " + " ".join(exemption_command("-d", sid)))


# ── The programs ──


class Installation:
  """A launcher, in a process group of its own so that it alone can be asked to stop, and the lines it and everything it
  started write."""

  def __init__(self, side, programs):
    self.name = side.name
    self._lines = []
    self._changed = threading.Condition()
    self._process = subprocess.Popen([str(programs / "Launcher.exe"), *side.launcher_arguments()], stdin=subprocess.DEVNULL,
                                     stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                     creationflags=subprocess.CREATE_NEW_PROCESS_GROUP)
    self._reader = threading.Thread(target=self._read, daemon=True)
    self._reader.start()

  def _read(self):
    for raw in self._process.stdout:
      line = raw.decode("utf-8", "replace").rstrip("\r\n")
      print(f"{self.name:6} | {line}", flush=True)
      with self._changed:
        self._lines.append(line)
        self._changed.notify_all()
    with self._changed:
      self._lines.append(None)  # nothing more comes
      self._changed.notify_all()

  def wait_for(self, part, seconds):
    """Waits for a line with this in it. False when it does not come, or the installation has ended."""
    def has_come():
      return any(line is None or part in line for line in self._lines)
    with self._changed:
      self._changed.wait_for(has_come, seconds)
      return any(line is not None and part in line for line in self._lines)

  def count(self, part):
    with self._changed:
      return sum(line is not None and part in line for line in self._lines)

  def numbers(self, pattern):
    """The number that `pattern` finds in each line that has one."""
    with self._changed:
      return [int(found.group(1)) for found in map(pattern.search, filter(None, self._lines)) if found]

  def stop(self):
    """Asks it to stop, as Ctrl+Break in its console does, and returns the status it ends with, or None if it had to be ended."""
    if self._process.poll() is None:
      self._process.send_signal(signal.CTRL_BREAK_EVENT)
    try:
      status = self._process.wait(STOP_SECONDS_MAX)
    except subprocess.TimeoutExpired:
      self._process.kill()  # which ends every process it started (ADR-025)
      self._process.wait()
      status = None
    self._reader.join(STOP_SECONDS_MAX)
    return status


def fixture_arguments(center, edge, components):
  return ["--seed", "1", "--center", str(center.folder), "--edge", str(edge.folder), "--merge", str(components / "Tally.component"),
          "--central", str(components / "Ledger.component"), "--caller", str(components / "Caller.component")]


def write_installations(center, edge, programs, components):
  for side in (center, edge):
    if side.folder.exists():
      try:
        shutil.rmtree(side.folder)
      except OSError as error:
        raise Failure(f"can't empty {side.folder}: {error}\n"
                      "If a Launcher.exe is still running, end it in Task Manager and try again") from error
    side.folder.mkdir(parents=True)
  if subprocess.run([str(programs / "Fixture.exe"), *fixture_arguments(center, edge, components)], check=False).returncode != 0:
    raise Failure("the two installations could not be written. The line above that begins with Fixture says why")


def start(side, programs):
  installation = Installation(side, programs)
  if not installation.wait_for(RUNNING, START_SECONDS_MAX):
    installation.stop()
    raise Failure(f"the {side.name} did not start. The lines above that begin with \"{side.name}\" say why.\n"
                  "If the network gate can't take its address, another program uses that port number: try --first-port 5100")
  return installation


# ── The four steps ──


def program_machine(program):
  """The processor a program or a library is built for, from its header."""
  data = program.read_bytes()
  header = int.from_bytes(data[0x3C:0x40], "little")
  return int.from_bytes(data[header + 4:header + 6], "little")


def native_machine():
  """This PC's own processor, also when Python itself runs under emulation."""
  kernel = ctypes.WinDLL("kernel32", use_last_error=True)
  kernel.GetCurrentProcess.restype = ctypes.c_void_p
  kernel.IsWow64Process2.argtypes = (ctypes.c_void_p, ctypes.POINTER(ctypes.c_ushort), ctypes.POINTER(ctypes.c_ushort))
  process_machine, machine = ctypes.c_ushort(), ctypes.c_ushort()
  if not kernel.IsWow64Process2(kernel.GetCurrentProcess(), ctypes.byref(process_machine), ctypes.byref(machine)):
    raise Failure(f"can't tell this PC's processor: Windows error {ctypes.get_last_error()}")
  return machine.value


def native_platform():
  name = MACHINE_NAMES.get(native_machine())
  if name is None:
    raise Failure("NeuronCore is built for x64 and ARM64 only")
  return name


def build_folders(platform, configuration):
  """Where the solution leaves the programs for a platform, and the apps' components, which it builds for x64 alone
  (ADR-027): their bytes are the same for both."""
  return ROOT / platform / configuration, ROOT / "x64" / configuration


def note(text):
  print(f"       > {text}", flush=True)


def attend(link):
  """Takes cut, restore and stop from the keyboard."""
  while True:
    try:
      word = input().strip().lower()
    except EOFError:
      return
    if word == "stop":
      return
    if word in ("cut", "restore"):
      link.is_cut = word == "cut"
      note(f"the link is {'cut' if link.is_cut else 'whole'}. Dropped so far: {link.dropped_count}, passed on: {link.passed_count}")
    elif word:
      note("type cut, restore or stop")


def watch_unattended(link, center, edge):
  if not edge.wait_for(OWED, STEP_SECONDS_MAX):
    raise Failure("the edge did not say that a write is owed")
  time.sleep(CUT_SECONDS_UNATTENDED)
  if center.count("ledger: ") != 0:
    raise Failure("the ledger was posted to over a cut link")
  if link.dropped_count == 0:
    raise Failure("no gate sent anything, so it is not this link that is cut")
  link.is_cut = False
  note("the link is whole")
  if not edge.wait_for(CALLER_ENDED + " 0", STEP_SECONDS_MAX) or edge.count(SYNCED) != 1:
    raise Failure("the edge did not say that it is synced and owes nothing")
  if center.count("ledger: ") != 1 or center.count("ledger: posted 1, total 1") != 1:
    raise Failure("the ledger was not posted to exactly once")


def run_demonstrator(center, edge, programs, components, is_unattended):
  ctypes.WinDLL("kernel32").AllocConsole()  # fails if there is a console, which is what stopping an installation needs
  added = exempt_gates((center, edge))
  link = None
  installations = []
  is_stopped = True
  try:
    write_installations(center, edge, programs, components)
    link = Link(center, edge)
    # The edge once the center runs: two launchers that start at one moment write the same access lists (ADR-070).
    installations.append(start(center, programs))
    installations.append(start(edge, programs))
    note("the link is cut")
    if is_unattended:
      watch_unattended(link, *installations)
    else:
      note(f'when the edge says "{OWED}", type restore. The caller watches for two minutes and then gives up.')
      attend(link)
  except KeyboardInterrupt:
    pass
  finally:
    for installation in reversed(installations):
      status = installation.stop()
      note(f"the {installation.name} " + ("had to be ended" if status is None else f"stopped with status {status}"))
      is_stopped = is_stopped and status == 0
    if link is not None:
      link.close()
    remove_exemptions(added)
  return 0 if is_stopped else 1


def run_link(center, edge):
  link = Link(center, edge)
  note(f"the center is at {center.own_port} with {center.peer_port} for its peer, the edge at {edge.own_port} with {edge.peer_port}")
  note("the link is cut. Type restore, cut or stop")
  try:
    attend(link)
  except KeyboardInterrupt:
    pass
  finally:
    link.close()
  return 0


# ── The same by hand ──


def quoted(program, arguments):
  """A command for PowerShell. Every argument that is a path is quoted."""
  return " ".join([f'& "{program}"', *(f'"{argument}"' if "\\" in argument else argument for argument in arguments)])


def print_commands(center, edge, programs, components, first_port):
  sids = [gate_sid(side) for side in (center, edge)]
  print("# 1. Elevated, once: let the two gates send over loopback.")
  for sid in sids:
    print(" ".join(exemption_command("-a", sid)))
  print("\n# 2. Two empty folders, and the starting state in them.")
  for side in (center, edge):
    print(f'Remove-Item -Recurse -Force -ErrorAction SilentlyContinue "{side.folder}"')
    print(f'New-Item -ItemType Directory -Force "{side.folder}" | Out-Null')
  print(quoted(programs / "Fixture.exe", fixture_arguments(center, edge, components)))
  print("\n# 3. In a second window: the network between them. It starts cut.")
  print(f'python "{ROOT / "Build" / "RunDemonstrator.py"}" --link-only --first-port {first_port}')
  print("\n# 4. In a third window: the center. Wait until it says that the installation is running.")
  print(quoted(programs / "Launcher.exe", center.launcher_arguments()) + " | Out-Host")
  print("\n# 5. In a fourth window: the edge.")
  print(quoted(programs / "Launcher.exe", edge.launcher_arguments()) + " | Out-Host")
  print("\n# 6. Type restore in the second window. To stop, press Ctrl+C in the edge's window, the center's and the link's.")
  print("\n# 7. Elevated: take the exemptions back, and remove the folder.")
  for sid in sids:
    print(" ".join(exemption_command("-d", sid)))
  print(f'Remove-Item -Recurse -Force "{center.folder.parent}"')
  return 0


def main():
  parser = argparse.ArgumentParser(description="The demonstrator's four steps between two installations on this machine.")
  parser.add_argument("--configuration", choices=("Debug", "Release"), default="Debug", help="which build to run")
  parser.add_argument("--first-port", type=int, default=FIRST_PORT_DEFAULT, help="the first of four UDP port numbers in a row")
  mode = parser.add_mutually_exclusive_group()
  mode.add_argument("--unattended", action="store_true", help="cut and restore without a keyboard, and check each step")
  mode.add_argument("--commands", action="store_true", help="print the commands that do the same by hand")
  mode.add_argument("--link-only", action="store_true", help="only the network between installations started by hand")
  arguments = parser.parse_args()
  if not 1 <= arguments.first_port <= 65532:
    parser.error("--first-port is from 1 to 65532")

  base = pathlib.Path(os.environ.get("LOCALAPPDATA", ".")) / "NeuronCoreDemonstrator"
  port = arguments.first_port
  center = Side("center", base / "Center", port, port + 1)
  edge = Side("edge", base / "Edge", port + 2, port + 3)
  try:
    if arguments.link_only:
      return run_link(center, edge)
    if sys.platform != "win32":
      raise Failure("NeuronCore runs on Windows only")
    platform = native_platform()
    programs, components = build_folders(platform, arguments.configuration)
    missing = [name for name in PROGRAMS if not (programs / name).exists()]
    missing += [name for name in COMPONENTS if not (components / name).exists()]
    if missing:
      apps = "" if platform == "x64" else (
          "\nThe apps are built for x64 alone. Build them too:\n"
          f"  msbuild NeuronCore.slnx \"/t:Apps\\Caller;Apps\\Ledger;Apps\\Tally\" /p:Configuration={arguments.configuration} /p:Platform=x64")
      raise Failure(f"these are not built yet in {programs} and {components}: {', '.join(missing)}.\n"
                    "Open 'Developer PowerShell for VS 2026' from the Start menu, go to this folder and build the whole solution:\n"
                    f"  cd \"{ROOT}\"\n"
                    f"  msbuild NeuronCore.slnx /p:Configuration={arguments.configuration} /p:Platform={platform} /m /v:minimal /nologo\n"
                    "If msbuild is not found there, or says that toolset v145 is missing, open the Visual Studio Installer and add\n"
                    f"'Desktop development with C++'.{apps}")
    if arguments.commands:
      return print_commands(center, edge, programs, components, port)
    return run_demonstrator(center, edge, programs, components, arguments.unattended)
  except Failure as failure:
    print(f"RunDemonstrator: {failure}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  sys.exit(main())
