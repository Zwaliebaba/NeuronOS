#!/usr/bin/env python3
"""Build/FontSamples.py: a writer of small font files, from the tables of OpenType 1.9 (ADR-130).

It shares no code with Drawing/FontFile, and the letters are made up here: nothing in them comes from a font. It has two
uses, as Build/DrawingSamples.py has for the lists:

  the known answers   Tests/DrawingTests/FontSamples.h holds the files, and DrawingTests says what has to be read from
                      them.
  the fuzzer's seeds  RunFuzz.py gives every file to FontFuzz, so no seed is committed (ADR-022).

  python Build/FontSamples.py            writes Tests/DrawingTests/FontSamples.h
  python Build/FontSamples.py --check    fails when the committed header is not what this would write

Nothing beyond the Python standard library.
"""
import argparse
import sys

from EncodingSamples import ROOT, constant, hex_lines

OUTPUT = ROOT / "Tests" / "DrawingTests" / "FontSamples.h"

ON_CURVE, X_IS_BYTE, Y_IS_BYTE, REPEATS, X_IS_SAME, Y_IS_SAME = (1 << bit for bit in range(6))
ARE_WORDS, ARE_OFFSETS, HAS_MORE = 1 << 0, 1 << 1, 1 << 5


def u16(value):
  return value.to_bytes(2, "big")


def i16(value):
  return value.to_bytes(2, "big", signed=True)


def u32(value):
  return value.to_bytes(4, "big")


def coordinate(step, is_byte, is_same):
  """What a flag says of a step, and the bytes that go with it."""
  if step == 0:
    return is_same, b""
  if abs(step) < 256:
    return is_byte | (is_same if step > 0 else 0), bytes([abs(step)])
  return 0, i16(step)


def simple(*contours):
  """A glyph from contours of (x, y, whether it is on the curve)."""
  points = [point for contour in contours for point in contour]
  ends, count = b"", 0
  for contour in contours:
    count += len(contour)
    ends += u16(count - 1)
  flags, xs, ys, last = [], b"", b"", (0, 0)
  for x, y, is_corner in points:
    x_flag, x_bytes = coordinate(x - last[0], X_IS_BYTE, X_IS_SAME)
    y_flag, y_bytes = coordinate(y - last[1], Y_IS_BYTE, Y_IS_SAME)
    flags.append((ON_CURVE if is_corner else 0) | x_flag | y_flag)
    xs, ys, last = xs + x_bytes, ys + y_bytes, (x, y)
  packed, index = b"", 0
  while index < len(flags):
    more = 0
    while index + more + 1 < len(flags) and flags[index + more + 1] == flags[index]:
      more += 1
    packed += bytes([flags[index] | REPEATS, more]) if more else bytes([flags[index]])
    index += more + 1
  edges = [min(x for x, _, _ in points), min(y for _, y, _ in points), max(x for x, _, _ in points), max(y for _, y, _ in points)]
  hints = b"\0\0\0"  # which are skipped, whatever they say
  return i16(len(contours)) + b"".join(i16(edge) for edge in edges) + ends + u16(len(hints)) + hints + packed + xs + ys


def composed(*parts):
  """A glyph from others: (glyph, x, y)."""
  data = i16(-1) + bytes(8)
  for index, (glyph, x, y) in enumerate(parts):
    are_words = not (-128 <= x < 128 and -128 <= y < 128)
    flags = ARE_OFFSETS | (ARE_WORDS if are_words else 0) | (HAS_MORE if index + 1 < len(parts) else 0)
    offsets = i16(x) + i16(y) if are_words else x.to_bytes(1, "big", signed=True) + y.to_bytes(1, "big", signed=True)
    data += u16(flags) + u16(glyph) + offsets
  return data


def stretches(groups):
  """A cmap table of format 4 from (first, last, glyphs), with the glyphs of every other one in a list."""
  count = len(groups) + 1
  lasts = b"".join(u16(last) for _, last, _ in groups) + u16(0xFFFF)
  firsts = b"".join(u16(first) for first, _, _ in groups) + u16(0xFFFF)
  adds, onwards, listed = b"", b"", b""
  for index, (first, _, glyphs) in enumerate(groups):
    if index % 2 == 0:
      adds += u16((glyphs[0] - first) & 0xFFFF)
      onwards += u16(0)
    else:
      adds += u16(0)
      onwards += u16((count - index) * 2 + len(listed))
      listed += b"".join(u16(glyph) for glyph in glyphs)
  body = u16(count * 2) + bytes(6) + lasts + u16(0) + firsts + adds + u16(1) + onwards + u16(0) + listed
  return u16(4) + u16(6 + len(body)) + u16(0) + body


