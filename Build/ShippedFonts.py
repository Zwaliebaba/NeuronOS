#!/usr/bin/env python3
"""Build/ShippedFonts.py: writes the font files in Fonts/ into C++, which is how they get into Screen.exe (ADR-130).

The bytes are those of the file, eight to a number with the first one lowest, and nothing is left out or converted: the
license keeps the name Plex for files that nobody changed.

  python Build/ShippedFonts.py            writes ScreenCore/IBMPlex*.cpp
  python Build/ShippedFonts.py --check    fails when a committed file is not what this would write

Nothing beyond the Python standard library.
"""
import argparse
import hashlib
import sys

from EncodingSamples import ROOT

FONTS = ROOT / "Fonts"
OUTPUT = ROOT / "ScreenCore"
NUMBERS_PER_LINE = 6

# File -> its SHA-256, as downloaded from the tags that Fonts/README.md names.
KNOWN = {
  "IBMPlexSans-Regular": "b47ebd72b5ce53b60f909033ff84d6fc12358cc147e2981f8c321ad3f36246b6",
  "IBMPlexSans-Bold": "22f59d358e8b9b9fb38ac6ee26a7ea7263ffa1c89a9056c101acff5add91f5d6",
  "IBMPlexMono-Regular": "7c6fbddca4b700be918f5f6183d9bd4464fa427fe435f0b480d77fe2bb8c5a43",
  "IBMPlexMono-Bold": "74e5eedcfa4596497d34e19023cabdabd3a8c852b903007a5654a59591a72ffb",
}


def source(name, data):
  unit = name.replace("-", "")
  padded = data + bytes(-len(data) % 8)
  numbers = [f"0x{int.from_bytes(padded[at:at + 8], 'little'):016X}" for at in range(0, len(padded), 8)]
  lines = [", ".join(numbers[at:at + NUMBERS_PER_LINE]) for at in range(0, len(numbers), NUMBERS_PER_LINE)]
  body = ",\n  ".join(lines)
  return f"""// ScreenCore/{unit}.cpp
//
// Written by Build/ShippedFonts.py from Fonts/{name}.ttf. Do not edit it by hand.
// Copyright © 2017 IBM Corp. with Reserved Font Name "Plex". It is under the SIL Open Font License 1.1, whose text is
// in Fonts/LICENSE.txt.
#include "pch.h"
#include "ScreenCore/ShippedFonts.h"

namespace Neuron::ScreenCore
{{
namespace
{{

// clang-format off
constexpr std::uint64_t NUMBERS[] = {{
  {body}}};
// clang-format on

}} // namespace

FontBytes {unit}() noexcept
{{
  return {{.numbers = NUMBERS, .byteCount = {len(data)}}};
}}

}} // namespace Neuron::ScreenCore
"""


def main():
  parser = argparse.ArgumentParser(description="Write the shipped fonts into C++.")
  parser.add_argument("--check", action="store_true", help="fail when a committed file is out of date")
  arguments = parser.parse_args()
  for name, known in KNOWN.items():
    data = (FONTS / f"{name}.ttf").read_bytes()
    if hashlib.sha256(data).hexdigest() != known:
      print(f"ShippedFonts: Fonts/{name}.ttf is not the file that was downloaded", file=sys.stderr)
      return 1
    output = OUTPUT / f"{name.replace('-', '')}.cpp"
    words = source(name, data)
    if not arguments.check:
      output.write_text(words, encoding="utf-8", newline="\n")
    elif not output.is_file() or output.read_text(encoding="utf-8") != words:
      print(f"ShippedFonts: {output.relative_to(ROOT)} is not what this script writes; run it again", file=sys.stderr)
      return 1
  return 0


if __name__ == "__main__":
  sys.exit(main())
