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
  GateFuzz        the seeds are scripts of what reaches the network gate and what the broker sends, in the target's
                  own steps (Fuzz/GateFuzz/GateFuzz.cpp), made by gate_scripts below.
  IpcFuzz         the seeds are scripts of what happens to one end of a connection, in the target's own steps
                  (Fuzz/IpcFuzz/IpcFuzz.cpp), made by ipc_scripts below.

  NamesFuzz       the seeds are the objects of names and source lines that ncc writes beside those components.

  PrinterFuzz     the seeds are ComponentFuzz's: the printer reads the same file (ADR-005).

  StoreFuzz       the seeds are byte stores, framed here as ADR-025 says: whole, torn, damaged and barely begun. It
                  needs neither ncc nor Pasm.

  EncodingFuzz    the seeds are Build/EncodingSamples.py's: every record of the canonical encodings, as that script's
                  own writer has it, behind the byte that says which record it is (ADR-043).

  RuntimeRecordsFuzz the seeds are the runtime service's stored records, held here as bytes that
                  Tests/RuntimeServiceCoreTests/RecordTests.cpp pins to the writer (ADR-060). It needs neither ncc nor Pasm.
  ServiceCallsFuzz the seeds are Build/ServiceCallSamples.py's: every call between the services and every answer,
                  behind the byte that says which reader it is for (ADR-111).
  SyncFuzz        the seeds are Build/SyncSamples.py's: every question and every answer between object stores, behind
                  the byte that says which of the two readers it is for (ADR-062).

  MergeFuzz       the seeds are the contents of changes to merge objects, written here as ADR-053 says: one of each
                  kind of operation, on the object itself and on a nested one, naming this change and another.

  InstanceFuzz    the seeds are programs: a component of its own, INSTANCE_SEED_TEXT, assembled by Pasm, and the bytes
                  that say what is called and how the calls that come out are answered. Some are INSTANCE_SCRIPTS,
                  which reach what chance does not, and the rest are made up from a fixed start.

  DrawingFuzz     the seeds are Build/DrawingSamples.py's: lists of what to draw, behind the bytes that say where they go
                  (ADR-120).

  FontFuzz        the seeds are Build/FontSamples.py's: small font files with letters that are made up (ADR-132).

  PackageFuzz     the seeds are packages whose components are bytes that nothing can run, made by write_packages below,
                  and ComponentFuzz's components, each behind the byte that says which it is (ADR-142).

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
import random
import re
import shutil
import subprocess
import sys

import DrawingSamples
import EncodingSamples
import FontSamples
import ServiceCallSamples
import SyncSamples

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

