#!/usr/bin/env python3
"""Build/PrepareInstallations.py: makes the package of the two-machine test (Design/Demonstrator.md, "On two machines").

It runs on a machine that has built the solution. The package holds the programs, the C runtime they load, the
installations as Fixture.exe writes them, the tool itself and the test program that asks the recovery questions, and the
script that runs a machine's part. Each machine makes its own from the same commit, or it is copied whole to the other
machine, which then needs Python and nothing else.

  python Build\\PrepareInstallations.py               makes TwoMachines\\ and TwoMachines.zip in the repository's folder
  python Build\\PrepareInstallations.py --rehearse    the same, then every part of the test on this machine without a
                                                      keyboard, from two copies of the zip; takes an administrator
  python Build\\PrepareInstallations.py --arm64       also TwoMachines-arm64.zip, the same installations with ARM64
                                                      programs, for an ARM64 machine. It needs them built:
                                                      msbuild NeuronCore.slnx "/t:Launcher;ObjectStore;Gate;Broker;Placement;RuntimeService;Instance;Tools\\Fixture;Tools\\StandIn;Tools\\SigningRuntime;Screen" /p:Configuration=Debug /p:Platform=ARM64

EVERY KEY IN THE PACKAGE IS PUBLIC, and a Debug build may be copied only to machines of your own, to test it.

Exit 0 when done; 1 when something is missing or did not come; 2 on a usage error. Nothing beyond the Python standard library.
"""
import argparse
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zipfile

sys.dont_write_bytecode = True
import RunDemonstrator as demonstrator
import RunInstallation as installation
from RunDemonstrator import Failure, note

ROOT = demonstrator.ROOT
PACKAGE_NAME = "TwoMachines"
MARKER = "PACKAGE.txt"
# Only an installation that somebody sits at starts these (ADR-122, ADR-146).
SCREEN_PROGRAMS = ("Screen.exe", "SecurityKey.exe")
SCRIPTS = ("Build/RunInstallation.py", "Build/RunDemonstrator.py", "Design/Demonstrator.md")
# The C runtime's libraries: what a machine without Visual Studio does not have. The rest a program imports is Windows'.
RUNTIME_PREFIXES = ("vcruntime", "msvcp", "concrt", "ucrtbased")


def imports(path):
  """The names of the libraries a 64-bit executable or library imports, from its import table."""
  data = path.read_bytes()
  header = struct.unpack_from("<I", data, 0x3C)[0]
  section_count, optional_bytes = struct.unpack_from("<H12xH", data, header + 6)
  optional = header + 24
  if data[header:header + 4] != b"PE\0\0" or struct.unpack_from("<H", data, optional)[0] != 0x20B:
    raise Failure(f"{path} is not a 64-bit program")
  sections = [struct.unpack_from("<IIII", data, optional + optional_bytes + 40 * index + 8) for index in range(section_count)]

  def offset(address):
    for size, start, raw_size, raw in sections:
      if start <= address < start + max(size, raw_size):
        return address - start + raw
    raise Failure(f"{path} has an import table that points nowhere")

  table = struct.unpack_from("<I", data, optional + 112 + 8)[0]  # the second data directory
  names = []
  entry = offset(table) if table else None
  while entry is not None:
    name = struct.unpack_from("<I", data, entry + 12)[0]
    if name == 0:
      break
    start = offset(name)
    names.append(data[start:data.index(b"\0", start)].decode("ascii"))
    entry += 20
  return names


def runtime_libraries(programs, folders):
  """Every C runtime library that the programs need, and that those need, as paths in the first folder that has each."""
  found = {}
  left = list(programs)
  while left:
    for name in imports(left.pop()):
      lower = name.lower()
      if lower in found or not lower.startswith(RUNTIME_PREFIXES) or lower == "msvcp_win.dll":
        continue
      library = next((folder / name for folder in folders if (folder / name).exists()), None)
      if library is None:
        raise Failure(f"{name} is needed and is not in {', '.join(map(str, folders))}")
      found[lower] = library
      left.append(library)
  return sorted(found.values())


