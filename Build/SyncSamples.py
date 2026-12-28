#!/usr/bin/env python3
"""Build/SyncSamples.py: a second writer of what object stores say to each other, from the tables in ADR-062.

It is to those messages what Build/EncodingSamples.py is to the canonical encodings, whose helpers it uses, and it shares
no code with Sync/. Tests/SyncTests/SyncSamples.h holds one or more samples of every question and every answer as this
script writes them, and RunFuzz.py gives them all to SyncFuzz as its seeds.

A change to a message is made in Sync/, in ADR-062 and here, and the header is written again:

  python Build/SyncSamples.py            writes Tests/SyncTests/SyncSamples.h
  python Build/SyncSamples.py --check    fails when the committed header is not what this would write

Nothing beyond the Python standard library.
"""
import argparse
import sys

from EncodingSamples import ROOT, ZEROS, constant, hex_lines, link, listed, name, sized, u8, u16, u32, u64

OUTPUT = ROOT / "Tests" / "SyncTests" / "SyncSamples.h"

VERSION = u16(5)  # of these messages (ADR-130 made the second to the fifth)

NO = u8(0)
YES = u8(1)
KEY_EVENTS, CREDENTIALS = u8(1), u8(2)
MANIFEST, CHUNK, COMPONENT, EPOCH = u8(1), u8(2), u8(3), u8(4)
NOT_KNOWN, STOOD_LONG, NOT_LONG = u8(1), u8(2), u8(3)  # what a device says of a version it was asked about
A_CHANGE, A_KEY_EVENT, A_CALL = u8(1) + YES, u8(2) + YES, u8(5) + NO  # the kind in the link (ADR-129), and whether the item is given


def message(number, body=b""):
  return VERSION + u8(number) + body


def digest(count, fill):
  return u64(count) + (name(fill) if count else ZEROS)


def place(number, fill, count, mix):
  return u64(number) + name(fill) + digest(count, mix)


def questions():
  chain = name(0x11) + link(0, 0) + listed([place(9, 0x49, 8, 0x58), place(8, 0x48, 7, 0x57), place(7, 0x47, 7, 0x57),
                                             place(5, 0x45, 5, 0x55), place(1, 0x41, 1, 0x51)]) + listed([]) \
    + listed([u64(2) + u64(3), u64(5) + u64(5)])
  forked = name(0x14) + link(6, 0x66) + listed([place(6, 0x66, 6, 0x56)]) + listed([place(4, 0x64, 0, 0), place(7, 0x67, 2, 0x52)]) + listed([])
  return {
    "ListFromTheStart": message(1, KEY_EVENTS + u64(0)),
    "ListFurther": message(1, CREDENTIALS + u64(40) + name(0x28)),
    "FetchRecords": message(2, KEY_EVENTS + listed([name(0x22), name(0x21)])),
    "CompareNothing": message(3, digest(0, 0) + digest(0, 0) + listed([])),
    "CompareChains": message(3, digest(3, 0x33) + digest(2, 0x32) + listed([chain, forked])),
    "FetchChanges": message(4, listed([name(0x62), name(0x61)])),
    "FetchItems": message(5, listed([name(0x61) + MANIFEST + name(0x71) + u32(0), name(0x61) + CHUNK + name(0x81) + u32(4096),
                                     name(0x63) + COMPONENT + name(0x91) + u32(0), name(0x61) + EPOCH + name(0xA2) + u32(0)])),
    "AskStood": message(6, name(0x15) + listed([name(0x61), name(0x62), name(0x64)])),
  }