# InstanceFuzz's component, less a function for each call it can make (instance_seed_text). It imports a keeper and
# exports one, so that two of it are an instance with a fused link inside; it holds two tokens and three journals
# from outside; and it serves a splittable interface. Every handle it is passed is where a later call finds it, by its
# number, and the keeper and the server do below what they are told to.
INSTANCE_SEED_TEXT = """\
; RunFuzz's component for InstanceFuzz (Build/RunFuzz.py).
.version 1
.memory 1024
.frames 64
.callarea 256

.interface Token fused import
  .operation Use write
  .operation Burn write
    .protocol 0 closed 0
.end
.interface Token fused import
  .operation Use write
  .operation Burn write
    .protocol 0 closed 0
.end

.interface Journal splittable import
{journal}.end
.interface Journal splittable import
{journal}.end
.interface Journal splittable import
{journal}.end

.interface Keeper fused export
{keeper_export}.end
.interface Keeper fused import
{keeper_import}.end

.interface Server splittable export
  .operation Serve write
    .param value u64
    .param value u64
    .param value handle give 2
    .param array 8 {{ handle lend 2*1 @0 }}
    .result array 8 {{ handle give 2*1 @0 }}
    .export Serve
  .operation Ask read
    .param value u64
    .param array 1 {{ u8*1 @0 }}
    .result value u64
    .export Ask
.end

.rodata
.u64 1, 2
.data
.u64 0, 4, 5, 6, 7, 8

; s1 what to do below, s2 the outcome to return when it is not 0, s3 a journal given, s4 the journals lent, s5 how many,
; s6 the room for journals, s7 how many, s8 where the count goes. What it was given it gives back when there is room, or
; one that it was lent, which is not its to give, when s1 is 5.
.function Serve returns params 9 slots 15
    const32 s9, 1
    mov     s10, s3
    mov     s11, s1
    call    Below, s9, s12
    jz      s7, choose
    const32 s13, 5
    eq64    s13, s1, s13
    jz      s13, give
    jz      s5, give
    ld64    s3, s4, 0
give:
    st64    s3, s6, 0
    const32 s9, 1
    st32    s9, s8, 0
choose:
    jz      s2, below
    ret     s2
below:
    ret     s12
.end

; s1 what to do below, s2 bytes, s3 how many, s4 where the number goes. It uses a token after that, and divides by s3.
.function Ask returns params 5 slots 12
    const32 s5, 1
    const32 s6, 3
    mov     s7, s1
    call    Below, s5, s8
    const32 s10, 1
    calli   s9, 0
    divu64  s9, s8, s3
    st64    s8, s4, 0
    ret     s8
.end

; s1 a token, s2 a journal, s3 what to do with them. An outcome that is unknown is not this one's to pass on.
.function Lend returns params 4 slots 9
    mov     s4, s1
    mov     s5, s2
    mov     s6, s3
    call    Below, s4, s7
    const32 s8, 13
    eq64    s8, s7, s8
    jnz     s8, unknown
    ret     s7
unknown:
    const32 s7, 6
    ret     s7
.end

; s1 a token, s2 a journal, s3 the outcome to return, or 0 for *done*. The journal is kept where Back finds it.
.function Give returns params 4 slots 5
    const32 s4, 65560
    st64    s2, s4, 0
    jnz     s3, given
    const32 s3, 1
given:
    ret     s3
.end

; s1 a handle to return, or less than 6 for the one that was kept, if there is one; s2 the room, s3 how much, s4 where
; the count goes
.function Back returns params 5 slots 8
    const32 s5, 1
    const32 s6, 6
    divu64  s6, s1, s6
    jnz     s6, give
    const32 s6, 65560
    ld64    s1, s6, 0
    st64    s7, s6, 0
    jnz     s1, give
    ret     s5
give:
    st64    s1, s2, 0
    st32    s5, s4, 0
    ret     s5
.end

; s0 a token, s1 a journal, s2 what to do: 0 uses the token, 1 opens the journal, 2 appends, 3 asks for an append again,
; and more than that gives the journal to a journal of its own
.function Below returns params 3 slots 16
    mov     s6, s1
    const32 s7, 1000
    jz      s2, use
    addi64  s2, -1
    jz      s2, open
    const32 s8, 65544
    const32 s9, 2
    const32 s10, 65600
    addi64  s2, -1
    jz      s2, append
    addi64  s2, -1
    jz      s2, again
    mov     s8, s1
    mov     s9, s1
    const32 s6, 3
    const32 s8, 3
    const32 s10, 4
    const32 s11, 1
    const32 s12, 65624
    const32 s13, 1
    const32 s14, 65632
    calli   s5, {pass_on}
    ret     s5
again:
    retryi  s5, {append}
    ret     s5
append:
    calli   s5, {append}
    ret     s5
open:
    calli   s5, {open}
    ret     s5
use:
    mov     s6, s0
    calli   s5, 0
    ret     s5
.end
"""

JOURNAL_OPERATIONS = """\
  .states 2
  .operation Open write
    .protocol 0 1 0
    .protocol 1 1 1
  .operation Append write
    .protocol 0 0 0
    .protocol 1 1 1
    .param array 1 { u8*1 @0 }
    .result value u64
  .operation Read read
    .protocol 0 0 1
    .protocol 1 1 0
    .result array 1 { u8*1 @0 }
  .operation Close write
    .protocol 1 closed 0
  .operation Pass write
    .protocol 0 0 0
    .protocol 1 1 1
    .param value handle lend self
    .param value handle give self
    .param value handle give self
    .param value bool
    .result array 8 { handle give self*1 @0 }
"""

