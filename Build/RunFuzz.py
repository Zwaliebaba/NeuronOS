#!/usr/bin/env python3
"""Build/RunFuzz.py: every fuzz target, from its seeds, for a bounded time (AGENTS.md §3; ADR-022).

A fuzz target is an executable in Fuzz/<Name>Fuzz/, built in the Fuzz configuration, which is Asan with libFuzzer
(EnableFuzzer). libFuzzer starts from a corpus of seeds, mutates them, and keeps what reaches code the corpus did not.
Seeds are made here, fresh each run, and never committed: a committed seed goes stale when the format it is written in
changes, and nobody notices that a fuzzer has been starting from files its parser refuses at the first byte.

  CallValuesFuzz  the seeds are calls: each description that DescriptionFuzz starts from, an operation of it, and a run of one byte for the
                  caller's memory and slots and all else the target takes. The target makes the message itself, with the
                  encoder, so nothing here knows how a call is laid out.
  ComponentFuzz   the seeds are components: every program in Apps/CompilerTests, compiled with the app's library by
                  ncc, and SEED_TEXT below, assembled by Pasm. They are real components with interfaces, functions,
                  constants and memory images, and they follow the format wherever it goes.
  DescriptionFuzz the seeds are interface descriptions, cut from the components' interface sections: each different
                  description once. The cutting reads only the section's framing, which Components.md fixes; a cut
                  that finds no description fails the run rather than start a target from nothing.
  IpcFuzz         the seeds are scripts of what happens to one end of a connection, in the target's own steps
                  (Fuzz/IpcFuzz/IpcFuzz.cpp), made by ipc_scripts below.

  StoreFuzz       the seeds are byte stores, framed here as ADR-025 says: whole, torn, damaged and barely begun. It
                  needs neither ncc nor Pasm.

  EncodingFuzz    the seeds are Build/EncodingSamples.py's: every record of the canonical encodings, as that script's
                  own writer has it, behind the byte that says which record it is (ADR-043).

  ServiceCallsFuzz the seeds are Build/ServiceCallSamples.py's: every call between the services and every answer,
                  behind the byte that says which reader it is for (ADR-111).

  MergeFuzz       the seeds are the contents of changes to merge objects, written here as ADR-053 says: one of each
                  kind of operation, on the object itself and on a nested one, naming this change and another.

SEED_TEXT is P-code's text form for what ncc does not write yet: an interface that names two others, handles lent and
given, two of them in one run and an array of nothing else, a block and a counted array with runs of several kinds,
splittable links and protocols over several states.
Without it no seed of DescriptionFuzz names another interface, and a minute of mutation does not make one.

Each target runs for --seconds from a work directory of its own, and stops at its first finding. libFuzzer writes the
input that caused it to <work>/<Name>/artifacts/, and that file is what to reproduce from: run the target with it as
its only argument. A target that ends with anything but 0 fails the run, and so does a target with no seed.

Exit 0 when every target ran clean; 1 on a finding, a refused seed or a target that would not run; 2 on a usage error.
Nothing beyond the Python standard library.

  python Build\\RunFuzz.py --ncc x64\\Debug\\Ncc.exe --pasm x64\\Debug\\Pasm.exe     every target, 60 seconds each
  python Build\\RunFuzz.py --ncc x64\\Debug\\Ncc.exe --pasm x64\\Debug\\Pasm.exe --seconds 600 --only DescriptionFuzz
"""
import argparse
import hashlib
import pathlib
import re
import shutil
import subprocess
import sys

import EncodingSamples
import ServiceCallSamples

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


# The component file's framing, as Design/Components.md and PCode/ComponentFile.h fix it: an 88-byte header that
# begins with the mark and gives the interface section's size at byte 48, and the interface section first, at byte 88.
COMPONENT_MARK = b"NCPCODE\0"
COMPONENT_HEADER_BYTES = 88
HEADER_INTERFACE_BYTES_OFFSET = 48