def answers():
  stretch = name(0x11) + link(7, 0x47) + listed([name(0x61) + A_CHANGE, name(0x21) + A_KEY_EVENT, name(0x99) + A_CALL]) \
    + sized(b"\x23\x24")
  first = name(0x14) + link(0, 0) + listed([name(0x62) + A_CHANGE]) + sized(b"\x25")
  return {
    "RecordsListed": message(1, u64(40) + listed([name(0x29), name(0x2A)]) + NO),
    "NoRecordsListed": message(1, u64(0) + listed([]) + YES),
    "RecordsFetched": message(2, listed([u8(1) + sized(b"\x31\x32") + sized(b"\x23"), u8(2) + sized(b"\x33") + sized(b""),
                                         u8(3) + sized(b"\x34") + sized(b"\x24"), u8(4) + sized(b"\x35") + sized(b"\x26")])),
    "ChainsCompared": message(3, listed([stretch, first]) + NO),
    "NothingCompared": message(3, listed([]) + YES),
    "ChangesFetched": message(4, listed([sized(b"\x41\x42"), sized(b"\x43")]) + listed([])),
    "ChangesThatEndedLongVersions": message(4, listed([sized(b"\x41\x42"), sized(b"\x43")]) + listed([name(0x65)])),
    "ItemsFetched": message(5, listed([name(0x61) + MANIFEST + name(0x71) + u32(3) + u32(0) + sized(b"\x51\x52\x53"),
                                       name(0x61) + CHUNK + name(0x81) + u32(8192) + u32(4096) + sized(b"\x54\x55")]) + listed([])
                            + listed([]) + listed([])),
    "ItemsGivenUp": message(5, listed([]) + listed([name(0x63) + name(0x69), name(0x64) + name(0x69)]) + listed([]) + listed([])),
    "ItemsOfLongVersions": message(5, listed([]) + listed([]) + listed([name(0x61), name(0x62)]) + listed([])),
    "ItemsNotInTheBackup": message(5, listed([]) + listed([]) + listed([]) + listed([name(0x63), name(0x65)])),
    "NoItemsFetched": message(5, listed([]) + listed([]) + listed([]) + listed([])),
    "StoodAnswered": message(6, listed([NOT_LONG, STOOD_LONG, NOT_KNOWN])),
  }


def samples():
  """Every sample: (its name, whether it is an answer, its bytes)."""
  return [(sample, False, data) for sample, data in questions().items()] + \
    [(sample, True, data) for sample, data in answers().items()]


def fuzz_seed(is_answer, data):
  """An input of Fuzz/SyncFuzz/SyncFuzz.cpp: its first byte says which reader the rest is for."""
  return bytes([1 if is_answer else 0]) + data


def header():
  parts = ["""// Tests/SyncTests/SyncSamples.h
//
// Written by Build/SyncSamples.py, which is a second writer of what object stores say to each other and shares no code
// with Sync/. Do not edit it by hand. Each question and each answer is in hexadecimal.
#pragma once

#include <array>
#include <string_view>

namespace Neuron::SyncTests
{

// clang-format off
"""]
  listings = {False: [], True: []}
  for sample, is_answer, data in samples():
    parts.append(f"inline constexpr std::string_view SAMPLE_{constant(sample)} =\n{hex_lines(data)};\n")
    listings[is_answer].append(f"SAMPLE_{constant(sample)}")
  parts.append("// Every sample of a kind, for the tests that hold of all of them.\n")
  for is_answer, title in ((False, "REQUEST"), (True, "ANSWER")):
    listing = ",\n".join(f"  {sample}" for sample in listings[is_answer])
    parts.append(f"inline constexpr std::array {title}_SAMPLES{{\n{listing}}};\n")
  parts.append("""// clang-format on

} // namespace Neuron::SyncTests
""")
  return "\n".join(parts)


def main():
  parser = argparse.ArgumentParser(description="Write the known answers of the messages between object stores.")
  parser.add_argument("--check", action="store_true", help="fail when the committed header is out of date")
  arguments = parser.parse_args()
  text = header()
  if arguments.check:
    if not OUTPUT.is_file() or OUTPUT.read_text(encoding="utf-8") != text:
      print(f"SyncSamples: {OUTPUT.relative_to(ROOT)} is not what this script writes; run it again", file=sys.stderr)
      return 1
    return 0
  OUTPUT.write_text(text, encoding="utf-8", newline="\n")
  return 0


if __name__ == "__main__":
  sys.exit(main())