# Each operation of the keeper, and its values.
KEEPER_OPERATIONS = (
  ("Lend", "    .param value handle lend 0\n    .param value handle lend 2\n    .param value u64\n"),
  ("Give", "    .param value handle give 0\n    .param value handle give 2\n    .param value u64\n"),
  ("Back", "    .param value u64\n    .result array 8 { handle give 2*1 @0 }\n"),
)
# The calls the component can make, a function for each: its name, the interface's place in the text, the operation, and
# what goes in the slots from the handle on. A letter is a parameter of the function, and one letter twice is one
# parameter; a number is itself, and those from 65536 are addresses in the memory. The time to wait is 1000.
INSTANCE_CALLS = (
  ("Use", 0, 0, "a"),
  ("Burn", 0, 1, "a"),
  ("Open", 2, 0, "a 1000"),
  ("Append", 2, 1, "a 1000 65544 2 65600"),
  ("Read", 2, 2, "a 1000 65608 8 65616"),
  ("Close", 2, 3, "a 1000"),
  ("Pass", 2, 4, "a 1000 b c d 1 65624 1 65632"),
  ("PassAny", 2, 4, "a b c d e f g h i"),
  ("Lend", 6, 0, "6 a b c"),
  ("Give", 6, 1, "6 a b 1"),
  ("GiveAny", 6, 1, "a b c d"),
  ("Back", 6, 2, "6 a 65640 1 65648"),
)
JOURNAL_PLACE = 2
INSTANCE_SEED_STRINGS = 64
INSTANCE_SEED_BYTES = 256

# Programs for that component that random bytes seldom make: the calls member 0 makes, by the names of INSTANCE_CALLS and
# with their parameters, each with how the calls that come out are answered, a detail beside the outcome where it needs one.
# "again" is the call before it asked for
# again, and "serve" and "ask" are calls from outside of the operations it exports, with the bytes the target makes the
# values from. Handles 1 and 2 are the tokens, 3 to 5 the journals, and those that arrive are numbered from 7. In the
# bytes of a call from outside, a handle is 0 0 1: in its first state, and leading outside.
DONE, NOT_CONFIRMED, NOT_COMMITTED, BUSY, UNREACHABLE, REJECTED, TIMED_OUT, NEEDS_CHECKING = 1, 3, 6, 8, 9, 10, 13, 14
NEVER, STILL_UNKNOWN = (NOT_COMMITTED, 17), (NEEDS_CHECKING, 18)
ROOM, ROOM_COUNT = 0xDB, 0xDC  # what the target reads as the addresses 65624 and 65632
# How many bytes of the input the results of a call take, where it is more than the one every answer takes.
INSTANCE_RESULT_BYTES = {"Append": 2, "Read": 3, "Pass": 5, "PassAny": 5, "serve": 2, "ask": 2}
INSTANCE_SCRIPTS = (
  # What is unresolved allows only the same call again.
  (("Append", (3,), TIMED_OUT), ("Open", (3,)), ("Append", (4,), DONE), ("Append", (3,)), ("RetryAppend", (3,), NOT_CONFIRMED),
   ("again", (), UNREACHABLE), ("Close", (3,))),
  (("Append", (3,), UNREACHABLE), ("Append", (3,), NEEDS_CHECKING), ("RetryAppend", (3,))),
  # What became of it can then be asked for, and one of two answers frees the handle.
  (("Append", (3,), TIMED_OUT), ("LookUpAppend", (3,)), ("RetryAppend", (3,), NEEDS_CHECKING), ("LookUpClose", (3,)),
   ("LookUpAppend", (3,), STILL_UNKNOWN), ("LookUpAppend", (3,), UNREACHABLE), ("Append", (3,)), ("LookUpAppend", (3,), DONE),
   ("LookUpAppend", (3,)), ("Append", (3,), DONE)),
  (("Pass", (3, 3, 4, 5), NEEDS_CHECKING), ("LookUpPass", (3, 3, 4, 5), NOT_COMMITTED), ("Append", (4,)),
   ("LookUpPass", (3, 3, 4, 5), NEVER), ("Append", (4,), DONE), ("Pass", (3, 3, 4, 5), DONE)),
  (("Open", (3,), TIMED_OUT), ("RetryClose", (3,)), ("RetryOpen", (3,), DONE)),
  (("PassAny", (3, 1, 3, 4, 5, 1, ROOM, 1, ROOM_COUNT), TIMED_OUT), ("RetryPassAny", (3, 1, 3, 4, 5, 0, ROOM, 1, ROOM_COUNT)),
   ("RetryPassAny", (3, 1, 3, 4, 5, 1, ROOM, 1, ROOM_COUNT), DONE)),
  # A handle that goes with an unresolved write is held by it, and gone or back when that is settled.
  (("Pass", (3, 3, 4, 5), TIMED_OUT), ("Append", (4,)), ("RetryPass", (3, 3, 5, 4)), ("RetryPass", (3, 3, 4, 5), TIMED_OUT),
   ("again", (), DONE), ("Append", (4,)), ("Append", (7,), TIMED_OUT), ("RetryAppend", (7,), REJECTED)),
  (("Append", (4,), TIMED_OUT), ("Pass", (3, 3, 4, 5)), ("RetryAppend", (4,), DONE), ("Pass", (3, 3, 4, 5), DONE)),
  # What may be given, and what becomes of it.
  (("Pass", (3, 4, 4, 5)), ("Pass", (3, 3, 4, 4)), ("Pass", (3, 3, 4, 5), BUSY), ("Pass", (3, 3, 4, 5), DONE), ("Open", (7,), DONE),
   ("Close", (7,), DONE), ("Open", (7,))),
  (("Open", (3,), DONE), ("Close", (3,), TIMED_OUT), ("RetryClose", (3,), DONE), ("Append", (3,))),
  (("Burn", (1,), DONE), ("Use", (1,)), ("Use", (2,), REJECTED), ("Read", (3,), TIMED_OUT), ("Read", (3,), DONE)),
  # Across the fused link: a handle that is kept and given back, and one that is only lent.
  (("Give", (2, 3)), ("Append", (3,)), ("Back", (0,)), ("Append", (7,), TIMED_OUT), ("Give", (1, 7))),
  (("Lend", (2, 3, 0), DONE), ("Lend", (1, 4, 2), TIMED_OUT), ("Append", (4,)), ("RetryAppend", (4,), DONE)),
  (("Lend", (1, 4, 4)), ("Append", (4,), DONE)),
  # From outside: what was lent is gone after the call, and is not given back; and a write was sent before a fault.
  (("serve", (2, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0xD0), DONE), ("Append", (7,)), ("Append", (8,))),
  (("serve", (5, 1, 0, 0, 1, 1, 0, 0, 1, 1, 0, 0, 0xD0)), ("Append", (8,))),
  (("ask", (2, 0, 0, 0, 0xD0), DONE, DONE),),
)


