#!/usr/bin/env python3
"""Build/PrepareOldVersions.py: makes the package of the run with short days (Design/Demonstrator.md, "Old versions, with
short days"), in which old versions go on two real machines.

It runs on each of the two machines, which have built the solution from the same commit. The package holds the product's
programs with two exchanged: the object store is one whose day lasts three seconds, and the first machine's runtime makes
the workspace that a person would make at a screen. It is a package of its own, beside that of the two-machine test.

  python Build\\PrepareOldVersions.py               makes OldVersions\\ in the repository's folder
  python Build\\PrepareOldVersions.py --rehearse    the same, then both machines' parts on this machine from two copies,
                                                    half an hour; takes an administrator

EVERY KEY IN THE PACKAGE IS PUBLIC, and its store drops in minutes what the product keeps for 90 days.

Exit 0 when done; 1 when something is missing or did not come; 2 on a usage error. Nothing beyond the Python standard library.
"""
import argparse
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import time

sys.dont_write_bytecode = True
import PrepareInstallations as package
import RunDemonstrator as demonstrator
import RunOldVersions as run
from RunDemonstrator import Failure, note

ROOT = demonstrator.ROOT
PACKAGE_NAME = "OldVersions"
SHORT_DAY_STORE = "ShortDayStore.exe"
WORKSPACE_RUNTIME = "WorkspaceRuntime.exe"
SCRIPTS = ("Build/RunOldVersions.py", "Build/RunInstallation.py", "Build/RunDemonstrator.py", "Design/Demonstrator.md")
# The rehearsal's second part starts this much later: two launchers on one machine that start at one moment write the
# same access lists (ADR-070).
APART_SECONDS = 15


def commit_time():
  """When the commit was made. Both machines write their installations for that moment, so that they fit each other."""
  shown = subprocess.run(["git", "-C", str(ROOT), "show", "-s", "--format=%ct", "HEAD"], capture_output=True, text=True, check=False)
  if shown.returncode != 0 or not shown.stdout.strip().isdigit():
    raise Failure("git does not say when this commit was made, and both machines need the same moment")
  return shown.stdout.strip()


def pack(folder, names, runtime_folders):
  """Copies programs into a folder of the package under the names given, with the C runtime they load."""
  folder.mkdir()
  for name, source in names.items():
    shutil.copy2(source, folder / name)
  for library in package.runtime_libraries([folder / name for name in names if name.endswith(".exe")], runtime_folders):
    shutil.copyfile(library, folder / library.name)


def prepare(configuration, output):
  built, components = demonstrator.build_folders(demonstrator.native_platform(), configuration)
  package.need(built, (*demonstrator.PROGRAMS, SHORT_DAY_STORE, WORKSPACE_RUNTIME))
  package.need(components, demonstrator.COMPONENTS)
  issued_at = commit_time()
  if output.exists():
    if not (output / package.MARKER).exists():
      raise Failure(f"{output} is there and is not a package of mine, so I leave it")
    shutil.rmtree(output)
  output.mkdir(parents=True)
  (output / package.MARKER).write_text("NeuronCore, the run with short days. Every key in it is public, and its store drops in minutes\n"
                                       "what NeuronCore keeps for 90 days. See Demonstrator.md, \"Old versions, with short days\".\n",
                                       encoding="utf-8")
  system = [pathlib.Path(os.environ["SystemRoot"]) / "System32"]
  services = {name: built / name for name in demonstrator.PROGRAMS if name != "Fixture.exe"} | {"ObjectStore.exe": built / SHORT_DAY_STORE}
  pack(output / run.PROGRAMS["first"].name, services | {"RuntimeService.exe": built / WORKSPACE_RUNTIME}, system)
  pack(output / run.PROGRAMS["second"].name, services, system)
  pack(output / run.TOOL.name, {"Fixture.exe": built / "Fixture.exe"} | {name: components / name for name in demonstrator.COMPONENTS}, system)
  commit = package.source_commit()
  (output / "Commit.txt").write_text(f"{commit}\n", encoding="ascii")
  (output / run.ISSUED_AT.name).write_text(f"{issued_at}\n", encoding="ascii")
  for script in SCRIPTS:
    shutil.copy2(ROOT / script, output / pathlib.Path(script).name)
  note(f"the package is {output}")
  note(f"it is commit {commit}" + (", WITH CHANGES that are not committed" if commit.endswith("+") else ""))
  oldest = min((built / name).stat().st_mtime for name in (*demonstrator.PROGRAMS, SHORT_DAY_STORE, WORKSPACE_RUNTIME))
  note(f"its oldest program was built at {time.strftime('%Y-%m-%d %H:%M', time.localtime(oldest))}. If that is before you got this "
       "commit, build again")


def rehearse(output):
  with tempfile.TemporaryDirectory(prefix="NeuronCoreOldVersions") as temporary:
    parts = []
    ends = {"first": "127.0.0.1:4100", "second": "127.0.0.1:4200"}
    try:
      for machine, own in ends.items():
        folder = pathlib.Path(temporary) / machine / PACKAGE_NAME
        shutil.copytree(output, folder)
        peer = ends["second" if machine == "first" else "first"]
        parts.append(package.Child(folder, [machine, "--address", own, "--peer", peer], "RunOldVersions.py"))
        if machine == "first":
          if not parts[0].wait_for(demonstrator.RUNNING, demonstrator.START_SECONDS_MAX + package.FIREWALL_SECONDS_MAX):
            raise Failure("the first machine's part did not start")
          time.sleep(APART_SECONDS)
      statuses = [part.finish(seconds=run.RUN_SECONDS_MAX + package.FIREWALL_SECONDS_MAX) for part in parts]
      if statuses != [0, 0]:
        for machine in ends:  # what the two stores hold is what tells why
          shutil.copytree(pathlib.Path(temporary) / machine / PACKAGE_NAME / "Run", output / "Failed" / machine, dirs_exist_ok=True)
        note(f"the two installations as they ended are in {output / 'Failed'}")
        raise Failure(f"the two parts ended with {statuses[0]} and {statuses[1]}")
    finally:
      for part in parts:
        if part.process.poll() is None:
          subprocess.run(["taskkill.exe", "/PID", str(part.process.pid), "/T", "/F"], capture_output=True, check=False)
          part.process.wait()
  note("the rehearsal passed")


def main():
  parser = argparse.ArgumentParser(description="Makes the package of the run with short days.")
  parser.add_argument("--configuration", choices=("Debug", "Release"), default="Debug", help="which build to pack")
  parser.add_argument("--rehearse", action="store_true", help="then run both parts on this machine")
  arguments = parser.parse_args()
  output = ROOT / PACKAGE_NAME
  try:
    if sys.platform != "win32":
      raise Failure("NeuronCore runs on Windows only")
    prepare(arguments.configuration, output)
    if arguments.rehearse:
      rehearse(output)
    return 0
  except Failure as failure:
    print(f"PrepareOldVersions: {failure}", file=sys.stderr)
    return 1


if __name__ == "__main__":
  sys.exit(main())