# Assembled by Pasm into one more seed. It has interfaces and no function: the descriptions are what it is for.
SEED_TEXT = """\
; RunFuzz's seed text (Build/RunFuzz.py): interfaces of every shape the encoding has, for the fuzz targets.
.version 1
.memory 4096
.frames 64
.callarea 256

.interface Store splittable named
  .states 2
  .operation Open write
    .protocol 0 1 0
    .result value u32
  .operation Close write
    .protocol 1 closed 1
.end

.interface Index fused named
  .operation Find read
    .param array 1 { u8*1 @0 }
    .result value u64
.end

.interface Journal splittable import
  .states 3
  .operation Append write
    .protocol 0 1 0
    .protocol 1 2 1
    .param array 16 { u64*1 @0, handle lend Store*1 @8 }
    .result value i32
  .operation Hand write
    .protocol never
    .param value handle give Store
    .param value handle lend self
    .param block 32 { u8*4 @0, f32*2 @8, handle give Journal*2 @16 }
    .param array 8 { handle lend self*1 @0 }
    .result value handle give Index
    .result array 16 { i16*2 @0, handle give self*1 @8 }
  .operation Peek read
    .param value f64
    .result value bool
    .result array 4 { u8*4 @0 }
.end

.interface Clock fused import
  .operation Now read
    .result value u64
  .operation Wait write
    .param value i64
    .param value bool
    .result block 12 { u16*2 @0, i8*1 @4, u32*1 @8 }
.end
"""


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
  print(f"RunFuzz: {len(programs)} components compiled by ncc")
  return True


def assemble_seed_text(pasm, seeds):
  """SEED_TEXT, assembled by Pasm as a component in `seeds`."""
  text = seeds / "SeedText.pasm"
  text.write_text(SEED_TEXT, encoding="utf-8", newline="\n")
  component = seeds / "SeedText.component"
  try:
    result = subprocess.run([str(pasm), "assemble", str(text), str(component)], capture_output=True, text=True,
                            timeout=COMPILE_SECONDS_MAX, check=False)
  except (OSError, subprocess.TimeoutExpired) as error:
    print(f"RunFuzz: Pasm did not run: {error}", file=sys.stderr)
    return False
  text.unlink()
  if result.returncode != 0 or not component.is_file():
    print(f"RunFuzz: Pasm refused the seed text (exit {result.returncode}):\n{result.stderr.strip()}", file=sys.stderr)
    return False
  print("RunFuzz: the seed text assembled by Pasm")
  return True


def compiled_components(arguments):
  """The seed components, made once a run into the work directory; None when ncc or Pasm failed."""
  if arguments.components is None:
    directory = arguments.work / "Components"
    shutil.rmtree(directory, ignore_errors=True)
    directory.mkdir(parents=True)
    made = compile_compiler_tests(arguments.ncc, directory) and assemble_seed_text(arguments.pasm, directory)
    arguments.components = sorted(directory.glob("*.component")) if made else []
  return arguments.components or None


def copy_components(arguments, seeds):
  components = compiled_components(arguments)
  if components is None:
    return False
  for component in components:
    shutil.copy(component, seeds / component.name)
  return True


def descriptions_in(component):
  """The descriptions in a component's interface section, by its framing alone: a count and a zero, then for each
  interface its role, the size of its description and the description, filled up with zeros to 8 bytes."""
  data = component.read_bytes()
  if len(data) < COMPONENT_HEADER_BYTES or data[:len(COMPONENT_MARK)] != COMPONENT_MARK:
    return []
  section_bytes = int.from_bytes(data[HEADER_INTERFACE_BYTES_OFFSET:HEADER_INTERFACE_BYTES_OFFSET + 8], "little")
  section = data[COMPONENT_HEADER_BYTES:COMPONENT_HEADER_BYTES + section_bytes]
  if len(section) != section_bytes or section_bytes < 8:
    return []
  count = int.from_bytes(section[0:4], "little")
  position, found = 8, []
  for _ in range(count):
    if position + 8 > len(section):
      return []
    size = int.from_bytes(section[position + 4:position + 8], "little")
    position += 8
    if position + size > len(section):
      return []
    found.append(section[position:position + size])
    position += size + (8 - size % 8) % 8
  return found


def different_descriptions(arguments):
  """Every description in the seed components, once and in a fixed order; none when ncc or Pasm failed."""
  components = compiled_components(arguments) or []
  return sorted({description for component in components for description in descriptions_in(component)})


def cut_descriptions(arguments, seeds):
  descriptions = different_descriptions(arguments)
  for description in descriptions:
    (seeds / f"{hashlib.sha256(description).hexdigest()[:16]}.description").write_bytes(description)
  print(f"RunFuzz: {len(descriptions)} different descriptions cut from the components")
  return bool(descriptions)