def instance_seed_text():
  """INSTANCE_SEED_TEXT, with the functions of INSTANCE_CALLS, and for a call of a journal one more that asks for it
  again. An operation is written as its number, because the text has interfaces of one name."""
  def keeper(is_exported):
    return "".join(f"  .operation {name} write\n{values}" + (f"    .export {name}\n" if is_exported else "")
                   for name, values in KEEPER_OPERATIONS)

  def function(name, instruction, place, operation, slots):
    parameters = sorted({slot for slot in slots if slot.isalpha()})
    first = len(parameters)
    moves = "".join(f"    mov s{first + 1 + index}, s{parameters.index(slot)}\n" if slot.isalpha() else
                    f"    const32 s{first + 1 + index}, {slot}\n" for index, slot in enumerate(slots))
    return (f".function {name} returns params {first} slots {first + 1 + len(slots)}\n{moves}"
            f"    {instruction} s{first}, {place * 65536 + operation}\n    ret s{first}\n.end\n")

  text = INSTANCE_SEED_TEXT.format(journal=JOURNAL_OPERATIONS, keeper_export=keeper(True), keeper_import=keeper(False),
                                   open=JOURNAL_PLACE * 65536, append=JOURNAL_PLACE * 65536 + 1, pass_on=JOURNAL_PLACE * 65536 + 4)
  for name, place, operation, slots in INSTANCE_CALLS:
    text += function(f"Call{name}", "calli", place, operation, slots.split())
    if place == JOURNAL_PLACE:
      text += function(f"Retry{name}", "retryi", place, operation, slots.split())
      text += function(f"LookUp{name}", "lookupi", place, operation, slots.split())
  return text


def script_bytes(script):
  """One of INSTANCE_SCRIPTS as Fuzz/InstanceFuzz reads it: how many steps the second instance runs at a time, then for
  each import of the two members where it leads (0 inside when the other member exports it), then the calls. After a call
  that comes out follow the time it is, the outcome and the detail, and for *done* the results: one of everything."""
  names = re.findall(r"^\.function (\w+)", instance_seed_text(), re.MULTILINE)
  import_count = 6
  program = bytearray([0] + [0] * import_count * 2)
  called = ""
  for name, parameters, *outcomes in script:
    if name == "again":
      program += bytes([3])
    elif name in ("serve", "ask"):
      program += bytes([0, 0, 1, 0 if name == "serve" else 1, *parameters])
    else:
      program += bytes([6, 0, names.index(name if name.startswith(("Retry", "LookUp")) else f"Call{name}") + 1, *parameters])
    called = called if name == "again" else name.removeprefix("Retry").removeprefix("LookUp")
    for outcome in outcomes:
      outcome, detail = outcome if isinstance(outcome, tuple) else (outcome, 0)
      program += bytes([0, outcome, detail]) + bytes([1] * INSTANCE_RESULT_BYTES.get(called, 1) if outcome == DONE else [0])
  return bytes(program)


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


