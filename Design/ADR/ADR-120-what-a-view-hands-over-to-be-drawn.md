# ADR-120 — What a view hands over to be drawn

**Status:** chosen while building, 2026-12-22, for the owner to confirm. That NeuronCore draws everything itself is the
owner's decision of that day. How a view says what to draw was not asked, and the points under
[What is worth a second look](#what-is-worth-a-second-look) can be overturned until the first app is kept.

## Context

[Workspace.md](../Workspace.md#deferred) left open whether a view is drawn by NeuronCore on a surface, or made of each
platform's own controls. The owner chose the first: one code base for every platform, at the price of accessibility and
text input that are weak at first.

An app's code is P-code and is interpreted ([Components.md](../Components.md#p-code)), so a view that computed its own
pixels would be far too slow. A view is also an app's, and what an app hands over is checked before it is used (AGENTS.md
R27). And once NeuronCore draws, no part of the platform knows what is on the screen: a screen reader sees one empty
window unless NeuronCore can say what is there.

## Decision

### A list of what to draw

- **A view hands over a list of commands and never pixels.** `Drawing`, a library that knows no platform and no service,
  checks it, lays out its text, draws it and traces a point back to it. How that is done is
  [ADR-121](ADR-121-from-a-list-to-pixels.md).
- **The list is a tree of items.** An item is begun and ended, and what is between is inside it, in the order it is
  drawn. Everything that is drawn is inside an item, so there is always an answer to *what is this?*
- **An item says what it is and what it is called.** It has a number, a role from one list, its states, its box, and a
  description: a name, a value, a help text, a language, the item that labels it, its level, its place in a set, its
  range, and the size of what is scrolled in it. That is what the accessibility interfaces of today's platforms ask for,
  and it is in version 1 so that telling the screen in words needs no new format later.
- **An item without a name is drawn all the same.** The library can name the items that need a name and have none
  (`ItemsWithoutName`), for a view's own tests. Refusing the list would leave the owner with an empty window because one
  button is not told.
- **A button is called by the text inside it**, unless it says otherwise. The common case then needs nothing extra from
  whoever writes a view, which is what decides whether names are there at all.
- **An item keeps its number from one list to the next.** That is how the focus, a pointer that is held down and a screen
  reader follow a thing while the picture changes.
- **What is typed in secret is not told.** An item in the state *secret* can't have a value, and its text is never taken
  for a name. The same goes for every item inside it, however deep.
- **Text is handed over as text**, with a width, and the library breaks the lines. A view doesn't know how wide a letter
  is. It gives the place of the selection and the caret as bytes in the text, and the library draws them.
- **A font is asked for and not named**: a family (standard or monospaced), a weight and a slant. Which font that is, is
  the host's.

### The units

- **Everything is in steps: 64 to a unit, and 96 units to an inch**, as whole numbers. A view is laid out once, and the
  host puts it on a screen of any resolution. No coordinate is further than 2^25 steps from zero, which is 524,288
  units, also after adding up the items around it.
- **Y grows downwards.** A point is given from the corner of the item around it, less what that item has scrolled.
- **A color is `0xAARRGGBB`** in sRGB.

### How a list is written

Every number is four bytes, little-endian, signed for a coordinate or a width, and everything begins at a multiple of
four, which is what costs an interpreted app the least. A **text** is its length in bytes, the bytes in UTF-8, and zeros
up to a multiple of four. A **list** is its count and its elements. A **point** is x and y, and a **box** is x, y, width
and height.

The list is its version, 1, and then commands up to its end. Each command is its number and:

| Number | Command | Fields |
|---|---|---|
| 1 | Begin an item | number, role, states, box, scroll (point), description |
| 2 | End it | |
| 3 | Fill a rectangle | box, radius, color |
| 4 | Draw a border, inside its box | box, radius, width, color |
| 5 | Fill a path, by the nonzero rule | color, path |
| 6 | Stroke a path, with round ends and corners | width, color, path |
| 7 | Text | origin, width, alignment (start 1, center 2, end 3), wrap (none 1, words 2), overflow (show 1, ellipsis 2), most lines (0 for all), line height (0 for the font's), selection (0, or 1 and its anchor, caret, background and caret color), list of runs |

- **A description** is one number with a bit for each part that is there, and then those parts in this order: name, value,
  help and language (texts); label, level, position and set size (numbers); range (least, most, now); content width and
  content height. What is empty or 0 has no bit, so a description has one spelling.
- **A path** is a list of contours, and a contour is its start, closed (0 or 1) and a list of segments. A segment is its
  kind and its points: a line (1) to its end, a quadratic curve (2) with one point before its end, and a cubic curve (3)
  with two.
- **A run of text** is its family (standard 1, monospaced 2), weight, slant (upright 1, italic 2), size, color,
  decorations (bit 0 underlined, bit 1 struck through) and text.
- **The roles**, from 0: none, decoration, window, dialog, group, heading, text, image, button, link, check box, radio
  button, switch, text field, slider, progress bar, list, list item, table, table row, table cell, column header, row
  header, tree, tree item, tab list, tab, tab panel, menu, menu item, separator, status, alert.
- **The states**, from bit 0: disabled, focusable, focused, actionable, selected, checked, partly checked, expanded,
  collapsed, read-only, required, invalid, busy, modal, secret, clips what is inside it, lets the pointer through.

As with the canonical encodings ([ADR-043](ADR-043-the-canonical-encodings.md)), the layout and the rules are stated once,
for the reader and the writer together, what is read is written back as the same bytes, and a number that version 1 does
not list is refused. A list is not signed and not stored. The one spelling is there because it is the cheapest strong
check on a reader.

### The ceilings

| What | Most |
|---|---|
| Bytes in a list | 1 MiB |
| Commands | 65,536 |
| Items, and items inside each other | 16,384 and 64 |
| Segments and contours of all paths together | 16,384 |
| Width of a stroke, and size of text | 1,024 units |

A count alone allocates nothing: elements are read one at a time, and each has to be there. How much *drawing* a list may
ask for has a ceiling too, in ADR-121.

## What is worth a second look

- **The picture's description comes from the app, and nothing proves that it is true.** An app can call its button *Cancel*
  and draw *Pay* on it. It could do the same with a platform's own controls. What an app must never do, pass for
  NeuronCore's own request for approval, is not solved by this format. It is solved by where NeuronCore draws its own
  requests ([ADR-107](ADR-107-how-neuroncore-asks-you.md)).
- **There is no command for a picture**, such as a photo. A list can't hold pixels, so a picture would be named by its hash
  and decoded by NeuronCore, and a decoder is a large piece of untrusted input. It takes a new version.
- **There are no gradients, no shadows and no group that fades as a whole.**
- **A link inside a paragraph is not an item.** A view can underline it and find it by the place in the text that a point is
  traced to, but it is not told in words. Drawn as an item beside the text it is told, and the lines then don't flow
  around it.
- **A new list is a whole one.** There is no way to say only what changed. A full screen of items is tens of kilobytes.

## What this forecloses

- **The numbers of the commands, the roles and the states**, from the first app that is kept. Another one takes a new
  version, which a runtime that is older refuses.

## What is left open

- **How a list gets from an app to the library**: the C header a view is written with and the interface it calls are in
  ADR-107. How a view asks how large a text will be is still open.
- **The other side of accessibility**: handing the outline to the platform's screen reader. It is one more thing the port
  would have to offer, and it goes through the platform contract.