def arm64_runtime_folders():
  """Where Visual Studio and the Windows SDK keep the ARM64 debug C runtime on a PC that is not ARM64, whose own system
  folder holds its own processor's."""
  program_files = pathlib.Path(os.environ.get("ProgramFiles", r"C:\Program Files"))
  program_files_x86 = pathlib.Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
  redist = os.environ.get("VCToolsRedistDir")
  if redist:
    compiler = sorted(pathlib.Path(redist).glob("debug_nonredist/arm64/Microsoft.VC*.DebugCRT"))
  else:
    compiler = sorted(program_files.glob("Microsoft Visual Studio/*/*/VC/Redist/MSVC/*/debug_nonredist/arm64/Microsoft.VC*.DebugCRT"))
  kit = sorted(program_files_x86.glob("Windows Kits/10/bin/*/arm64/ucrt"))
  if not compiler or not kit:
    raise Failure("the ARM64 debug C runtime is not on this PC. In the Visual Studio Installer, add the MSVC ARM64 build "
                  "tools, and run this from Developer PowerShell")
  return [compiler[-1], kit[-1]]


def need(folder, names):
  missing = [name for name in names if not (folder / name).exists()]
  if missing:
    raise Failure(f"these are not built yet in {folder}: {', '.join(missing)}. Build the whole solution (Design/Demonstrator.md)")


def pack_programs(output, built, components, runtime_folders):
  """The three folders of programs in a package, for the processor `built` holds programs for."""
  libraries = set()
  machine = demonstrator.program_machine(built / "Launcher.exe")

  def pack(folder, names):
    """Copies programs into a folder of the package, with the C runtime they load."""
    if folder.exists():
      shutil.rmtree(folder)
    folder.mkdir()
    for name, source in names.items():
      shutil.copy2(source, folder / name)
    needed = runtime_libraries([folder / name for name in names if name.endswith(".exe")], runtime_folders)
    for library in needed:
      if demonstrator.program_machine(library) != machine:
        raise Failure(f"{library} is not built for the processor the programs are built for")
      shutil.copyfile(library, folder / library.name)  # the bytes alone, not who may reach the original
    libraries.update(library.name for library in needed)

  services = {name: built / name for name in demonstrator.PROGRAMS if name != "Fixture.exe"}
  services |= {name: built / name for name in SCREEN_PROGRAMS}
  pack(output / installation.PROGRAMS.name, services)
  pack(output / installation.STAND_IN_PROGRAMS.name, services | {"RuntimeService.exe": built / "StandIn.exe"})
  pack(output / installation.SIGNING_PROGRAMS.name, services | {"RuntimeService.exe": built / "SigningRuntime.exe"})
  pack(output / installation.TOOL.name,
       {"Fixture.exe": built / "Fixture.exe"} | {name: components / name for name in demonstrator.COMPONENTS})
  note(f"the programs load {len(libraries)} libraries from the package: {', '.join(sorted(libraries)) or 'none'}")


def source_commit():
  """The commit that the source folder is at, with a + where a file git knows was changed since."""
  def git(*arguments):
    try:
      return subprocess.run(["git", "-C", str(ROOT), *arguments], capture_output=True, text=True, check=False)
    except OSError:
      return None  # no git on the path
  head, status = git("rev-parse", "HEAD"), git("status", "--porcelain", "--untracked-files=no")
  if head is None or head.returncode != 0:
    return "unknown"
  return head.stdout.strip() + ("+" if status is None or status.returncode != 0 or status.stdout.strip() else "")