def assemble(pasm, name, content, seeds):
  """A P-code text, assembled by Pasm as a component in `seeds`."""
  text = seeds / f"{name}.pasm"
  text.write_text(content, encoding="utf-8", newline="\n")
  component = seeds / f"{name}.component"
  try:
    result = subprocess.run([str(pasm), "assemble", str(text), str(component)], capture_output=True, text=True,
                            timeout=COMPILE_SECONDS_MAX, check=False)
  except (OSError, subprocess.TimeoutExpired) as error:
    print(f"RunFuzz: Pasm did not run: {error}", file=sys.stderr)
    return False
  text.unlink()
  if result.returncode != 0 or not component.is_file():
    print(f"RunFuzz: Pasm refused {name} (exit {result.returncode}):\n{result.stderr.strip()}", file=sys.stderr)
    return False
  print(f"RunFuzz: {name} assembled by Pasm")
  return True


def compiled_components(arguments):
  """The seed components, made once a run into the work directory; None when ncc or Pasm failed."""
  if arguments.components is None:
    directory = arguments.work / "Components"
    shutil.rmtree(directory, ignore_errors=True)
    directory.mkdir(parents=True)
    made = compile_compiler_tests(arguments.ncc, directory) and assemble(arguments.pasm, "SeedText", SEED_TEXT, directory)
    arguments.components = sorted(directory.glob("*.component")) if made else []
  return arguments.components or None


def copy_components(arguments, seeds):
  components = compiled_components(arguments)
  if components is None:
    return False
  for component in components:
    shutil.copy(component, seeds / component.name)
  return True


def copy_names(arguments, seeds):
  """The objects of names and source lines that ncc wrote beside the seed components."""
  components = compiled_components(arguments)
  if components is None:
    return False
  written = [path for path in (component.with_suffix(".names") for component in components) if path.is_file()]
  for names in written:
    shutil.copy(names, seeds / names.name)
  print(f"RunFuzz: {len(written)} objects of names and source lines written by ncc")
  return bool(written)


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


def make_programs(arguments, seeds):
  """The component of instance_seed_text with what is done to it, as Fuzz/InstanceFuzz reads an input: the component's
  size in four bytes, the component, and bytes. The bytes are the scripts, and others made up from a fixed start, so that
  every run has the same ones; the target reads almost any of them as calls and answers that make sense."""
  directory = arguments.work / "InstanceComponent"
  shutil.rmtree(directory, ignore_errors=True)
  directory.mkdir(parents=True)
  if not assemble(arguments.pasm, "InstanceSeed", instance_seed_text(), directory):
    return False
  component = (directory / "InstanceSeed.component").read_bytes()
  made_up = random.Random(INSTANCE_SEED_STRINGS)
  programs = [script_bytes(script) for script in INSTANCE_SCRIPTS]
  programs += [made_up.randbytes(INSTANCE_SEED_BYTES) for _ in range(INSTANCE_SEED_STRINGS)]
  for index, program in enumerate(programs):
    (seeds / f"{index:04}.program").write_bytes(len(component).to_bytes(4, "little") + component + program)
  print(f"RunFuzz: {len(programs)} programs made from a component of {len(component)} bytes")
  return True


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


def write_sync_samples(_, seeds):
  if SyncSamples.OUTPUT.read_text(encoding="utf-8") != SyncSamples.header():
    print("RunFuzz: the known answers of sync are out of date; run Build/SyncSamples.py", file=sys.stderr)
    return False
  samples = SyncSamples.samples()
  for sample, is_answer, data in samples:
    (seeds / f"{sample}.message").write_bytes(SyncSamples.fuzz_seed(is_answer, data))
  print(f"RunFuzz: {len(samples)} samples of what object stores say to each other written")
  return True


