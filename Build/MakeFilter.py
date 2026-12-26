#!/usr/bin/env python3
"""Build/MakeFilter.py: a solution filter that builds only what some test suites need, or all but some of them (ADR-150).

CI's quick check shares the suites between two jobs, and a job needn't build what only the other one runs.

  python Build\\MakeFilter.py --only BrokerCoreTests RuntimeServiceCoreTests
  python Build\\MakeFilter.py --except BrokerCoreTests RuntimeServiceCoreTests
  msbuild Part.slnf /p:Configuration=Debug /p:Platform=x64

With --only the filter holds those suites and every project they reference, directly or not. With --except it holds every
project of the solution but those suites. The two together hold the whole solution, so what neither of the jobs builds
is nothing. The fuzz targets are in the second, and are built in no configuration but Fuzz.

It is written to Part.slnf in the root, because $(SolutionDir) is where the solution is. Exit 0 when it was written; 2 on
a usage error or a name of no suite. Nothing beyond the Python standard library.
"""
import argparse
import json
import pathlib
import re
import sys
import xml.etree.ElementTree

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOLUTION = "NeuronCore.slnx"
FILTER = "Part.slnf"
REFERENCE = re.compile(r'<ProjectReference Include="([^"]+)"')


def with_references(path, found):
  """Adds a project and all it references to `found`."""
  if path in found:
    return
  found.add(path)
  for reference in REFERENCE.findall(path.read_text(encoding="utf-8-sig")):
    with_references((path.parent / reference.replace("\\", "/")).resolve(), found)


def main():
  parser = argparse.ArgumentParser(description="Write a solution filter for a part of the test suites.")
  choice = parser.add_mutually_exclusive_group(required=True)
  choice.add_argument("--only", nargs="+", metavar="SUITE", help="these suites and what they need")
  choice.add_argument("--except", nargs="+", metavar="SUITE", dest="without", help="everything but these suites")
  arguments = parser.parse_args()

  solution = xml.etree.ElementTree.parse(ROOT / SOLUTION).getroot()
  projects = [(ROOT / project.get("Path")).resolve() for project in solution.iter("Project")]
  suites = {path.stem: path for path in projects if path.parent.parent == ROOT / "Tests"}
  named = arguments.only or arguments.without
  unknown = [name for name in named if name not in suites]
  if unknown:
    print(f"MakeFilter: no such suite in {SOLUTION}: {', '.join(unknown)}", file=sys.stderr)
    return 2
  chosen = {suites[name] for name in named}
  if arguments.only:
    needed = set()
    for path in chosen:
      with_references(path, needed)
    kept = [path for path in projects if path in needed]
  else:
    kept = [path for path in projects if path not in chosen]
  names = [str(path.relative_to(ROOT)).replace("/", "\\") for path in kept]
  (ROOT / FILTER).write_text(json.dumps({"solution": {"path": SOLUTION, "projects": names}}, indent=2) + "\n", encoding="utf-8")
  print(f"MakeFilter: {len(names)} of {len(projects)} projects in {FILTER}")
  return 0


if __name__ == "__main__":
  sys.exit(main())
