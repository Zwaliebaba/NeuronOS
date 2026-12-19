#!/usr/bin/env python3
"""Build/RunReferenceTests.py: the compiler tests, built by the reference compiler (ADR-015).

Every Apps/CompilerTests/*.c is a program whose leading comment says what it prints and the status it ends with. ncc's
suite builds each one into P-code and runs it on the interpreter (Tests/NccCoreTests/CompilerTestFile.h); this script
builds the same file with clang for the machine itself and runs it. Both hold the program to the same lines, so ncc and
the reference agree with each other through them, and an expectation that only its author believed fails here.

The lines, at the top of the file, before anything that is not a comment:

  // expect arguments: alpha beta    the arguments after the program's own name, split at spaces; optional
  // expect status: 0                the status, 0 to 255, whether main returns it or exit reports it; required
  // expect output: some text        one line of standard output, the text after ": "; repeated, in order
  // expect output:                  an empty line of output

Nothing else is printed: standard error must stay empty. argv[0] is "program", as the suite passes it.

clang builds with C's types laid out as P-code lays them out: 64-bit Linux, where long is 64 bits, and with
-mlong-double-64, since P-code's long double is double, and -ffp-contract=off, since P-code rounds every operation and
never fuses a multiply and an add (ADR-020). Each program is built twice, at -O0 and at -O2, both under
AddressSanitizer and UndefinedBehaviorSanitizer with recovery off, so that a program that leaves what C defines fails
here rather than giving an answer two compilers happen to share.

CI runs this on the Linux job with the clang of LLVM_VERSION in .github/workflows/build.yml. It prints the version it
used and warns when it is not the pinned one. Nothing beyond the Python standard library and a clang binary.
"""
import argparse
import concurrent.futures
import os
import pathlib
import re
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
TESTS_DIRECTORY = ROOT / "Apps" / "CompilerTests"
WORKFLOW = ROOT / ".github" / "workflows" / "build.yml"
PROGRAM_NAME = "program"
RUN_SECONDS_MAX = 20
STATUS_MAX = 255
EXPECT = re.compile(r"^// expect (arguments|status|output):(?: (.*))?$")
COMMON_FLAGS = [
  "-std=c23",
  "-mlong-double-64",
  "-ffp-contract=off",
  "-Wall",
  "-Wextra",
  "-Werror",
  "-fsanitize=address,undefined",
  "-fno-sanitize-recover=all",
  "-g",
]
CONFIGURATIONS = {"O0": ["-O0"], "O2": ["-O2"]}


class Expectation:
  def __init__(self):
    self.arguments = []
    self.status = None
    self.output = ""


def read_expectation(path):
  """The expectation in the file's leading comment, or a string that says what is wrong with it."""
  expectation = Expectation()
  for line in path.read_text(encoding="utf-8").split("\n"):
    if not line.startswith("//"):
      break
    match = EXPECT.match(line)
    if not match:
      if line.startswith("// expect"):
        return f"an expectation it cannot read: {line!r}"
      continue
    key, value = match.group(1), match.group(2) or ""
    if key == "arguments":
      expectation.arguments = value.split(" ") if value else []
    elif key == "status":
      if expectation.status is not None:
        return "two statuses"
      if not re.fullmatch(r"[0-9]{1,3}", value) or int(value) > STATUS_MAX:
        return f"a status that is not a number from 0 to {STATUS_MAX}: {value!r}"
      expectation.status = int(value)
    else:
      expectation.output += value + "\n"
  if expectation.status is None:
    return "no status"
  return expectation


def pinned_version():
  try:
    match = re.search(r"^\s*LLVM_VERSION:\s*([0-9][0-9.]*)", WORKFLOW.read_text(encoding="utf-8"), re.MULTILINE)
  except OSError:
    return None
  return match.group(1) if match else None


def clang_version(binary):
  try:
    result = subprocess.run([binary, "--version"], capture_output=True, text=True, check=True)
  except (OSError, subprocess.CalledProcessError) as error:
    print(f"RunReferenceTests: cannot run {binary}: {error}", file=sys.stderr)
    sys.exit(2)
  line = result.stdout.splitlines()[0] if result.stdout else ""
  match = re.search(r"version ([0-9]+\.[0-9]+\.[0-9]+)", line)
  return line, match.group(1) if match else None


def run_one(binary, path, expectation, configuration, directory):
  """Builds and runs one program in one configuration; returns a list of what went wrong."""
  executable = pathlib.Path(directory) / f"{path.stem}-{configuration}"
  build = subprocess.run(
    [binary, *COMMON_FLAGS, *CONFIGURATIONS[configuration], "-o", str(executable), str(path)],
    capture_output=True,
    text=True,
  )
  if build.returncode != 0:
    return [f"does not build:\n{build.stderr.rstrip()}"]
  environment = dict(os.environ, ASAN_OPTIONS="detect_leaks=1", UBSAN_OPTIONS="print_stacktrace=1")
  try:
    run = subprocess.run(
      [PROGRAM_NAME, *expectation.arguments],
      executable=str(executable),
      capture_output=True,
      timeout=RUN_SECONDS_MAX,
      env=environment,
    )
  except subprocess.TimeoutExpired:
    return [f"ran past {RUN_SECONDS_MAX} seconds"]
  problems = []
  output = run.stdout.decode("utf-8", errors="replace")
  if output != expectation.output:
    problems.append(f"printed {output!r}, expected {expectation.output!r}")
  if run.returncode != expectation.status:
    problems.append(f"ended with {run.returncode}, expected {expectation.status}")
  if run.stderr:
    problems.append(f"wrote to standard error:\n{run.stderr.decode('utf-8', errors='replace').rstrip()}")
  return problems


def main():
  parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
  parser.add_argument("--clang", default="clang", help="the clang binary (default: clang on the PATH)")
  arguments = parser.parse_args()

  line, version = clang_version(arguments.clang)
  print(f"RunReferenceTests: {line}")
  pinned = pinned_version()
  if pinned and version != pinned:
    print(f"RunReferenceTests: warning: CI pins clang {pinned}; this is {version}")

  files = sorted(TESTS_DIRECTORY.glob("*.c"))
  if not files:
    print(f"RunReferenceTests: no programs in {TESTS_DIRECTORY.relative_to(ROOT)}; an empty run passes nothing")
    return 1

  failures = []
  jobs = []
  with tempfile.TemporaryDirectory() as directory, concurrent.futures.ThreadPoolExecutor() as pool:
    for path in files:
      expectation = read_expectation(path)
      name = path.relative_to(ROOT).as_posix()
      if isinstance(expectation, str):
        failures.append(f"{name}: {expectation}")
        continue
      for configuration in CONFIGURATIONS:
        jobs.append((name, configuration, pool.submit(run_one, arguments.clang, path, expectation, configuration, directory)))
    for name, configuration, job in jobs:
      for problem in job.result():
        failures.append(f"{name} [{configuration}]: {problem}")

  for failure in failures:
    print(failure)
  print(f"RunReferenceTests: {len(files)} programs, {len(CONFIGURATIONS)} configurations, {len(failures)} failures")
  return 1 if failures else 0


if __name__ == "__main__":
  sys.exit(main())
