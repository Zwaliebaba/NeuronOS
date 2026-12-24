# ADR-132 — The font, and how it is read

**Status:** which font was decided by the owner on 2026-12-23. The rest is not yet reviewed by the owner.

## Context

[ADR-120](ADR-120-what-a-view-hands-over-to-be-drawn.md) lets a view ask for a family, a weight and a slant, and leaves
which font that is to the host. [ADR-121](ADR-121-from-a-list-to-pixels.md) draws from outlines that are handed to it as
data. Until now the screen wrote with letters drawn by hand. AGENTS.md R14 leaves a font to the owner, since it is
somebody else's work under a license.

## Decision

**NeuronCore writes with IBM Plex Sans and IBM Plex Mono**, regular and bold *(owner's decision, 2026-12-23)*. Three pairs
were drawn by `Drawing` on the same workspace and compared:

| | IBM Plex Sans, Plex Mono | Noto Sans, Noto Sans Mono | Inter, JetBrains Mono |
|---|---|---|---|
| Capital I, small l, 1 | three shapes | I and 1 are clear, l is a bar | I and l are the same bar |
| Code points in the text font | 951 | 2,965 | 2,852 |
| Arrows and a check mark in it | yes | no | yes |
| Four files together | 0.8 MB | 2.3 MB | 1.4 MB |
| License | SIL Open Font License 1.1, *Plex* is reserved | the same, no reserved name | the same, no reserved name |

Names and codes are read on this screen before something is approved, so letters that can't be taken for each other went
first. The price is the fewest characters of the three. What Plex lacks is drawn as an empty box.

- **The files ship as they are, byte for byte.** A font with a reserved name may not be cut down or converted and keep
  that name. They are in `Fonts/`, with the license text and where each came from.
- **They are part of `Screen.exe`.** `Screen` is confined and can open no file, and a file beside it could be exchanged:
  who picks the letters picks what an approval says. `Build/ShippedFonts.py` writes the bytes into C++, because MSVC has
  no way to take a file in and a Windows resource would be one more thing in the platform contract.
- **`Drawing/FontFile` reads them**, and it is written here from OpenType 1.9 (R14). It reads which glyph a code point has
  (`cmap` formats 4 and 12), outlines (`glyf`) with letters that are put together from others, and measures. Hints,
  kerning, ligatures and variations are not read. A part that is scaled or itself put together is refused, because none
  of the twelve files that were tried has one.
- **Every bound is checked before it is used**: a file of 16 MiB, 1,024 segments for a letter, 1,048,576 for a face, 16
  parts for a letter. The bytes are our own today. The reader keeps to this anyway, as other fonts may come from elsewhere.
- **How wide a letter can be is guessed in `Views`** without the font ([ADR-107](ADR-107-how-neuroncore-asks-you.md)). A
  test holds the guess to every letter of both weights, because a question that is wider than its window can't be answered.

## How it was tested

- **Every letter of all twelve files, 25,374 of them, has the outline and the advance that fontTools reads**, a reader of
  others that shares nothing with this one. This was done once, by hand, on the files that were compared.
- **Small files with letters that are made up** come from `Build/FontSamples.py`, a second writer. A test cuts them at every
  byte, changes every byte, and breaks each rule.
- **`Fuzz/FontFuzz`** reads a file, holds the face to its bounds and draws a line with it. It ran for 2.3 million inputs on
  Linux with AddressSanitizer and UndefinedBehaviorSanitizer, with no finding.
- **No two letters of ASCII have the same outline**, in any of the four faces.

## What is left open

- **The license text has to be handed over with the program.** Nothing installs NeuronCore yet. Whoever packs `Screen.exe`
  puts `Fonts/LICENSE.txt` beside it, and what installs it later (P38) has to do the same.
- **Letters of two alphabets that look alike** are not told apart by any font: a Cyrillic *а* is drawn as a Latin *a*. A
  name that mixes them needs a rule of its own, which is [ADR-133](ADR-133-names-that-look-alike.md).
- **Italic** is drawn upright, and Arabic, Hebrew, the scripts of India, Chinese and Japanese are boxes. Their fonts exist
  in the same family, and need the text layout that [ADR-121](ADR-121-from-a-list-to-pixels.md) leaves out first.
- **Kerning.** Without it a pair such as *To* stands up to 0.065 of the text's size too wide in Plex Sans.
