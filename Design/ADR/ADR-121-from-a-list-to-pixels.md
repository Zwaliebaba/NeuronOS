# ADR-121 — From a list to pixels

**Status:** chosen while building, 2026-12-22, for the owner to confirm.

## Context

A view hands over a list of what to draw ([ADR-120](ADR-120-what-a-view-hands-over-to-be-drawn.md)). Three things shape how
it becomes pixels. The plan asks that one list gives the same bytes in every build, because a picture that can be
compared is the only cheap test of a screen. One process draws for every view, so no list may take the screen from the
others. And nothing is copied in: no font rasterizer, no text shaper and no graphics library (AGENTS.md R14).

## Decision

### One scene, and three things read from it

A list is put in its place once: each command with the pixels it may touch, and each text laid out. That is a `Scene`.
Drawing it, tracing a point and telling it in words all read the same scene, so they can't disagree about where something
is. **Where a list goes is the host's to say**: the resolution, the origin, and a clip that no pixel outside is touched of.
That is what makes it possible to put an app's view inside a window that is NeuronCore's.

### Whole numbers

- **There is no floating-point number in the library.** Steps become 256ths of a pixel, by a division that says which way it
  rounds. The same list then gives the same bytes from any compiler on any processor.
- **Boxes, borders and clips go to whole pixels**, each edge to the nearest. Two boxes that share an edge in the list share
  it on the screen, with no seam and no pixel drawn twice, also at 125%. A border is never thinner than a pixel.
- **Paths are not moved.** A stroke is never thinner than a pixel.
- **A line of text stands on a whole pixel, and a letter stands from side to side where it is.** Words keep the width they
  were laid out with, and there is no hinting.

### Coverage

- **Each row of pixels is looked at along sixteen lines**, and along a line the inside of the shape is measured to a 256th of
  a pixel. The rest of the pixel's edge is mixed in by that share.
- **What is inside is judged by the nonzero rule on each line.** A stroke is the union of its pieces and a letter may be made of
  parts that overlap, and both are filled once, also when they are see-through. The usual faster way, adding up areas,
  gives wrong edges exactly there.
- **A curve is cut into straight pieces** that stay within a sixteenth of a pixel of it in each direction, up to 64 of them.
- **Colors are mixed in sRGB as they are stored**, as most screens are drawn today. Mixing in linear light is more exact, and
  makes dark text on a light ground thinner than people are used to.
- **A surface is opaque**: 0xFFRRGGBB in 32 bits, rows from the top down with no gap, at most 16,384 pixels on a side and 2^25
  in all, which holds 7680 by 4320.
- **Any part can be drawn again by itself**, and gets the same bytes as when the whole is drawn. Working out which part
  changed is the host's.

### Text

- **Lines are broken in steps and never in pixels**, so a text breaks at the same words on every screen.
- **A line breaks after a space, a tab or a hyphen**, and at a line feed. Spaces at its end take no room. A word that is
  longer than a line is broken where the line is full, but never between a letter and the marks on it.
- **One code point is one glyph, from left to right.** A code point the font has nothing for is drawn as a box, so that it
  is seen to be missing.
- **The fonts are data**, a `FontSet` the host makes: outlines and measures. It is checked when it is made. The face that
  fits best is the one of the family that was asked for, then of the slant, then of the nearest weight.

### A point traced back

**A point belongs to the last item drawn whose box has the middle of that pixel in it**, inside the clips around it. It goes by
the box and not by what was painted, so the space between a button's edge and its text is the button too. An item can
let the pointer through, for a layer that covers others. In text the answer includes the place nearest to the point, as
bytes, and a pointer that is dragged out of the item can still be asked for.

### A share of the work

**The work of a list is added up before any of it is drawn, and a list that asks for more than its share is refused.** Work is
counted as pixels touched and as crossings of an edge with a sample line, by bounds that don't need the shapes to be cut
up. The share is 8 for each pixel of the clip and 16,777,216 besides. One element makes at most 1,048,576 edges, which
are 60 MB. The lines under letters, the selection and the caret are counted by the same functions that say where they are
drawn, because a list can make each of them far larger than the line of text it belongs to.

