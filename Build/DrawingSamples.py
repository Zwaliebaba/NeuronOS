#!/usr/bin/env python3
"""Build/DrawingSamples.py: a second writer of the list a view hands over to be drawn, from the tables in ADR-120.

It shares no code with Drawing/, and has two uses, as Build/EncodingSamples.py has for the canonical encodings:

  the known answers   Tests/DrawingTests/Samples.h holds the samples as this script writes them. DrawingTests builds the
                      same lists in C++ and must get the same bytes.
  the fuzzer's seeds  RunFuzz.py gives every sample to DrawingFuzz, so no seed is committed (ADR-022).

  python Build/DrawingSamples.py            writes Tests/DrawingTests/Samples.h
  python Build/DrawingSamples.py --check    fails when the committed header is not what this would write

Nothing beyond the Python standard library.
"""
import argparse
import sys

from EncodingSamples import ROOT, constant, hex_lines, u32

OUTPUT = ROOT / "Tests" / "DrawingTests" / "Samples.h"

VERSION = 1
BEGIN_ITEM, END_ITEM, FILL_RECTANGLE, DRAW_BORDER, FILL_PATH, STROKE_PATH, TEXT_BLOCK = range(1, 8)
ROLE_NONE, ROLE_DECORATION, ROLE_WINDOW = 0, 1, 2
ROLE_HEADING, ROLE_BUTTON, ROLE_TEXT_FIELD, ROLE_SLIDER = 5, 8, 13, 14
FOCUSABLE, FOCUSED, ACTIONABLE, CLIPS = 1 << 1, 1 << 2, 1 << 3, 1 << 15
LINE, QUADRATIC, CUBIC = 1, 2, 3
UNIT = 64
INK, PAPER, BLUE, RED_GLASS = 0xFF102030, 0xFFFFFFFF, 0xFF2050E0, 0x80E02020


def i32(value):
  return value.to_bytes(4, "little", signed=True)


def text(value):
  data = value.encode("utf-8")
  return u32(len(data)) + data + bytes(-len(data) % 4)


def point(x, y):
  """A point given in units."""
  return i32(x * UNIT) + i32(y * UNIT)


def box(x, y, width, height):
  return point(x, y) + point(width, height)


def described(name=None, value=None, help_text=None, language=None, labeled_by=0, level=0, position=0, set_size=0, extent=None,
              content_width=0, content_height=0):
  """What an item says of itself: a bit for each part that is there, and then the parts in the order of their bits."""
  parts = [None if part is None else text(part) for part in (name, value, help_text, language)]
  parts += [u32(number) if number else None for number in (labeled_by, level, position, set_size)]
  parts.append(None if extent is None else b"".join(i32(number) for number in extent))
  parts += [u32(number) if number else None for number in (content_width, content_height)]
  said = sum(1 << bit for bit, part in enumerate(parts) if part is not None)
  return u32(said) + b"".join(part for part in parts if part is not None)


def item(number, role, states, place, inside, scroll=(0, 0), description=None):
  begin = u32(BEGIN_ITEM) + u32(number) + u32(role) + u32(states) + place + point(*scroll)
  return begin + (description or described()) + b"".join(inside) + u32(END_ITEM)


def fill(place, radius, color):
  return u32(FILL_RECTANGLE) + place + i32(radius * UNIT) + u32(color)


def border(place, radius, width, color):
  return u32(DRAW_BORDER) + place + i32(radius * UNIT) + i32(width * UNIT) + u32(color)


def contour(start, segments, closed=True):
  data = point(*start) + u32(1 if closed else 0) + u32(len(segments))
  for kind, *points in segments:
    data += u32(kind) + b"".join(point(*each) for each in points)
  return data


def path(*contours):
  return u32(len(contours)) + b"".join(contours)


def fill_path(color, shape):
  return u32(FILL_PATH) + u32(color) + shape


def stroke_path(width, color, shape):
  return u32(STROKE_PATH) + i32(width * UNIT) + u32(color) + shape


def run(words, size=10, color=INK, family=1, weight=400, slant=1, decorations=0):
  return u32(family) + u32(weight) + u32(slant) + u32(size * UNIT) + u32(color) + u32(decorations) + text(words)


