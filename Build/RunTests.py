#!/usr/bin/env python3
"""Build/RunTests.py: every test suite that was built, several test processes at a time (ADR-150).

vstest runs the tests of one suite one after another, on one processor. This script asks each suite for the names of its
tests, deals them out in batches, and runs as many batches at once as the machine has processors. Every test still runs
once, in the same DLL, and in a process of its suite. What changes is which other tests share that process.

  python Build\\RunTests.py --configuration Debug
  python Build\\RunTests.py --configuration Asan --only BrokerCoreTests RuntimeServiceCoreTests
  python Build\\RunTests.py --configuration Asan --except BrokerCoreTests RuntimeServiceCoreTests
  python Build\\RunTests.py --configuration Debug --jobs 1            one batch at a time

ALONE names what uses the machine itself: real processes, windows, sockets and files. Those run after everything else,
one at a time and with nothing beside them, because some of them wait on the real clock. The other suites run on the
simulated platform, whose clock doesn't know how busy the machine is.

A run passes only when the results say so, test by test: every name a suite listed has a result, and no result is a
failure. A process that ended early, a batch that never ran and a name that vstest did not find all leave a name without
a result. A suite that lists no test fails too, because vstest calls that a pass.

The last lines say how many minutes of testing each suite holds and which tests took longest. Under GitHub Actions the
minutes are a notice on the job as well, which can be read without the log.

Exit 0 when every test passed; 1 when one failed or has no result; 2 on a usage error. Nothing beyond the Python
standard library.
"""
import argparse
import collections
import concurrent.futures
import dataclasses
import os
import pathlib
import shutil
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree

ROOT = pathlib.Path(__file__).resolve().parent.parent

# What uses the real machine: a whole suite, or one class of a suite as <Suite>::<Class>.
ALONE = ("InstanceCoreTests", "IpcTests", "LauncherCoreTests", "PlatformTests", "SystemTests::RealInstallationsTests")

# The suites that start first, so that none of them is left over at the end: RulesTests before all, because its tests of
# every ordering are the longest single tests under AddressSanitizer, and then those that hold the most minutes. The order is
# all this decides: a suite that is not named here is still run.
LONGEST = ("RulesTests", "BrokerCoreTests", "SystemTests", "RuntimeServiceCoreTests", "ObjectStoreCoreTests", "NccCoreTests",
           "SessionTests")

BATCH_TESTS = 25
LIST_SECONDS_MAX = 600
BATCH_SECONDS_MAX = 100 * 60
SLOWEST_SHOWN = 15
TRX = "{http://microsoft.com/schemas/VisualStudio/TeamTest/2010}"


@dataclasses.dataclass
class Batch:
  suite: str
  dll: pathlib.Path
  names: list
  number: int
  alone: bool

  @property
  def title(self):
    return f"{self.suite} {self.number}"


@dataclasses.dataclass
class Outcome:
  batch: Batch
  exit_code: int | None
  output: str
  results: list  # (full name, outcome, seconds)
  seconds: float


def find_vstest():
  vswhere = pathlib.Path(os.environ.get("ProgramFiles(x86)", "")) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
  command = [str(vswhere), "-latest", "-products", "*", "-find", r"**\vstest.console.exe"]
  try:
    found = subprocess.run(command, capture_output=True, text=True, check=False).stdout.splitlines()
  except OSError:
    found = []
  return found[0] if found else None