def prepare(configuration, output, is_arm64_too):
  platform = demonstrator.native_platform()
  built, components = demonstrator.build_folders(platform, configuration)
  programs_needed = demonstrator.PROGRAMS + ("StandIn.exe", "SigningRuntime.exe") + SCREEN_PROGRAMS
  need(built, programs_needed)
  need(components, demonstrator.COMPONENTS)
  arm64_built = demonstrator.build_folders("ARM64", configuration)[0]
  if is_arm64_too:
    if platform != "x64" or configuration != "Debug":
      raise Failure("--arm64 makes a Debug package on an x64 PC. An ARM64 PC that built the solution makes its own without it")
    need(arm64_built, programs_needed)
    arm64_folders = arm64_runtime_folders()
  if output.exists():
    if not (output / MARKER).exists():
      raise Failure(f"{output} is there and is not a package of mine, so I leave it")
    shutil.rmtree(output)
  output.mkdir(parents=True)
  (output / MARKER).write_text(f"NeuronCore two-machine test, {configuration} build. Every key in it is public.\n"
                               "See Demonstrator.md, \"On two machines\".\n", encoding="utf-8")

  system = pathlib.Path(os.environ["SystemRoot"]) / "System32"
  pack_programs(output, built, components, [system])

  folders = {role: output / "Installations" / role for role in ("center", "edge", "backup-node", "checkpoint-node", "newcomer")}
  for folder in folders.values():
    folder.mkdir(parents=True)
    (folder / "empty.txt").write_text("A zip keeps no empty folder.\n", encoding="ascii")
  center, edge = (demonstrator.Side(role, folders[role], 0, 0) for role in ("center", "edge"))
  fixture = [str(built / "Fixture.exe"), *demonstrator.fixture_arguments(center, edge, components), "--both-ways"]
  if subprocess.run(fixture, check=False).returncode != 0:
    raise Failure("the two installations could not be written. The line above that begins with Fixture says why")
  commit = source_commit()
  (output / "Commit.txt").write_text(f"{commit}\n", encoding="ascii")
  for script in SCRIPTS:
    shutil.copy2(ROOT / script, output / pathlib.Path(script).name)

  archive = pathlib.Path(shutil.make_archive(str(output), "zip", output.parent, output.name))
  note(f"the package is {output}, and {archive} to carry to the other machine")
  built_at = [(built / name).stat().st_mtime for name in programs_needed]
  oldest, newest = (time.strftime("%Y-%m-%d %H:%M", time.localtime(at)) for at in (min(built_at), max(built_at)))
  note(f"it is commit {commit}" + (", WITH CHANGES that are not committed" if commit.endswith("+") else ""))
  note(f"its programs were built between {oldest} and {newest}. If that is before you got this commit, build again")
  if is_arm64_too:
    with tempfile.TemporaryDirectory(prefix="NeuronCoreArm64") as temporary:
      copy = pathlib.Path(temporary) / PACKAGE_NAME
      shutil.copytree(output, copy)  # the same installations, made at the same time, with the same components
      pack_programs(copy, arm64_built, components, arm64_folders)
      (copy / MARKER).write_text(f"NeuronCore two-machine test, {configuration} build for ARM64. Every key in it is public.\n"
                                 "See Demonstrator.md, \"On two machines\".\n", encoding="utf-8")
      other = shutil.make_archive(f"{output}-arm64", "zip", temporary, PACKAGE_NAME)
    note(f"{other} is the same test for an ARM64 machine. Unpack it there; it holds a folder called {PACKAGE_NAME}")
  return archive


# ── The rehearsal ──

# A part sets firewall rules before it starts anything and removes them after, each through a PowerShell of its own. On
# some PCs each takes half a minute, so every wait for a part allows this much on top of what its programs may take.
FIREWALL_SECONDS_MAX = 300
WORD_SECONDS_MAX = 300  # a word stops and starts an installation up to a few times
REFUSED_SECONDS = 20  # long enough for a write to arrive, where it is taken
SCREEN_SECONDS = 20  # long enough for a window that can't be made to have ended its process