Measured on one core of a 2.1 GHz Xeon, built with g++ 13 at `-O2`, on a surface of 3840 by 2160, with other work on the
machine:

| A list that uses its whole share, made of | Time to draw |
|---|---|
| Rectangles over the whole surface | 0.25 s |
| Rounded ones | 0.39 s |
| One path with 2,112 lines from top to bottom | 0.36 s |
| One path with 704 cubic curves | 0.21 s |
| One stroke with 528 lines | 0.23 s |
| Text of 10 units | 0.68 s |

An ordinary window of 760 by 470 units, with a heading, a paragraph, a list and a text field, uses 7% of its share and
takes 5 ms, and 16 ms at twice the resolution.

## What is worth a second look

- **Text is the slowest part**: about 6 microseconds for a letter of 10 units, so a page of 3,000 letters takes about 20 ms.
  Keeping the coverage of letters that were drawn before would take most of that away. It needs their places rounded to,
  say, a quarter of a pixel, and a bound on what is kept. It is left until a real view is slow.
- **Text covers the languages of Western Europe and no more.** Arabic and Hebrew run the wrong way, the scripts of India are
  not put together, letters that go closer together do not, and a line of Chinese or Japanese breaks only when it is
  full. This is the largest gap that comes with drawing everything ourselves. Right-to-left text and shaping are each a
  package of their own.
- **At the end of a line that was broken inside a word**, a point after the last letter gives the place that is also the start of
  the next line, and the caret is drawn there.
- **At the right edge of a text's box the caret stands inside the box**, on the last letter's edge, or an item that clips to
  that box would hide it.
- **Everything is drawn on the processor.** A graphics card would need the platform's own interface in the port, and one more
  thing that a second port has to have. The list would not change.

## How it was tested

- **The same picture from four builds**: a list with every command in it, at five resolutions, has the fingerprints that are
  in `Tests/DrawingTests/PainterTests.cpp` from g++ 13 with AddressSanitizer and at `-O3`, from clang 18, from MinGW's g++
  run under Wine, and from g++ for ARM64 run under QEMU. MSVC has not built it yet: CI will be the first.
- **Against a second writer** of the list, `Build/DrawingSamples.py`, and one test for each rule that a list can break.
- **Fuzzed by `Fuzz/DrawingFuzz`**, which checks that a list is written back as it was read, that nothing is drawn outside the
  clip, that a picture drawn in three parts is the one drawn whole, that lines follow each other with nothing lost, and
  that a traced point is in the item it is traced to.

It ran on Linux with clang 18's libFuzzer, AddressSanitizer and UndefinedBehaviorSanitizer: 5.3 million lists on earlier
versions of the code and 420,000 on the one that was committed, with no finding. Eight defects were planted to see what
it is worth. It found five: coverage that ends a pixel late, a part or a clip that is ignored, a rule of the format left
out, and a line break that makes no progress. It missed three: an ellipsis one byte off, a letter's bounds taken too
narrow, and a name cut inside a code point. The last has a unit test, and the other two would show in the pictures or the
layout tests, which was not tried.

A review of the code by a second reader then found eight faults that neither the tests nor the fuzz target had, among them
three that mattered most: text in an item inside a secret one was told in words, and lines under letters and carets were not
counted as work. They are repaired, and each has a test. **The fuzz target can't see work that is not counted**, because a
list that is slow by accident is within its time limit.

## What this forecloses

- **The bytes of a picture are not promised to stay the same from one version of NeuronCore to the next.** They are the same in
  every build of one version. A test that compares a whole picture is written again when the drawing changes.

## What is left open

- **Which font**, and the reader of its file. The tests draw with a dozen glyphs made for them, and the tree has no font
  (AGENTS.md R14 leaves that to the owner). A reader of font files is a parser and gets a fuzz target.
