# ADR-011 — Development tools live in `Tools/`

**Status:** accepted by the owner, 2026-12-19: that `ComponentWriter`, `Assembler` and the
compiler move to `Tools/`, and that `Pasm` moves with them (it was `PasmTool` then, and was renamed
`Pasm` by the owner's decision of the same day). The rest follows from that and
from the rules already in AGENTS.md §2, and was confirmed by the owner, as written, on 2026-12-22.

## Context

Every project that was not a test suite sat at the top level
([ADR-001](ADR-001-the-first-projects.md)). Four of the seven are what a NeuronCore installation
is made of, or will be linked into it: `CoreLibrary`, `Crypto`, `PCode` and `Runtime`. The other
three write components and never ship: `ComponentWriter`, `Assembler` and `Pasm`. The compiler
is being built, and brings a core and a front of its own. At the top level nothing told the two
kinds apart, and the list was about to grow on the side that does not ship.

## Decision

- **A development tool's project is a directory inside `Tools/`**: `Tools/ComponentWriter`,
  `Tools/Assembler`, `Tools/Pasm`, and the compiler's core and front when they come. That
  includes a library only such tools use, which is what `ComponentWriter` is
  ([ADR-010](ADR-010-one-writer-of-a-component.md)).
- **`Tools/` is a grouping, as `Tests/` is.** It holds one directory per project and nothing else:
  no file directly in it, no directory that is not a project of the tree, and no such project at
  the top level. `Build/CheckProjectFiles.py` holds all three.
- **What ships stays at the top level**: the library, cryptography, what P-code is, the runtime's
  core, and later a port and the services.
- **A tool's test suite stays in `Tests/`**, where every suite is. `Tests/AssemblerTests` and
  `Tests/ComponentWriterTests` did not move.
- **An include says the whole path**, `#include "Tools/Assembler/Assembler.h"`, since includes
  are spelled from the repository root and the root is the only include directory.
- **Nothing else about a project changed**: its name, its namespace (`Neuron::Assembler`, not
  `Neuron::Tools::Assembler`: AGENTS.md R9 names a namespace for its project), its GUID, its
  settings, what it may depend on, and where it is built to. In the solution the three are in a
  folder, `/Tools/`.
- **`.clang-tidy`'s `HeaderFilterRegex` names each tool by its directory**, `Tools[/\\]Assembler`,
  and not by a pattern for anything in `Tools/`. The checker holds each project against the
  filter by name, so a tool that is added and not named there is found. A header at the old
  place, `Assembler/X.h`, no longer matches.

## What this forecloses

- **Scripts in `Tools/`.** AGENTS.md R7 and R14 spoke of scripts under `Build/` and `Tools/`,
  though no `Tools/` existed. They now say `Build/`, which is where every script is. A script
  that belongs to one tool has no place yet.
- **A runtime that links anything in `Tools/`.** The graph already kept `Runtime` from
  `Assembler` and `ComponentWriter`; where they are now says so too. A test suite may still use
  them: `RuntimeTests` assembles its programs.
- **Telling a tool's core from its front by where it is.** Both are in `Tools/`. Which may touch
  the platform is still a list in the checker, `TOOL_FRONT_PROJECTS` (AGENTS.md R13).
- **A project that is half shipped.** If something in `Tools/` is ever linked into what an
  installation runs, it moves back to the top level, and that is a decision.