class Child:
  """One part, run as a person on that machine would run it, and the lines it writes."""

  def __init__(self, folder, arguments, script="RunInstallation.py"):
    self.lines = []
    self.changed = threading.Condition()
    self.process = subprocess.Popen([sys.executable, "-u", str(folder / script), *arguments], cwd=folder,
                                    stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    self.reader = threading.Thread(target=self._read, daemon=True)
    self.reader.start()

  def _read(self):
    for raw in self.process.stdout:
      line = raw.decode("utf-8", "replace").rstrip("\r\n")
      print(line, flush=True)
      with self.changed:
        self.lines.append(line)
        self.changed.notify_all()
    with self.changed:
      self.lines.append(None)
      self.changed.notify_all()

  def wait_for(self, part, seconds, count=1):
    """Waits for this many lines with this in them. False when they do not come, or the part has ended."""
    with self.changed:
      self.changed.wait_for(lambda: self._found(part) >= count or None in self.lines, seconds)
      return self._found(part) >= count

  def _found(self, part):
    return sum(line is not None and part in line for line in self.lines)

  def count(self, part):
    with self.changed:
      return self._found(part)

  def say(self, word):
    self.process.stdin.write(f"{word}\n".encode("ascii"))
    self.process.stdin.flush()

  def finish(self, word=None, seconds=demonstrator.STEP_SECONDS_MAX + FIREWALL_SECONDS_MAX):
    if word is not None and self.process.poll() is None:
      try:
        self.say(word)
      except OSError:
        pass  # it ended by itself in between, and its status says how
    try:
      status = self.process.wait(seconds)
    except subprocess.TimeoutExpired:
      self.process.kill()
      status = self.process.wait()
    self.reader.join(demonstrator.STOP_SECONDS_MAX)
    return status


def rehearse_words(center, edge):
  """What a person types once both machines write: what the center's ledger counts says what of the edge's work it took."""
  def need_line(child, part, count=1):
    if not child.wait_for(part, WORD_SECONDS_MAX, count):
      raise Failure(f"this line did not come {count} time(s): {part}")

  # The part's own note on "write" has the words of CALLER_ENDED in it, so the program is named here.
  caller_ended = f"program 1 {installation.CALLER_ENDED}"

  def write(is_taken, total):
    owed, ended = edge.count("the post is owed"), edge.count(caller_ended)
    edge.say("write")
    if is_taken:
      need_line(center, f"ledger: posted 1, total {total}")
      need_line(edge, caller_ended, ended + 1)
      return
    need_line(edge, "the post is owed", owed + 1)
    time.sleep(REFUSED_SECONDS)
    if center.count(f"ledger: posted 1, total {total}") != 0:
      raise Failure("the center took what a device wrote that it may not listen to")

  write(True, 3)
  center.say("suspend")
  need_line(center, "suspended: this machine takes nothing")
  write(False, 4)
  center.say("lift")
  need_line(center, "lifted, signed by the root key")
  need_line(edge, "starts again under a new working key")
  need_line(center, "ledger: posted 1, total 4")  # what the edge owed
  write(True, 5)
  center.say("remove")
  need_line(center, "removed, signed by the root key")
  write(False, 6)
  for child in (center, edge):
    child.say("restart")
    need_line(child, "started again")
  time.sleep(REFUSED_SECONDS)
  if center.count("ledger: posted 1, total 6") != 0:
    raise Failure("the center took what a removed device wrote, after both started again")


def rehearse(archive):
  """Two copies of the zip stand for two machines, and RunDemonstrator's relay for the network between them: Windows'
  firewall does not filter loopback, so here the relay is the cut."""
  with tempfile.TemporaryDirectory(prefix="NeuronCoreRehearsal") as temporary:
    folders = []
    for machine in ("first", "second"):
      folder = pathlib.Path(temporary) / machine
      with zipfile.ZipFile(archive) as packed:
        packed.extractall(folder)
      folders.append(folder / PACKAGE_NAME)
    port = demonstrator.FIRST_PORT_DEFAULT
    center_side = demonstrator.Side("center", folders[0], port, port + 1)
    edge_side = demonstrator.Side("edge", folders[1], port + 2, port + 3)
    link = demonstrator.Link(center_side, edge_side)
    children = []
    try:
      def start(side, more):
        arguments = [side.name, "--address", f"127.0.0.1:{side.own_port}", "--peer", f"127.0.0.1:{side.peer_port}", *more]
        children.append(Child(side.folder, arguments))
        return children[-1]

      # Two machines that joined nothing yet: each starts with its screen, the second as nobody's machine. Nothing can
      # be typed into a window from here, so the joining itself is not rehearsed.
      pairing = []
      for folder, role, own, peer, said in ((folders[0], "first", center_side.own_port, edge_side.own_port, "Then type grant"),
                                            (folders[1], "join", edge_side.own_port, center_side.own_port, "no device of anyone's yet")):
        children.append(Child(folder, [role, "--address", f"127.0.0.1:{own}", "--peer", f"127.0.0.1:{peer}"]))
        pairing.append(children[-1])
        if not pairing[-1].wait_for(said, demonstrator.START_SECONDS_MAX + FIREWALL_SECONDS_MAX):
          raise Failure(f"the part {role} did not come to \"{said}\"")
      time.sleep(SCREEN_SECONDS)
      for child in pairing:
        if any(line is not None and "Launcher: the " in line and "ended with status" in line for line in child.lines):
          raise Failure("a service did not stay up with its screen on")
        if child.finish("stop") != 0:
          raise Failure("a part with a screen did not stop as asked")

      center = start(center_side, [])
      if not center.wait_for("Now start the edge", demonstrator.START_SECONDS_MAX + FIREWALL_SECONDS_MAX):
        raise Failure("the center did not start")
      edge = start(edge_side, ["--unattended"])
      if not edge.wait_for("the link is whole", demonstrator.START_SECONDS_MAX + demonstrator.STEP_SECONDS_MAX + FIREWALL_SECONDS_MAX):
        raise Failure("the edge did not come to restoring the link")
      # The center's own caller posts at once. The edge's post is the second, and only the whole link lets it through.
      if link.dropped_count == 0 or any(line is not None and "ledger: posted 1, total 2" in line for line in center.lines):
        raise Failure("the link was not what kept the two apart")
      link.is_cut = False
      if not edge.wait_for("both machines' writes arrived", demonstrator.STEP_SECONDS_MAX + FIREWALL_SECONDS_MAX):
        raise Failure("the edge's part failed")
      rehearse_words(center, edge)
      if edge.finish("stop") != 0:
        raise Failure("the edge's part failed")
      if center.finish("stop") != 0:
        raise Failure("the center's part failed")
      if center.count("the ledger says 5") != 1:
        raise Failure("the ledger was not posted to once for each write that counts")

      # Backup and recovery. The first machine's gates go straight to the second's: nothing is cut here.
      first = f"127.0.0.1:{center_side.own_port}"
      second = f"127.0.0.1:{edge_side.own_port}"

      def part(folder, role, address, peer):
        children.append(Child(folder, [role, "--address", address, "--peer", peer]))
        return children[-1]

      nodes = part(folders[1], "nodes", second, first)
      if not nodes.wait_for("serve the first machine's device", 2 * demonstrator.START_SECONDS_MAX + FIREWALL_SECONDS_MAX):
        raise Failure("the two storage nodes did not start")
      if not nodes.wait_for("serves the device now", demonstrator.STEP_SECONDS_MAX, 2):
        raise Failure("the two nodes were not both told whom to serve")
      if part(folders[0], "backup", first, second).finish(seconds=installation.BACKUP_SECONDS_MAX + FIREWALL_SECONDS_MAX) != 0:
        raise Failure("the backup failed")
      if part(folders[0], "recover", first, second).finish(seconds=installation.RECOVERY_SECONDS_MAX + FIREWALL_SECONDS_MAX) != 0:
        raise Failure("the recovery failed")
      if nodes.finish("stop") != 0:
        raise Failure("the nodes' part failed")
    finally:
      for child in children:
        if child.process.poll() is None:
          child.finish("stop")
      link.close()
  note("the rehearsal passed")


def main():
  parser = argparse.ArgumentParser(description="Makes the package of the two-machine test.")
  parser.add_argument("--configuration", choices=("Debug", "Release"), default="Debug", help="which build to pack")
  parser.add_argument("--output", type=pathlib.Path, default=ROOT / PACKAGE_NAME, help="the folder to make")
  parser.add_argument("--rehearse", action="store_true", help="then run both halves on this machine from the zip")
  parser.add_argument("--arm64", action="store_true", help="also make the package for an ARM64 machine, on an x64 one")
  arguments = parser.parse_args()
  if arguments.output.resolve().name != PACKAGE_NAME:
    parser.error(f"--output names a folder called {PACKAGE_NAME}")
  try:
    if sys.platform != "win32":
      raise Failure("NeuronCore runs on Windows only")
    archive = prepare(arguments.configuration, arguments.output.resolve(), arguments.arm64)
    if arguments.rehearse:
      rehearse(archive)
    return 0
  except Failure as failure:
    print(f"PrepareInstallations: {failure}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  sys.exit(main())
