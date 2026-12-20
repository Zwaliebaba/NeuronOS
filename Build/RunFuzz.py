#!/usr/bin/env python3
"""Build/RunFuzz.py: every fuzz target, from its seeds, for a bounded time (AGENTS.md §3; ADR-022).

A fuzz target is an executable in Fuzz/<Name>Fuzz/, built in the Fuzz configuration, which is Asan with libFuzzer
(EnableFuzzer). libFuzzer starts from a corpus of seeds, mutates them, and keeps what reaches code the corpus did not.
Seeds are made here, fresh each run, and never committed: a committed seed goes stale when the format it is written in
changes, and nobody notices that a fuzzer has been starting from files its parser refuses at the first byte.

  ComponentFuzz   the seeds are components: every program in Apps/CompilerTests, compiled with the app's library by
                  ncc. They are real components with interfaces, functions, constants and memory images, and they
                  follow the format wherever it goes.

Each target runs for --seconds from a work directory of its own, and stops at its first finding. libFuzzer writes the
input that caused it to <work>/<Name>/artifacts/, and that file is what to reproduce from: run the target with it as
its only argument. A target that ends with anything but 0 fails the run, and so does a target with no seed.

Exit 0 when every target ran clean; 1 on a finding, a refused seed or a target that would not run; 2 on a usage error.
Nothing beyond the Python standard library.

  python Build\\RunFuzz.py --ncc x64\\Debug\\Ncc.exe                     every target in x64\\Fuzz, 60 seconds each
  python Build\\RunFuzz.py --ncc x64\\Debug\\Ncc.exe --seconds 600 --only ComponentFuzz
"""
import argparse
import pathlib
import re
import shutil
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
APPS = ROOT / "Apps"
COMPILER_TESTS = APPS / "CompilerTests"
LIBRARY = APPS / "Libc"
DEFAULT_TARGET_DIRECTORY = ROOT / "x64" / "Fuzz"
DEFAULT_WORK_DIRECTORY = ROOT / "x64" / "Fuzz" / "Work"
COMPILE_SECONDS_MAX = 120
# What libFuzzer is told besides the time. A single input that runs this long is a hang, and a finding. The memory is
# libFuzzer's default, stated: the verifier's tables grow with the file it reads (Runtime/Component.h).
LIBFUZZER_OPTIONS = ["-timeout=10", "-rss_limit_mb=2048", "-print_final_stats=1"]


