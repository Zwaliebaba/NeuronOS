#!/usr/bin/env python3
"""Build/PrepareInstallations.py: makes the package of the two-machine test (Design/Demonstrator.md, "On two machines").

It runs on a machine that has built the solution. The package holds the programs, the C runtime they load, the
installations as Fixture.exe writes them, the tool itself and the test program that asks the recovery questions, and the
script that runs a machine's part. It is copied whole to the other machine, which needs Python and nothing else.

  python Build\\PrepareInstallations.py               makes TwoMachines\\ and TwoMachines.zip in the repository's folder
  python Build\\PrepareInstallations.py --rehearse    the same, then every part of the test on this machine without a
                                                      keyboard, from two copies of the zip; takes an administrator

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


def runtime_libraries(programs, system):
  """Every C runtime library that the programs need, and that those need, as paths in Windows' system folder."""
  found = {}
  left = list(programs)
  while left:
    for name in imports(left.pop()):
      lower = name.lower()
      if lower in found or not lower.startswith(RUNTIME_PREFIXES) or lower == "msvcp_win.dll":
        continue
      library = system / name
      if not library.exists():
        raise Failure(f"{name} is needed and is not in {system}")
      found[lower] = library
      left.append(library)
  return sorted(found.values())


def prepare(configuration, output):
  built = ROOT / "x64" / configuration
  missing = [name for name in demonstrator.PROGRAMS + demonstrator.COMPONENTS + ("StandIn.exe",) if not (built / name).exists()]
  if missing:
    raise Failure(f"these are not built yet in {built}: {', '.join(missing)}. Build the whole solution (Design/Demonstrator.md)")
  if output.exists():
    if not (output / MARKER).exists():
      raise Failure(f"{output} is there and is not a package of mine, so I leave it")
    shutil.rmtree(output)
  output.mkdir(parents=True)
  (output / MARKER).write_text(f"NeuronCore two-machine test, {configuration} build. Every key in it is public.\n"
                               "See Demonstrator.md, \"On two machines\".\n", encoding="utf-8")

  system = pathlib.Path(os.environ["SystemRoot"]) / "System32"
  libraries = set()

  def pack(folder, names):
    """Copies programs into a folder of the package, with the C runtime they load."""
    folder.mkdir()
    for name, source in names.items():
      shutil.copy2(built / source, folder / name)
    needed = runtime_libraries([folder / name for name in names if name.endswith(".exe")], system)
    for library in needed:
      shutil.copyfile(library, folder / library.name)  # the bytes alone, not who may reach the original
    libraries.update(library.name for library in needed)

  services = {name: name for name in demonstrator.PROGRAMS if name != "Fixture.exe"}
  pack(output / installation.PROGRAMS.name, services)
  pack(output / installation.STAND_IN_PROGRAMS.name, services | {"RuntimeService.exe": "StandIn.exe"})
  pack(output / installation.TOOL.name, {name: name for name in ("Fixture.exe", *demonstrator.COMPONENTS)})

  folders = {role: output / "Installations" / role for role in ("center", "edge", "backup-node", "checkpoint-node", "newcomer")}
  for folder in folders.values():
    folder.mkdir(parents=True)
    (folder / "empty.txt").write_text("A zip keeps no empty folder.\n", encoding="ascii")
  made = int(time.time())
  (output / "Time.txt").write_text(f"{made}\n", encoding="ascii")
  center, edge = (demonstrator.Side(role, folders[role], 0, 0) for role in ("center", "edge"))
  fixture = [str(built / "Fixture.exe"), *demonstrator.fixture_arguments(center, edge, built), "--both-ways", "--time", str(made)]
  if subprocess.run(fixture, check=False).returncode != 0:
    raise Failure("the two installations could not be written. The line above that begins with Fixture says why")
  for script in SCRIPTS:
    shutil.copy2(ROOT / script, output / pathlib.Path(script).name)

  archive = pathlib.Path(shutil.make_archive(str(output), "zip", output.parent, output.name))
  note(f"the programs load {len(libraries)} libraries from the package: {', '.join(sorted(libraries)) or 'none'}")
  note(f"the package is {output}, and {archive} to carry to the other machine")
  return archive


# ── The rehearsal ──


class Child:
  """One part, run as a person on that machine would run it, and the lines it writes."""

  def __init__(self, folder, arguments):
    self.lines = []
    self.changed = threading.Condition()
    self.process = subprocess.Popen([sys.executable, "-u", str(folder / "RunInstallation.py"), *arguments], cwd=folder,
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
    def found():
      return sum(line is not None and part in line for line in self.lines)

    with self.changed:
      self.changed.wait_for(lambda: found() >= count or None in self.lines, seconds)
      return found() >= count

  def finish(self, word=None, seconds=demonstrator.STEP_SECONDS_MAX):
    if word is not None and self.process.poll() is None:
      self.process.stdin.write(f"{word}\n".encode("ascii"))
      self.process.stdin.flush()
    try:
      status = self.process.wait(seconds)
    except subprocess.TimeoutExpired:
      self.process.kill()
      status = self.process.wait()
    self.reader.join(demonstrator.STOP_SECONDS_MAX)
    return status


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

      center = start(center_side, [])
      if not center.wait_for("Now start the edge", demonstrator.START_SECONDS_MAX):
        raise Failure("the center did not start")
      edge = start(edge_side, ["--unattended"])
      if not edge.wait_for("the link is whole", demonstrator.START_SECONDS_MAX + demonstrator.STEP_SECONDS_MAX):
        raise Failure("the edge did not come to restoring the link")
      # The center's own caller posts at once. The edge's post is the second, and only the whole link lets it through.
      if link.dropped_count == 0 or any(line is not None and "ledger: posted 1, total 2" in line for line in center.lines):
        raise Failure("the link was not what kept the two apart")
      link.is_cut = False
      if edge.finish() != 0:
        raise Failure("the edge's part failed")
      if center.finish("stop") != 0:
        raise Failure("the center's part failed")
      if not any(line is not None and "the ledger was posted to 2 time(s)" in line for line in center.lines):
        raise Failure("the ledger was not posted to once for each machine's write")

      # Backup and recovery. The first machine's gates go straight to the second's: nothing is cut here.
      first = f"127.0.0.1:{center_side.own_port}"
      second = f"127.0.0.1:{edge_side.own_port}"

      def part(folder, role, address, peer):
        children.append(Child(folder, [role, "--address", address, "--peer", peer]))
        return children[-1]

      nodes = part(folders[1], "nodes", second, first)
      if not nodes.wait_for("serve the center's device", 2 * demonstrator.START_SECONDS_MAX):
        raise Failure("the two storage nodes did not start")
      if not nodes.wait_for("serves the center's device now", demonstrator.STEP_SECONDS_MAX, 2):
        raise Failure("the two nodes were not both told to serve the center")
      if part(folders[0], "backup", first, second).finish(seconds=installation.BACKUP_SECONDS_MAX) != 0:
        raise Failure("the backup failed")
      if part(folders[0], "recover", first, second).finish(seconds=installation.RECOVERY_SECONDS_MAX) != 0:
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
  arguments = parser.parse_args()
  if arguments.output.resolve().name != PACKAGE_NAME:
    parser.error(f"--output names a folder called {PACKAGE_NAME}")
  try:
    if sys.platform != "win32":
      raise Failure("NeuronCore runs on Windows only")
    archive = prepare(arguments.configuration, arguments.output.resolve())
    if arguments.rehearse:
      rehearse(archive)
    return 0
  except Failure as failure:
    print(f"PrepareInstallations: {failure}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  sys.exit(main())
