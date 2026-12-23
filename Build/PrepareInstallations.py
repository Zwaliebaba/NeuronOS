#!/usr/bin/env python3
"""Build/PrepareInstallations.py: makes the package of the two-machine test (Design/Demonstrator.md, "On two machines").

It runs on a machine that has built the solution. The package holds the programs, the C runtime they load, the two
installations as Fixture.exe writes them, and the script that runs one of them. It is copied whole to the other machine,
which needs Python and nothing else.

  python Build\\PrepareInstallations.py               makes TwoMachines\\ and TwoMachines.zip in the repository's folder
  python Build\\PrepareInstallations.py --rehearse    the same, then both halves on this machine without a keyboard,
                                                      from two copies of the zip; takes an administrator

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
import zipfile

sys.dont_write_bytecode = True
import RunDemonstrator as demonstrator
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
  missing = [name for name in demonstrator.PROGRAMS + demonstrator.COMPONENTS if not (built / name).exists()]
  if missing:
    raise Failure(f"these are not built yet in {built}: {', '.join(missing)}. Build the whole solution (Design/Demonstrator.md)")
  if output.exists():
    if not (output / MARKER).exists():
      raise Failure(f"{output} is there and is not a package of mine, so I leave it")
    shutil.rmtree(output)
  output.mkdir(parents=True)
  (output / MARKER).write_text(f"NeuronCore two-machine test, {configuration} build. Every key in it is public.\n"
                               "See Demonstrator.md, \"On two machines\".\n", encoding="utf-8")

  programs = output / "Programs"
  programs.mkdir()
  names = [name for name in demonstrator.PROGRAMS if name != "Fixture.exe"]
  for name in names:
    shutil.copy2(built / name, programs / name)
  system = pathlib.Path(os.environ["SystemRoot"]) / "System32"
  libraries = runtime_libraries([programs / name for name in names], system)
  for library in libraries:
    shutil.copyfile(library, programs / library.name)  # the bytes alone, not who may reach the original

  folders = {role: output / "Installations" / role for role in ("center", "edge")}
  for folder in folders.values():
    folder.mkdir(parents=True)
  center, edge = (demonstrator.Side(role, folder, 0, 0) for role, folder in folders.items())
  if subprocess.run([str(built / "Fixture.exe"), *demonstrator.fixture_arguments(center, edge, built)], check=False).returncode != 0:
    raise Failure("the two installations could not be written. The line above that begins with Fixture says why")
  for script in SCRIPTS:
    shutil.copy2(ROOT / script, output / pathlib.Path(script).name)

  archive = pathlib.Path(shutil.make_archive(str(output), "zip", output.parent, output.name))
  note(f"{len(names)} programs and {len(libraries)} libraries: {', '.join(library.name for library in libraries) or 'none'}")
  note(f"the package is {output}, and {archive} to carry to the other machine")
  return archive


# ── The rehearsal ──


class Child:
  """One half, run as a person on that machine would run it, and the lines it writes."""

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

  def wait_for(self, part, seconds):
    with self.changed:
      self.changed.wait_for(lambda: any(line is None or part in line for line in self.lines), seconds)
      return any(line is not None and part in line for line in self.lines)

  def finish(self, word=None):
    if word is not None and self.process.poll() is None:
      self.process.stdin.write(f"{word}\n".encode("ascii"))
      self.process.stdin.flush()
    try:
      status = self.process.wait(demonstrator.STEP_SECONDS_MAX)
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
      if link.dropped_count == 0 or any(line is not None and "ledger: " in line for line in center.lines):
        raise Failure("the link was not what kept the two apart")
      link.is_cut = False
      if edge.finish() != 0:
        raise Failure("the edge's half failed")
      if center.finish("stop") != 0:
        raise Failure("the center's half failed")
      if not any(line is not None and "the ledger was posted to 1 time(s)" in line for line in center.lines):
        raise Failure("the ledger was not posted to exactly once")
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