def write_runtime_records(_arguments, seeds):
  """The runtime service's stored records, as RuntimeServiceCore/RuntimeRecords.cpp writes them.

  Tests/RuntimeServiceCoreTests/RecordTests.cpp holds the same bytes and fails when the writer makes others, so these
  can't fall behind the layout unseen. The first byte says which reader a seed is for.
  """
  records = {
    "Activation": b"\0" + bytes.fromhex(
    "0100010a010000000000000000000000000000000000000000000000000000000000010b0100000000000000000000000000"
    "00000000000000000000000000000000010300000000000000020000000c0100000000000000000000000000000000000000"
    "00000000000000000000010c0200000000000000000000000000000000000000000000000000000000000102000000000000"
    "00000000000d0100000000000000000000000000000000000000000000000000000000000101010200000000000000000000"
    "00000000000000000000000000000000000000010000b49376e2fa180002000000000000000d020000000000000000000000"
    "0000000000000000000000000000000000000100000000000000000001080e0000000101000000000103000000010203"
    "0000b49376e2fa18"
    ),
    "KeptIntent": b"\0" + bytes.fromhex(
    "01000202010000000000000000000000000000000000000000000000000000000000010a0200000000000000000000000000"
    "0000000000000000000000000000000001070000000000000000943577000000000202000000000000000000000000000000"
    "0000000000000000000000000000010109010000000000000000000000000000000000000000000000000000000000010109"
    "0200000000000000000000000000000000000000000000000000000000000103020000000000000000000000000000000000"
    "0000000000000000000000000101000000080000000500000000000000010102000000000000000000000000000000000000"
    "000000000000000000000001010000b49376e2fa18020e0e000000"
    ),
    "Answer": b"\1" + bytes.fromhex(
    "010001000000000103000000010203"
    ),
  }
  for name, record in records.items():
    (seeds / f"{name}.record").write_bytes(record)
    (seeds / f"{name}Cut.record").write_bytes(record[: len(record) // 2])
  print(f"RunFuzz: {2 * len(records)} runtime records written")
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
  """Byte stores as Platform/StoreLog.h frames them, and what a crash or a bad disk makes of one. The first byte of each
  says what its first pages are (Fuzz/StoreFuzz/StoreFuzz.cpp)."""
  def framed(record):
    length = len(record).to_bytes(4, "little")
    return length + crc32c(length + record).to_bytes(4, "little") + record

  def mark(end, count):
    said = end.to_bytes(8, "little") + count.to_bytes(8, "little")
    return said + crc32c(said).to_bytes(4, "little")

  as_it_is, with_pages, with_mark, with_true_mark, with_removal = (bytes([asked]) for asked in (0, 1, 3, 5, 9))
  records = b"".join(framed(record) for record in [b"", b"a", b"a record of some length", bytes(64), bytes(range(256))])
  start = 4 * 4096
  stores = {
    "Empty": with_pages,
    "One": with_pages + framed(b"one"),
    "OneDurable": with_true_mark + framed(b"one"),
    "OneDurableDamaged": with_true_mark + framed(b"one")[:-1] + b"x",
    "Whole": with_pages + records,
    "WholeDurable": with_mark + mark(start + len(records), 5) + records,
    "DurableTooFar": with_mark + mark(start + len(records) + 1, 5) + records,
    "Torn": with_pages + records[:-3],
    "TornHeader": with_pages + records + framed(b"next")[:5],
    "Zeros": with_pages + records + bytes(32),
    "Removed": with_removal + records,
    "BarelyBegun": as_it_is + b"NCSTORE",
    "OtherVersion": as_it_is + b"NCSTORE\0" + (1).to_bytes(4, "little") + bytes(4) + records,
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
  # A security key's signature is no record of the encodings, so its seeds are here: over a hash of zeros, for a name whose
  # hash is zeros, without extensions and with one (ADR-104).
  client_data = b'{"type":"webauthn.get","challenge":"' + b"A" * 43 + b'","origin":"o","crossOrigin":false}'
  record = EncodingSamples.RECORDS.index("SecurityKeySignature")
  for name, flags, extensions in (("Plain", 0x05, b""), ("Extended", 0x85, b"\xa1\x61x\x01")):
    authenticator_data = bytes(32) + bytes([flags]) + bytes(4) + extensions
    signature = b"\x01" * 64 + len(authenticator_data).to_bytes(4, "little") + authenticator_data + client_data
    (seeds / f"SecurityKeySignature{name}.record").write_bytes(bytes([record]) + signature)
  # The same entry reads what a security key gives in forms of its own (ADR-146): a signature in DER, whose r has the sign's
  # zero and whose s is short, and a new credential, whose key is the curve's base point.
  base_x = bytes.fromhex("6b17d1f2e12c4247f8bce6e563a440f277037d812deb33a0f4a13945d898c296")
  base_y = bytes.fromhex("4fe342e2fe1a7f9b8ee7eb4a7c0f9e162bce33576b315ececbb6406837bf51f5")
  cose_key = bytes.fromhex("a5010203262001215820") + base_x + bytes.fromhex("225820") + base_y
  answers = {"SignatureInDer": b"\x30\x26\x02\x21\x00" + b"\xff" * 32 + b"\x02\x01\x01"}
  for name, flags, extensions in (("Plain", 0x45, b""), ("WithSecret", 0xC5, b"\xa1\x6bhmac-secret\xf5")):
    answers[f"NewCredential{name}"] = (bytes(32) + bytes([flags]) + bytes(4) + bytes(16) + (16).to_bytes(2, "big") + b"i" * 16
                                       + cose_key + extensions)
  for name, answer in answers.items():
    (seeds / f"SecurityKey{name}.record").write_bytes(bytes([record]) + answer)
  # The records between the broker and SecurityKey have one size each, and room that is zero.
  def room(value, size, size_bytes=1):
    return len(value).to_bytes(size_bytes, "little") + value.ljust(size, b"\0")
  answer = b"\x01\0\x01" + room(b"i" * 16, 255) + room(b"a" * 37, 1024, 2) + room(b"s" * 70, 72) + room(b"k" * 32, 32)
  asks = {
    "Make": b"\x01\0\x01\x03\x01" + b"o" * 32 + bytes(32) + b"\0" + bytes(8 * 256),
    "Sign": b"\x01\0\x02\x01\0" + b"h" * 32 + bytes(32) + b"\x01" + room(b"i" * 16, 255) + bytes(7 * 256),
    "Secret": b"\x01\0\x03\x02\x01" + b"s" * 32 + b"f" * 32 + b"\x01" + room(b"i" * 16, 255) + bytes(7 * 256),
  }
  for name, ask in asks.items():
    (seeds / f"SecurityKeyAsk{name}.record").write_bytes(bytes([EncodingSamples.RECORDS.index("SecurityKeyAsk")]) + ask)
  (seeds / "SecurityKeyAnswer.record").write_bytes(bytes([EncodingSamples.RECORDS.index("SecurityKeyAnswer")]) + answer)
  print(f"RunFuzz: {len(samples)} samples of the canonical encodings, two security key signatures and {len(answers)} other "
        "answers of a security key written")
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


def gate_scripts(_arguments, seeds):
  """Scripts for GateFuzz, in the steps of Fuzz/GateFuzz/GateFuzz.cpp."""
  knock, cookie, hello, reply, finish, sealed, seek, here = range(8)

  def made(step, address, kind, number, other=0, index=0, count=1):
    return bytes([step, address, kind, number, other, index, count])

  def arrives(*arguments):
    return made(1, *arguments)

  def sent(*arguments):
    return made(2, *arguments)

  hello_whole = arrives(2, knock, 1) + arrives(2, hello, 1, 0, 1, 2) + arrives(2, hello, 1, 0, 0, 2)
  datagram = b"\x01\x00\x06" + (1).to_bytes(8, "little") + bytes(9 + 20)
  scripts = {
    "Hello": hello_whole + sent(2, reply, 1, 5) + arrives(2, finish, 5) + arrives(2, sealed, 5),
    "HelloTwice": hello_whole + hello_whole,
    "StaleHello": arrives(2, knock, 1) + bytes([3, 90]) + arrives(2, hello, 1, 0, 0, 2) + arrives(2, hello, 1, 0, 0, 2),
    "StolenCookie": arrives(2, knock, 1) + arrives(3, hello, 1),
    "Starting": sent(3, knock, 1) + arrives(3, cookie, 1) + sent(3, hello, 1, 0, 0, 2) + arrives(3, reply, 1, 9),
    "LongReply": sent(3, knock, 1) + b"".join(arrives(3, reply, 1, 9, index, 32) for index in reversed(range(32))),
    "LongFinish": sent(2, reply, 1, 5) + b"".join(arrives(2, finish, 5, 0, index, 32) for index in range(32)),
    "Forgotten": arrives(2, knock, 1) + arrives(2, hello, 1, 0, 0, 2) + bytes([3, 6]) + arrives(2, hello, 1, 0, 1, 2),
    "NotAsked": arrives(3, cookie, 1) + arrives(3, reply, 1, 9) + arrives(3, finish, 1),
    "ManyBegun": sent(3, knock, 1) + b"".join(arrives(3, reply, 1, other, 0, 32) for other in range(1, 32)),
    "Bytes": bytes([0, 2]) + u16(len(datagram)) + datagram,
    # A place: step 4, then wait, ask or leave, the place and the asking's number less one.
    "Waiting": bytes([4, 0, 2, 0]) + arrives(2, seek, 1, 2) + arrives(2, seek, 1, 3) + bytes([3, 200, 3, 200]) + arrives(2, seek, 1, 2),
    "Asking": bytes([4, 1, 2, 0]) + arrives(2, here, 1, 2) + arrives(2, here, 1, 2) + arrives(4, here, 1, 2) + arrives(6, here, 2, 2)
    + bytes([3, 1, 4, 2, 0, 0]) + arrives(8, here, 1, 2),
    "ManyAnswer": bytes([4, 1, 1, 2]) + b"".join(arrives(address, here, 3, 1) for address in range(2, 20, 2)),
  }
  for name, script in scripts.items():
    (seeds / f"{name}.script").write_bytes(script)
  return True


def write_drawing_samples(_, seeds):
  if DrawingSamples.OUTPUT.read_text(encoding="utf-8") != DrawingSamples.header():
    print("RunFuzz: DrawingTests' known answers are out of date; run Build/DrawingSamples.py", file=sys.stderr)
    return False
  lists = DrawingSamples.fuzz_seeds()
  for sample, data in lists:
    (seeds / f"{sample}.list").write_bytes(data)
  print(f"RunFuzz: {len(lists)} lists of what to draw written")
  return True


def write_font_samples(_, seeds):
  if FontSamples.OUTPUT.read_text(encoding="utf-8") != FontSamples.header():
    print("RunFuzz: DrawingTests' font files are out of date; run Build/FontSamples.py", file=sys.stderr)
    return False
  files = FontSamples.samples()
  for sample, data in files:
    (seeds / f"{sample}.ttf").write_bytes(data)
  print(f"RunFuzz: {len(files)} small font files written")
  return True


def write_packages(arguments, seeds):
  """Packages as AppPackage/PackageFile.h describes them, of one component and of two that are linked."""
  samples = EncodingSamples
  listed, sized, u8, u32, u64 = samples.listed, samples.sized, samples.u8, samples.u32, samples.u64
  kind_component = 7  # Crypto/HashKind.h

  def package(interfaces, links, files):
    components = [(samples.hash_of(kind_component, data), listed(shapes), data) for shapes, data in zip(interfaces, files)]
    described = [shapes + listed([u32(1) + number + listed([]) + u64(4096) + u64(64)]) for number, shapes, _ in components]
    manifest = samples.VERSION + sized(b"A") + samples.name(0x41) + samples.optional(None) + u64(1) + listed(described) \
      + listed(links)
    publication = samples.VERSION + sized(manifest) + samples.optional(None) + listed([u64(len(data)) for data in files])
    return u32(0x5041434E) + u32(len(publication)) + publication + b"".join(files)

  # Components stand in a manifest in the order of their hashes.
  first, second = sorted((b"first", b"second"), key=lambda data: samples.hash_of(kind_component, data))
  shape = samples.name(0x42) + u8(2) + listed([u8(1)])
  packages = {
    "One": package([[]], [], [b"component"]),
    "Two": package([[u8(1) + shape], [u8(2) + shape]], [u32(0) + samples.name(0x42) + u32(1) + u8(2)], [first, second]),
  }
  for name, data in packages.items():
    (seeds / f"{name}.package").write_bytes(b"\0" + data)
  components = compiled_components(arguments)
  if components is None:
    return False
  for component in components:
    (seeds / f"{component.stem}.packed").write_bytes(b"\1" + component.read_bytes())
  return True


# Target name -> how its seeds are made, from the arguments.
SEED_MAKERS = {
  "CallValuesFuzz": make_calls,
  "ComponentFuzz": copy_components,
  "DescriptionFuzz": cut_descriptions,
  "NamesFuzz": copy_names,
  "PrinterFuzz": copy_components,
  "StoreFuzz": write_stores,
  "GateFuzz": gate_scripts,
  "IpcFuzz": ipc_scripts,
  "EncodingFuzz": write_encoding_samples,
  "ServiceCallsFuzz": write_service_call_samples,
  "SyncFuzz": write_sync_samples,
  "MergeFuzz": write_merge_contents,
  "InstanceFuzz": make_programs,
  "RuntimeRecordsFuzz": write_runtime_records,
  "DrawingFuzz": write_drawing_samples,
  "FontFuzz": write_font_samples,
  "PackageFuzz": write_packages,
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