def run_to_end(command, seconds_max):
  """The exit code, None when it was ended for taking too long, and all it wrote."""
  process = subprocess.Popen(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
  try:
    output, _ = process.communicate(timeout=seconds_max)
    code = process.returncode
  except subprocess.TimeoutExpired:
    # The tests are in a child of vstest, so the whole tree has to go.
    subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"], capture_output=True, check=False)
    output, _ = process.communicate()
    code = None
  return code, output.decode("utf-8", errors="replace")


def list_tests(vstest, dll, folder):
  """The full names of the tests of a suite, in the order it holds them; raises RuntimeError when it can't say."""
  listing = folder / f"{dll.stem}.names"
  code, output = run_to_end([vstest, str(dll), "/ListFullyQualifiedTests", f"/ListTestsTargetPath:{listing}"], LIST_SECONDS_MAX)
  if code != 0 or not listing.is_file():
    raise RuntimeError(f"{dll.name} did not list its tests (exit {code}):\n{output}")
  names = [line.strip() for line in listing.read_text(encoding="utf-8-sig").splitlines() if line.strip()]
  if not names:
    raise RuntimeError(f"{dll.name} holds no test. No test is not a test that passed.")
  if len(set(names)) != len(names):
    twice = [name for name, count in collections.Counter(names).items() if count > 1]
    raise RuntimeError(f"{dll.name} holds two tests of one name: {', '.join(twice)}")
  return names


def is_alone(suite, name):
  return suite in ALONE or any(f"::{suite}::{entry.partition('::')[2]}::" in name
                               for entry in ALONE if entry.startswith(f"{suite}::"))


def make_batches(suite, dll, names, batch_tests):
  """The tests dealt out like cards, so that neighbors, which often take equally long, land in different batches."""
  batches = []
  for alone in (False, True):
    chosen = [name for name in names if is_alone(suite, name) == alone]
    # What runs alone gains nothing from being cut up.
    count = 1 if alone else -(-len(chosen) // batch_tests)
    for first in range(count if chosen else 0):
      batches.append(Batch(suite, dll, chosen[first::count], len(batches) + 1, alone))
  return batches


def read_results(path):
  if not path.is_file():
    return []
  root = xml.etree.ElementTree.parse(path).getroot()
  names = {test.get("id"): test.find(f"{TRX}TestMethod").get("name") for test in root.iter(f"{TRX}UnitTest")}
  results = []
  for result in root.iter(f"{TRX}UnitTestResult"):
    hours, minutes, seconds = (result.get("duration") or "0:0:0").split(":")
    results.append((names[result.get("testId")], result.get("outcome"), int(hours) * 3600 + int(minutes) * 60 + float(seconds)))
  return results


def run_batch(vstest, platform, folder, batch):
  directory = folder / f"{batch.suite}-{batch.number}"
  directory.mkdir()
  # /Tests takes every test whose full name holds one of these, so a name that begins another runs that one as well.
  # That costs a little time and loses nothing. The names go through a file: there are too many for a command line.
  response = directory / "tests.rsp"
  response.write_text(f"/Tests:{','.join(batch.names)}\n", encoding="utf-8")
  command = [vstest, str(batch.dll), f"@{response}", f"/Platform:{platform}", "/Logger:trx;LogFileName=results.trx",
             f"/ResultsDirectory:{directory}"]
  started = time.monotonic()
  code, output = run_to_end(command, BATCH_SECONDS_MAX)
  seconds = time.monotonic() - started
  try:
    results = read_results(directory / "results.trx")
  except (xml.etree.ElementTree.ParseError, AttributeError, KeyError, ValueError) as error:
    results = []
    output += f"\nRunTests: the results can't be read: {error}\n"
  return Outcome(batch, code, output, results, seconds)


def without_the_names(output):
  """What vstest wrote, less the line that repeats every name it was given."""
  return "\n".join(line for line in output.splitlines() if not line.startswith("vstest.console.exe ") and "/Tests:" not in line)


def judge(outcome):
  """What is wrong with a batch, as lines; none when all its tests passed."""
  seen = {name: result for name, result, _ in outcome.results}
  problems = [f"{name}: {result}" for name, result in seen.items() if result == "Failed"]
  missing = [name for name in outcome.batch.names if name not in seen]
  problems += [f"{name}: no result" for name in missing]
  if outcome.exit_code is None:
    problems.append(f"{outcome.batch.title} was ended after {BATCH_SECONDS_MAX // 60} minutes")
  elif outcome.exit_code != 0 and not problems:
    problems.append(f"{outcome.batch.title}: vstest ended with {outcome.exit_code}")
  return problems


def choose_suites(directory, only, without):
  """The DLLs to run; raises RuntimeError when one of them was not built or a name is of no suite."""
  projects = {path.stem for path in (ROOT / "Tests").glob("*Tests/*Tests.vcxproj")}
  # A renamed suite must not move from one CI job to another, or out of both, unseen.
  named = set(only or []) | set(without or []) | {entry.partition("::")[0] for entry in ALONE} | set(LONGEST)
  if named - projects:
    raise RuntimeError(f"no such suite in Tests/: {', '.join(sorted(named - projects))}")
  chosen = sorted((set(only) if only else projects) - set(without or []))
  if not chosen:
    raise RuntimeError("no suite is left to run")
  suites = {name: directory / f"{name}.dll" for name in chosen}
  missing = [name for name, dll in suites.items() if not dll.is_file()]
  if missing:
    raise RuntimeError(f"not built in {directory}: {', '.join(missing)}. No suite is not a suite that passed.")
  return suites


def main():
  parser = argparse.ArgumentParser(description="Run the test suites that were built, several processes at a time.")
  parser.add_argument("--configuration", default="Debug", help="which build to test (default: Debug)")
  parser.add_argument("--platform", default="x64", help="x64 or ARM64 (default: x64)")
  parser.add_argument("--only", nargs="+", metavar="SUITE", help="run only these suites")
  parser.add_argument("--except", nargs="+", metavar="SUITE", dest="without", help="run every suite but these")
  parser.add_argument("--jobs", type=int, default=os.cpu_count() or 1, help="test processes at once (default: one a processor)")
  parser.add_argument("--batch", type=int, default=BATCH_TESTS, help=f"tests in one process (default: {BATCH_TESTS})")
  parser.add_argument("--results", type=pathlib.Path, default=ROOT / "TestResults", help="where the results go (default: TestResults)")
  arguments = parser.parse_args()
  if arguments.jobs <= 0 or arguments.batch <= 0:
    parser.error("--jobs and --batch must be positive")

  vstest = find_vstest()
  if not vstest:
    print("RunTests: vstest.console.exe not found", file=sys.stderr)
    return 1
  folder = arguments.results.resolve() / f"{arguments.platform}-{arguments.configuration}"
  shutil.rmtree(folder, ignore_errors=True)
  folder.mkdir(parents=True)

  started = time.monotonic()
  try:
    suites = choose_suites(ROOT / arguments.platform / arguments.configuration, arguments.only, arguments.without)
    with concurrent.futures.ThreadPoolExecutor(arguments.jobs) as pool:
      names = dict(zip(suites, pool.map(lambda dll: list_tests(vstest, dll, folder), suites.values())))
  except RuntimeError as error:
    print(f"RunTests: {error}", file=sys.stderr)
    return 1
  order = sorted(suites, key=lambda suite: LONGEST.index(suite) if suite in LONGEST else len(LONGEST))
  batches = [batch for suite in order for batch in make_batches(suite, suites[suite], names[suite], arguments.batch)]
  print(f"RunTests: {sum(len(found) for found in names.values())} tests of {len(suites)} suites in {len(batches)} batches, "
        f"{arguments.jobs} at once", flush=True)

  seconds = collections.Counter()
  tests = []
  skipped = []
  problems = []
  writing = threading.Lock()

  def run_and_report(batch):
    outcome = run_batch(vstest, arguments.platform, folder, batch)
    wrong = judge(outcome)
    with writing:
      problems.extend(wrong)
      for name, _, took in outcome.results:
        seconds[batch.suite] += took
        tests.append((took, name))
      skipped.extend(name for name, result, _ in outcome.results if result != "Passed" and result != "Failed")
      print(f"=== {batch.title}: {len(batch.names)} tests in {outcome.seconds:.0f} s"
            f"{', with nothing beside it' if batch.alone else ''}: {'FAILED' if wrong else 'passed'}", flush=True)
      if wrong:
        print(without_the_names(outcome.output), flush=True)

  with concurrent.futures.ThreadPoolExecutor(arguments.jobs) as pool:
    list(pool.map(run_and_report, [batch for batch in batches if not batch.alone]))
  for batch in batches:
    if batch.alone:
      run_and_report(batch)

  print("The tests that took longest:")
  for took, name in sorted(tests, reverse=True)[:SLOWEST_SHOWN]:
    print(f"  {took:6.0f} s  {name}")
  minutes = f"{sum(seconds.values()) / 60:.0f} of tests in {(time.monotonic() - started) / 60:.0f}: "
  minutes += ", ".join(f"{suite} {took / 60:.1f}" for suite, took in seconds.most_common())
  if os.environ.get("GITHUB_ACTIONS"):
    print(f"::notice title=Minutes per suite ({arguments.configuration} {arguments.platform})::{minutes}")
  else:
    print(f"Minutes per suite: {minutes}")
  if problems:
    print(f"RunTests: {len(problems)} not passed:", file=sys.stderr)
    for problem in problems:
      print(f"  {problem}", file=sys.stderr)
    return 1
  # A test marked TEST_IGNORE, whose project sets when it is, is said and is no failure, as with vstest itself.
  for name in sorted(skipped):
    print(f"  skipped: {name}")
  print(f"RunTests: every test passed{f', but for {len(skipped)} that were skipped' if skipped else ''}")
  return 0


if __name__ == "__main__":
  sys.exit(main())
