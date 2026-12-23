# The fonts NeuronCore ships

NeuronCore writes with IBM Plex Sans and IBM Plex Mono, each regular and bold (owner decision,
2026-12-23; [ADR-132](../Design/ADR/ADR-132-the-font.md)). They are IBM's, under the SIL Open Font License 1.1, whose text
is in [LICENSE.txt](LICENSE.txt). Nothing else in this repository is under that license, and no other
font may be added without the owner's approval (AGENTS.md R14).

| File | From | SHA-256 |
|---|---|---|
| `IBMPlexSans-Regular.ttf` | `@ibm/plex-sans@2.0.0` | `b47ebd72b5ce53b60f909033ff84d6fc12358cc147e2981f8c321ad3f36246b6` |
| `IBMPlexSans-Bold.ttf` | `@ibm/plex-sans@2.0.0` | `22f59d358e8b9b9fb38ac6ee26a7ea7263ffa1c89a9056c101acff5add91f5d6` |
| `IBMPlexMono-Regular.ttf` | `@ibm/plex-mono@2.5.0` | `7c6fbddca4b700be918f5f6183d9bd4464fa427fe435f0b480d77fe2bb8c5a43` |
| `IBMPlexMono-Bold.ttf` | `@ibm/plex-mono@2.5.0` | `74e5eedcfa4596497d34e19023cabdabd3a8c852b903007a5654a59591a72ffb` |

They come from the tags with those names in <https://github.com/IBM/plex>, out of `packages/plex-sans/fonts/complete/ttf`
and `packages/plex-mono/fonts/complete/ttf`. The license text is the one both packages have, with this
repository's line ends.

**The files are never changed.** *Plex* is a reserved name, so a font that was cut down or converted may
not be called that any more. `Screen.exe` carries the four files as they are, byte for byte.

**The license travels with the program.** Whoever is given `Screen.exe` is given `LICENSE.txt` too.

`Build/ShippedFonts.py` writes the files into C++ (`ScreenCore/IBMPlex*.cpp`), which is how they get into
the program, and refuses a file whose SHA-256 is not the one it knows.