def groups_of_all(groups):
  """A cmap table of format 12."""
  data = b"".join(u32(first) + u32(last) + u32(glyphs[0]) for first, last, glyphs in groups)
  return u16(12) + u16(0) + u32(16 + len(data)) + u32(0) + u32(len(groups)) + data


def font(glyphs, advances, code_points, has_long_places):
  """A file. `code_points` are (platform, encoding, table). The advances end early when the last ones are alike."""
  outlines, places = b"", [0]
  for glyph in glyphs:
    outlines += glyph + bytes(-len(glyph) % 4)
    places.append(len(outlines))
  directory, at = b"", 4 + 8 * len(code_points)
  for platform, encoding, table in code_points:
    directory += u16(platform) + u16(encoding) + u32(at)
    at += len(table)
  tables = {
    "OS/2": bytes(26) + i16(50) + i16(260) + bytes(66),
    "cmap": u16(0) + u16(len(code_points)) + directory + b"".join(table for _, _, table in code_points),
    "glyf": outlines,
    "head": bytes(18) + u16(1000) + bytes(30) + u16(1 if has_long_places else 0) + u16(0),
    "hhea": u32(0x00010000) + i16(800) + i16(-200) + i16(90) + bytes(24) + u16(len(advances)),
    "hmtx": b"".join(u16(advance) + i16(0) for advance in advances) + i16(0) * (len(glyphs) - len(advances)),
    "loca": b"".join(u32(place) if has_long_places else u16(place // 2) for place in places),
    "maxp": u32(0x00010000) + u16(len(glyphs)) + bytes(26),
    "post": u32(0x00030000) + u32(0) + i16(-75) + i16(60) + bytes(20),
  }
  entries, data = b"", b""
  for tag, table in tables.items():
    entries += tag.encode("ascii") + u32(0) + u32(12 + 16 * len(tables) + len(data)) + u32(len(table))
    data += table + bytes(-len(table) % 4)
  return u32(0x00010000) + u16(len(tables)) + bytes(6) + entries + data


def samples():
  """(name, bytes), in the order of the header."""
  corner, bend = True, False
  missing = simple([(50, 0, corner), (50, 700, corner), (450, 700, corner), (450, 0, corner)])
  bar = simple([(100, 0, corner), (100, 700, corner), (180, 700, corner), (180, 0, corner)])
  # A dot with no corner at all, and a drop that begins at a bend.
  dot = simple([(0, 0, bend), (0, 101, bend), (101, 101, bend), (101, 0, bend)])
  drop = simple([(0, 300, bend), (0, 0, corner), (300, 0, bend), (300, 300, bend)], [(100, 100, corner), (200, 100, corner), (150, 200, corner)])
  letters = [missing, b"", bar, dot, drop, composed((2, 0, 0), (3, 90, -120)), composed((4, -300, 500), (3, 0, 0))]
  advances = [500, 250, 280, 310]
  small = [(0x20, 0x20, [1]), (0x41, 0x43, [2, 0, 4]), (0xE9, 0xEA, [5, 6])]
  wide = [(0x20, 0x21, [1]), (0x43, 0x44, [4]), (0x1F600, 0x1F600, [6])]
  return [
    ("SmallFont", font(letters, advances, [(3, 1, stretches(small))], False)),
    ("WideFont", font(letters, [600], [(0, 3, stretches(small)), (3, 10, groups_of_all(wide))], True)),
  ]


def header():
  parts = ["""// Tests/DrawingTests/FontSamples.h
//
// Written by Build/FontSamples.py, which makes the letters up and shares no code with Drawing/. Do not edit it by hand.
// Each font file is in hexadecimal.
#pragma once

#include <string_view>

namespace Neuron::DrawingTests
{

// clang-format off
"""]
  for sample, data in samples():
    parts.append(f"inline constexpr std::string_view SAMPLE_{constant(sample)} =\n{hex_lines(data)};\n")
  parts.append("""// clang-format on

} // namespace Neuron::DrawingTests
""")
  return "\n".join(parts)


def main():
  parser = argparse.ArgumentParser(description="Write the small font files that the reader is tested with.")
  parser.add_argument("--check", action="store_true", help="fail when the committed header is out of date")
  arguments = parser.parse_args()
  words = header()
  if arguments.check:
    if not OUTPUT.is_file() or OUTPUT.read_text(encoding="utf-8") != words:
      print(f"FontSamples: {OUTPUT.relative_to(ROOT)} is not what this script writes; run it again", file=sys.stderr)
      return 1
    return 0
  OUTPUT.write_text(words, encoding="utf-8", newline="\n")
  return 0


if __name__ == "__main__":
  sys.exit(main())