def make_calls(arguments, seeds):
  """For each description and the places of its first operations, as Fuzz/CallValuesFuzz reads an input: the
  description's size in two bytes, the description, the operation's place, and the bytes of the call. Bytes of 0 are a
  call with empty arrays and bytes of 1 one with arrays of one element, and both are values a `bool` has."""
  descriptions = different_descriptions(arguments)
  count = 0
  for description in descriptions:
    for operation in range(CALL_SEED_OPERATIONS):
      for value in (0, 1):
        call = bytes([operation]) + bytes([value]) * CALL_SEED_BYTES
        (seeds / f"{count:04}.call").write_bytes(len(description).to_bytes(2, "little") + description + call)
        count += 1
  print(f"RunFuzz: {count} calls made from {len(descriptions)} descriptions")
  return bool(descriptions)


# Seeds of CallValuesFuzz: the operations of a description that get one, and how many bytes the call takes. A place past
# the last operation is taken as one from the start again, so a short interface gets some of its operations twice.
CALL_SEED_OPERATIONS = 3
CALL_SEED_BYTES = 160


def write_service_call_samples(_, seeds):
  if ServiceCallSamples.OUTPUT.read_text(encoding="utf-8") != ServiceCallSamples.header():
    print("RunFuzz: the services' known answers are out of date; run Build/ServiceCallSamples.py", file=sys.stderr)
    return False
  samples = ServiceCallSamples.samples()
  for sample, direction, is_answer, data in samples:
    (seeds / f"{sample}.call").write_bytes(ServiceCallSamples.fuzz_seed(direction, is_answer, data))
  print(f"RunFuzz: {len(samples)} samples of the calls between the services written")
  return True


def u16(value):
  return value.to_bytes(2, "little")


