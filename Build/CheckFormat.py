#!/usr/bin/env python3
"""Build/CheckFormat.py: the whole-tree clang-format gate (AGENTS.md §3, §4, §6).

Runs clang-format over every hand-written .cpp, .h and .c file under the project directories and exits 1 when any
would change; --fix rewrites the offenders in place. The project directories come from Build/CheckProjectFiles.py's
PROJECTS, so the tree has one registry of its projects. Nothing beyond the Python standard library and a clang-format
binary.

CI runs this in its own Linux job on the clang-format of LLVM_VERSION in .github/workflows/build.yml, exactly, because
the output changes between releases: two releases break a long argument list in different places, and a floating
version would flap. The pin is the full version, not a major. The script prints the version it used and warns when it
is not the pinned one; the Linux job is the answer that counts.

Line endings: .clang-format states `LineEnding: LF`, and .gitattributes checks every file out with LF on every machine
(AGENTS.md §4), so there is one right answer and the formatter writes it. The comparison below is byte for byte, so a
file with a CRLF in it is reported as not formatted rather than passing on a technicality.
"""
import argparse
import concurrent.futures
import pathlib
import re
import subprocess
import sys

BUILD_DIRECTORY = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(BUILD_DIRECTORY))
import CheckProjectFiles as Registry  # noqa: E402  (the one registry of projects)

ROOT = Registry.ROOT
WORKFLOW = ROOT / ".github" / "workflows" / "build.yml"
SKIPPED_DIRECTORY_NAMES = Registry.BUILD_OUTPUT_DIRECTORIES
EXTENSIONS = {".cpp", ".h", ".c"}


def pinned_version():
  """The LLVM_VERSION the workflow fetches clang-format from, or None when the workflow does not say."""
  try:
    match = re.search(r"^\s*LLVM_VERSION:\s*([0-9][0-9.]*)", WORKFLOW.read_text(encoding="utf-8"), re.MULTILINE)
  except OSError:
    return None
  return match.group(1) if match else None


def collect_files():
  """Every .cpp, .h and .c under the project directories and Apps/, skipping build output."""
  files = []
  for directory in [*Registry.PROJECTS.values(), Registry.APPS_DIRECTORY]:
    root = ROOT / directory
    if not root.is_dir():
      continue
    for path in sorted(root.rglob("*")):
      if any(part in SKIPPED_DIRECTORY_NAMES for part in path.relative_to(root).parts):
        continue
      if path.is_file() and path.suffix in EXTENSIONS:
        files.append(path)
  return files


def clang_format_version(binary):
  """Returns (version line, x.y.z) or exits 2 when the binary cannot be run."""
  try:
    output = subprocess.run([binary, "--version"], capture_output=True, text=True, check=True).stdout.strip()
  except (OSError, subprocess.CalledProcessError) as error:
    print(f"CheckFormat: cannot run {binary!r}: {error}", file=sys.stderr)
    sys.exit(2)
  match = re.search(r"version\s+(\d+\.\d+\.\d+)", output)
  return output, match.group(1) if match else None


def format_file(binary, path):
  """Returns (path, original bytes, formatted bytes). The style comes from .clang-format, found from the path."""
  original = path.read_bytes()
  result = subprocess.run([binary, "--style=file", str(path)], capture_output=True, check=False)
  if result.returncode != 0:
    message = result.stderr.decode("utf-8", errors="replace").strip()
    raise RuntimeError(f"{path.relative_to(ROOT)}: clang-format failed: {message}")
  return path, original, result.stdout


def main():
  parser = argparse.ArgumentParser(description="Check (or, with --fix, apply) clang-format over the whole tree.")
  parser.add_argument("--clang-format", default="clang-format", help="the binary to run (default: clang-format)")
  parser.add_argument("--fix", action="store_true", help="rewrite the files that are not formatted")
  parser.add_argument("--verbose", action="store_true", help="list every file checked")
  arguments = parser.parse_args()

  version_line, version = clang_format_version(arguments.clang_format)
  print(f"CheckFormat: {version_line}")
  pin = pinned_version()
  if pin is None:
    print("CheckFormat: warning: no LLVM_VERSION in .github/workflows/build.yml to compare the version against")
  elif version != pin:
    print(f"CheckFormat: warning: CI pins clang-format {pin}; a disagreement with CI is a version difference before "
          "it is a formatting one")

  files = collect_files()
  if not files:
    print("CheckFormat: no C++ or C files found", file=sys.stderr)
    return 2

  offenders = []
  with concurrent.futures.ThreadPoolExecutor() as pool:
    try:
      results = list(pool.map(lambda path: format_file(arguments.clang_format, path), files))
    except RuntimeError as error:
      print(f"CheckFormat: {error}", file=sys.stderr)
      return 2
  for path, original, formatted in results:
    relative = path.relative_to(ROOT).as_posix()
    if original == formatted:
      if arguments.verbose:
        print(f"  ok       {relative}")
      continue
    offenders.append(path)
    if arguments.fix:
      path.write_bytes(formatted)
      print(f"  fixed    {relative}")
    else:
      print(f"{relative}: not formatted")

  checked = len(files)
  if not offenders:
    print(f"CheckFormat: {checked} files formatted")
    return 0
  if arguments.fix:
    print(f"CheckFormat: rewrote {len(offenders)} of {checked} files")
    return 0
  print(f"CheckFormat: {len(offenders)} of {checked} files would change; run with --fix", file=sys.stderr)
  return 1


if __name__ == "__main__":
  sys.exit(main())