def compile_compiler_tests(ncc, seeds):
  """Every Apps/CompilerTests program, compiled with the library by ncc, as a component in `seeds`."""
  programs = sorted(COMPILER_TESTS.glob("*.c"))
  library = sorted(LIBRARY.glob("*.c"))
  if not programs:
    print(f"RunFuzz: no program in {COMPILER_TESTS.relative_to(ROOT)}", file=sys.stderr)
    return False
  for program in programs:
    component = seeds / f"{program.stem}.component"
    command = [str(ncc), str(component), str(program.relative_to(ROOT))]
    command += [str(source.relative_to(ROOT)) for source in library]
    command += ["-I", str(LIBRARY.relative_to(ROOT)), "-I", str(APPS.relative_to(ROOT))]
    try:
      result = subprocess.run(command, cwd=ROOT, capture_output=True, text=True, timeout=COMPILE_SECONDS_MAX, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
      print(f"RunFuzz: ncc did not run on {program.name}: {error}", file=sys.stderr)
      return False
    if result.returncode != 0 or not component.is_file():
      print(f"RunFuzz: ncc refused {program.name} (exit {result.returncode}):\n{result.stderr.strip()}", file=sys.stderr)
      return False
  print(f"RunFuzz: {len(programs)} components compiled by ncc as seeds")
  return True


# Target name -> how its seeds are made, from the arguments.
SEED_MAKERS = {
  "ComponentFuzz": lambda arguments, seeds: compile_compiler_tests(arguments.ncc, seeds),
}


def find_targets(directory, only):
  found = {}
  for path in sorted(directory.glob("*Fuzz*")):
    name = path.stem
    if path.is_file() and name in SEED_MAKERS and (path.suffix == ".exe" or path.suffix == ""):
      found[name] = path
  if only:
    return {name: path for name, path in found.items() if name in only}
  return found


def run_target(name, path, arguments):
  work = arguments.work / name
  shutil.rmtree(work, ignore_errors=True)
  corpus, artifacts = work / "corpus", work / "artifacts"
  corpus.mkdir(parents=True)
  artifacts.mkdir()
  if not SEED_MAKERS[name](arguments, corpus):
    return False
  if not any(corpus.iterdir()):
    print(f"RunFuzz: {name} has no seed", file=sys.stderr)
    return False
  command = [str(path), str(corpus), f"-max_total_time={arguments.seconds}", f"-artifact_prefix={artifacts}{'/'}"]
  command += LIBFUZZER_OPTIONS
  print(f"=== {name}: {arguments.seconds} s from {sum(1 for _ in corpus.iterdir())} seeds", flush=True)
  try:
    result = subprocess.run(command, capture_output=True, text=True, timeout=arguments.seconds + 300, check=False)
  except (OSError, subprocess.TimeoutExpired) as error:
    print(f"RunFuzz: {name} did not run to its end: {error}", file=sys.stderr)
    return False
  output = result.stdout + result.stderr
  for line in output.splitlines():
    if line.startswith("stat::") or line.startswith("Done ") or "INFO: Seed" in line or "INITED" in line or "DONE" in line:
      print(f"  {line}")
  if result.returncode != 0:
    print(output[-20000:])
    findings = sorted(artifacts.iterdir())
    print(f"RunFuzz: {name} stopped with exit {result.returncode}; the input is in "
          f"{', '.join(str(path) for path in findings) or 'no file'}", file=sys.stderr)
    return False
  # MSVC's libFuzzer reports features (ft:) and no coverage (cov:) (ADR-022).
  features = re.findall(r"ft: (\d+)", output)
  print(f"  {name}: clean, {features[-1] if features else 'no count of'} features at the end")
  return True


def main():
  parser = argparse.ArgumentParser(description="Run every fuzz target from fresh seeds for a bounded time.")
  parser.add_argument("--ncc", type=pathlib.Path, required=True, help="the ncc executable, to compile the seeds")
  parser.add_argument("--targets", type=pathlib.Path, default=DEFAULT_TARGET_DIRECTORY,
                      help="where the fuzz targets were built (default: x64/Fuzz)")
  parser.add_argument("--work", type=pathlib.Path, default=DEFAULT_WORK_DIRECTORY,
                      help="where the corpora and the findings go (default: x64/Fuzz/Work)")
  parser.add_argument("--seconds", type=int, default=60, help="how long each target runs (default: 60)")
  parser.add_argument("--only", nargs="+", help="run only these targets")
  arguments = parser.parse_args()
  if arguments.seconds <= 0:
    parser.error("--seconds must be positive")
  arguments.ncc = arguments.ncc.resolve()
  arguments.work = arguments.work.resolve()
  if not arguments.ncc.is_file():
    print(f"RunFuzz: no ncc at {arguments.ncc}", file=sys.stderr)
    return 1
  targets = find_targets(arguments.targets, arguments.only)
  missing = sorted(set(arguments.only or SEED_MAKERS) - set(targets))
  if missing:
    print(f"RunFuzz: not built in {arguments.targets}: {', '.join(missing)}", file=sys.stderr)
    return 1
  failed = [name for name, path in targets.items() if not run_target(name, path, arguments)]
  if failed:
    print(f"RunFuzz: failed: {', '.join(failed)}", file=sys.stderr)
    return 1
  print(f"RunFuzz: {len(targets)} target(s), clean")
  return 0


if __name__ == "__main__":
  sys.exit(main())