def ipc_scripts(_arguments, seeds):
  """Scripts for IpcFuzz, in the steps of Fuzz/IpcFuzz/IpcFuzz.cpp. A size is written as a quarter of itself."""
  def frame(kind, number=0, size=0, rest=b""):
    return bytes([1, kind, number]) + u16(size // 4) + rest
  opened = frame(0, rest=bytes([8]) + u16(50000) + u16(50000)) + bytes([6])
  call = bytes([2]) + u16(10) + u16(25) + bytes([0])
  large_call = bytes([2]) + u16(40000) + u16(25) + bytes([200])
  arriving = frame(1, 1, 100, bytes([200]) + u16(50))
  large_arriving = frame(1, 1, 150000, bytes([200]) + u16(50))
  more = frame(2, 1)
  scripts = {
    "Answered": opened + call + bytes([6]) + frame(3, 1, 40),
    "LargeAnswered": opened + large_call + bytes([6, 6, 6]) + frame(5, 1),
    "TimedOut": opened + large_call + bytes([6, 6, 6, 7, 250, 6]) + frame(3, 1, 40),
    "Canceled": opened + large_call + bytes([6, 3, 1, 6]) + frame(5, 1) + call,
    "Served": opened + arriving + bytes([4]) + u16(20) + bytes([6]),
    "LargeServed": opened + large_arriving + more + more + bytes([4]) + u16(30) + bytes([6]),
    "RefusedAfterCancel": opened + arriving + frame(6, 1) + bytes([5, 6]),
    "CanceledArriving": opened + large_arriving + frame(6, 1) + bytes([6]),
    "BothWays": opened + call + arriving + bytes([6, 4]) + u16(10) + bytes([6]) + frame(3, 1, 8),
    "Bytes": opened + bytes([0]) + u16(12) + bytes([7, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0]),
  }
  for name, script in scripts.items():
    (seeds / f"{name}.script").write_bytes(script)
  return True


def crc32c(data):
  """CRC-32C (Castagnoli), a bit at a time: the seeds are small. Platform/Crc32c.cpp is checked against the published
  answers, and a seed whose CRC it did not agree with would be a store with no record in it."""
  remainder = 0xFFFFFFFF
  for byte in data:
    remainder ^= byte
    for _ in range(8):
      remainder = (remainder >> 1) ^ (0x82F63B78 if remainder & 1 else 0)
  return remainder ^ 0xFFFFFFFF


def write_stores(_arguments, seeds):
  """Byte stores as Platform/StoreLog.h frames them, and what a crash or a bad disk makes of one."""
  def framed(record):
    length = len(record).to_bytes(4, "little")
    return length + crc32c(length + record).to_bytes(4, "little") + record

  header = b"NCSTORE\0" + (1).to_bytes(4, "little") + bytes(4)
  records = [b"", b"a", b"a record of some length", bytes(64), bytes(range(256))]
  whole = header + b"".join(framed(record) for record in records)
  stores = {
    "Empty": header,
    "One": header + framed(b"one"),
    "Whole": whole,
    "Torn": whole[:-3],
    "TornHeader": whole + framed(b"next")[:5],
    "Zeros": whole + bytes(32),
    "Damaged": whole[:40] + bytes([whole[40] ^ 1]) + whole[41:],
    "BarelyBegun": header[:7],
    "LaterVersion": header[:8] + b"\2" + whole[9:],
  }
  for name, store in stores.items():
    (seeds / f"{name}.store").write_bytes(store)
  print(f"RunFuzz: {len(stores)} stores written")
  return True


def write_encoding_samples(_, seeds):
  if EncodingSamples.OUTPUT.read_text(encoding="utf-8") != EncodingSamples.header():
    print("RunFuzz: EncodingTests' known answers are out of date; run Build/EncodingSamples.py", file=sys.stderr)
    return False
  samples = EncodingSamples.samples()
  for sample, record, _, data in samples:
    (seeds / f"{sample}.record").write_bytes(bytes([EncodingSamples.RECORDS.index(record)]) + data)
  print(f"RunFuzz: {len(samples)} samples of the canonical encodings written")
  return True


def write_merge_contents(_arguments, seeds):
  """The contents of changes as Merge/Content.h writes them (ADR-053)."""
  def number(value):
    return value.to_bytes(4, "little")

  def value(data):
    return number(len(data)) + data

  def own(index):
    return b"\1" + number(index)

  def other(fill, index):
    return b"\2" + bytes([fill]) * 32 + number(index)

  def names(*listed):
    return number(len(listed)) + b"".join(listed)

  def content(*operations):
    return (1).to_bytes(2, "little") + number(len(operations)) + b"".join(operations)

  itself = b"\1"
  contents = {
    "CounterAdd": content(itself + b"\1" + (5).to_bytes(8, "little", signed=True)),
    "CounterTake": content(itself + b"\1" + (-7).to_bytes(8, "little", signed=True)),
    "RegisterWrite": content(itself + b"\2" + value(b"first") + names(),
                             itself + b"\2" + value(b"second") + names(own(0), other(0x11, 3))),
    "Set": content(itself + b"\3" + value(b"element"), itself + b"\4" + names(own(0), other(0x22, 0))),
    "MapValues": content(itself + b"\5" + value(b"key") + b"\2" + value(b"is") + names(),
                         itself + b"\5" + value(b"key") + b"\1" + names(own(0))),
    "MapObjects": content(*(itself + b"\5" + value(bytes([kind])) + b"\3" + bytes([kind]) + names() for kind in range(1, 6))),
    "Nested": content(itself + b"\5" + value(b"list") + b"\3\5" + names(),
                      b"\2" + own(0) + b"\6\1" + value(b"a"),
                      b"\2" + own(0) + b"\6\2" + own(1) + value(b"b"),
                      b"\2" + own(0) + b"\7" + names(own(1))),
    "NestedElsewhere": content(b"\2" + other(0x33, 2) + b"\1" + (1).to_bytes(8, "little", signed=True),
                               b"\2" + other(0x33, 4) + b"\6\2" + other(0x44, 9) + value(b"")),
    "Sequence": content(itself + b"\6\1" + value(b"h"), itself + b"\6\2" + own(0) + value(b"i"),
                        itself + b"\7" + names(other(0x55, 1), own(0))),
  }
  for name, data in contents.items():
    (seeds / f"{name}.content").write_bytes(data)
  print(f"RunFuzz: {len(contents)} contents of changes written")
  return True


# Target name -> how its seeds are made, from the arguments.
SEED_MAKERS = {
  "CallValuesFuzz": make_calls,
  "ComponentFuzz": copy_components,
  "DescriptionFuzz": cut_descriptions,
  "StoreFuzz": write_stores,
  "IpcFuzz": ipc_scripts,
  "EncodingFuzz": write_encoding_samples,
  "ServiceCallsFuzz": write_service_call_samples,
  "MergeFuzz": write_merge_contents,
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
  parser.add_argument("--pasm", type=pathlib.Path, required=True, help="the Pasm executable, to assemble the seed text")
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
  arguments.pasm = arguments.pasm.resolve()
  arguments.work = arguments.work.resolve()
  arguments.components = None
  for tool in (arguments.ncc, arguments.pasm):
    if not tool.is_file():
      print(f"RunFuzz: no such tool: {tool}", file=sys.stderr)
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