def text_block(origin, width, runs, alignment=1, wrap=1, overflow=1, lines_max=0, line_height=0, selection=None):
  data = u32(TEXT_BLOCK) + point(*origin) + i32(width * UNIT) + u32(alignment) + u32(wrap) + u32(overflow) + u32(lines_max)
  data += u32(line_height * UNIT)
  data += u32(0) if selection is None else u32(1) + b"".join(u32(number) for number in selection)
  return data + u32(len(runs)) + b"".join(runs)


def draw_list(*items):
  return u32(VERSION) + b"".join(items)


def samples():
  """(name, bytes), in the order of the header."""
  everything = draw_list(
    item(1, ROLE_WINDOW, 0, box(0, 0, 120, 90), [
      fill(box(0, 0, 120, 90), 0, PAPER),
      item(2, ROLE_HEADING, 0, box(4, 2, 100, 16), [
        text_block((0, 0), 100, [run("Hello ", 12), run("one", 12, BLUE, weight=700, decorations=1)]),
      ], description=described(level=1)),
      item(3, ROLE_TEXT_FIELD, FOCUSABLE | FOCUSED | CLIPS, box(4, 20, 60, 30), [
        text_block((2, 1), 56, [run("oh hello hill-\nHe\u0301")], wrap=2, selection=(3, 8, 0xFFC0D8FF, BLUE)),
        border(box(0, 0, 60, 30), 4, 1, BLUE),
      ], scroll=(0, 2), description=described(value="oh hello", help_text="Say it", language="en", labeled_by=2,
                                              content_width=56 * UNIT, content_height=60 * UNIT)),
      item(4, ROLE_BUTTON, FOCUSABLE | ACTIONABLE, box(4, 56, 40, 16), [
        fill(box(0, 0, 40, 16), 8, BLUE),
        text_block((0, 2), 40, [run("hello hello", color=PAPER)], alignment=2, overflow=2),
      ]),
      item(5, ROLE_SLIDER, FOCUSABLE, box(50, 56, 60, 16), [
        stroke_path(2, INK, path(contour((2, 8), [(LINE, (58, 8))], closed=False))),
        stroke_path(6, RED_GLASS, path(contour((30, 8), []))),
      ], description=described("Hill", extent=(-10, 10, 0), position=2, set_size=5)),
      item(6, ROLE_DECORATION, 0, box(70, 20, 44, 32), [
        fill_path(RED_GLASS, path(
          contour((4, 4), [(LINE, (40, 4)), (QUADRATIC, (44, 28), (22, 28)), (CUBIC, (10, 28), (0, 16), (4, 4))]),
          contour((12, 10), [(LINE, (12, 20)), (LINE, (28, 20)), (LINE, (28, 10))]))),
        border(box(0, 0, 44, 32), 0, 2, INK),
      ]),
    ]))
  empty_field = draw_list(item(9, ROLE_TEXT_FIELD, FOCUSABLE | FOCUSED, box(0, 0, 50, 14), [
    text_block((0, 0), 50, [run("")], wrap=2, lines_max=3, line_height=14, selection=(0, 0, 0, INK)),
  ], description=described("Hill")))
  return [
    ("Nothing", draw_list()),
    ("Everything", everything),
    ("EmptyField", empty_field),
  ]


# What Fuzz/DrawingFuzz takes in front of a list: dots per inch less 48, and its origin plus 8 pixels.
SEED_PLACES = [bytes([48, 8, 8]), bytes([96, 0, 0]), bytes([0, 8, 8])]


def fuzz_seeds():
  return [(f"{sample}{index}", place + data) for sample, data in samples() for index, place in enumerate(SEED_PLACES)]


def header():
  parts = ["""// Tests/DrawingTests/Samples.h
//
// Written by Build/DrawingSamples.py, which is a second writer of a list and shares no code with Drawing/. Do not edit
// it by hand. Each list is in hexadecimal.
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
  parser = argparse.ArgumentParser(description="Write the known answers of the lists that are drawn.")
  parser.add_argument("--check", action="store_true", help="fail when the committed header is out of date")
  arguments = parser.parse_args()
  words = header()
  if arguments.check:
    if not OUTPUT.is_file() or OUTPUT.read_text(encoding="utf-8") != words:
      print(f"DrawingSamples: {OUTPUT.relative_to(ROOT)} is not what this script writes; run it again", file=sys.stderr)
      return 1
    return 0
  OUTPUT.write_text(words, encoding="utf-8", newline="\n")
  return 0


if __name__ == "__main__":
  sys.exit(main())
