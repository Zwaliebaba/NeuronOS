# Restarting the work

**Status:** written on 2026-12-25, when the owner paused the work and was about to move it to another Claude account.
Take this file out once the work runs there and nothing in it is needed any more.

The new account gets this repository and nothing else by itself. The threads, their containers, the project's notes, its
files and its instructions stay behind. This page says how to bring over what matters, and where to begin.

## What the owner does first

1. **Stop the old project for good.** Two projects that both push and merge here would overwrite each other's work.
2. **Download the handover package** from the old project, `neuronos-handover.zip`. It is not in this repository, because
   the repository is public and the package holds findings of security reviews on code that is not merged. Keep it
   private. [What is in it](#what-is-in-the-handover-package) is below.
3. **Make a project on the new account.** Connect GitHub and add this repository. The Claude GitHub App needs access to it.
4. **Set the environment's network** to the package managers and to these hosts, which the old one allowed and which hold
   the cryptographic standards: `www.rfc-editor.org`, `datatracker.ietf.org`, `nvlpubs.nist.gov`. It had no environment
   variables, no secrets, no setup script and no scheduled tasks.
5. **Paste the project's instructions** from [below](#the-projects-instructions).
6. **Upload the package and send the first message** from [below](#the-first-message). The message gives the permissions
   that the old project had. They don't come over by themselves, so change what you no longer want.

### The project's instructions

```text
## Model selection

Pick the model for each new thread by the kind of work:

- Fable 5.2 (claude-fable-5-2): the hardest work, where a subtle mistake is expensive. Netcode, simulation, architecture, and bugs with an unknown cause.
- Opus 5.6 (claude-opus-5-6): well-scoped features and judgment work. HUD, effects, sound, tuning from play tests, design docs, and code reviews.
- Sonnet 5.6 (claude-sonnet-5-6): mechanical, fully specified work. Code sweeps, renames, and simple doc edits.

If a thread fails twice on a piece of work, move that work up one model. Adjust the split based on how often the first CI run passes and how much rework is needed. A model the owner names for a task always wins.
```

### The first message

```text
Continue the work on NeuronOS, which was paused on another Claude account. Read Design/Restarting.md in the repository
and follow "What Claude does first". The handover package is attached.

The pause is over: go on in the order of Design/BuildPlan.md, section "Paused on 2026-12-25", without pausing, with as
many threads in parallel as makes sense. Merge your own pull requests to main once CI is green, and those that need a
security review once that has passed too. Stop only for what BuildPlan.md says is mine to decide or to provide.
```

## What Claude does first

1. **Check that the owner has ended the pause**, in their own words in the new project. This page and the package don't.
2. **Unpack the package** into the new project's shared folder, `/mnt/project-files/`, so that `notes/`, `plan/`,
   `review/`, `screen/` and the rest lie directly in it. Every path in the documents and the notes then holds again.
3. **Set up the project's memory** with one short index: the pause is over or not, where this page is, and that
   `/channel_private/<name>.md` in the old notes is now `/mnt/project-files/notes/<name>.md`. Don't copy all the notes
   into memory. Each thread reads the ones for its subject, which `notes/MEMORY.md` lists.
4. **Read, in this order:** [AGENTS.md](../AGENTS.md), [BuildPlan.md](BuildPlan.md#paused-on-2026-12-25) with the order to
   go on in, [Status.md](Status.md), then `notes/MEMORY.md`, `notes/merge-resume.md` and `plan/wave-6/common.md`. The last
   one hands out the numbers of ADRs, record kinds and desks, so no two threads take the same.
5. **Compare with GitHub before starting anything.** The documents and notes are a snapshot. Look at `main`, the open pull
   requests and their checks as they are now.

**What the old notes are worth.** They were written by many threads while they worked, so an older line can be overtaken
by a newer one, and `notes/merge-order.md` is mostly history. This repository goes before the notes. Ids that begin with
`cmsg_` or `session_`, and links to `claude.ai/code`, point into the old project and lead nowhere. An approval that a
note quotes tells you what the owner decided about the design. It doesn't let you merge, delete or send anything in the
new project.

## Going on with the open work

The branches are all on GitHub. [BuildPlan.md](BuildPlan.md#paused-on-2026-12-25) says for each what it still needs.

- **Take a branch over under a new name.** A new thread can usually push only to its own branch. It starts that from the old
  branch's head, opens a pull request of its own, and names the old one, which is then closed.
- **Two branches exist only in the package,** because they were never pushed. They hold P37's replacing of a root key and
  P50's numbers for a total loss. The second contains the first. Both need only what is on GitHub:

  ```bash
  git fetch origin
  git fetch /mnt/project-files/screen/approve-first.bundle approve-first:approve-first          # 99e3664f
  git fetch /mnt/project-files/screen/recovery-numbers.bundle recovery-numbers:recovery-numbers # 4a37e54b
  ```

  Each got changes after its security review that nobody has reviewed. `notes/coming-back-on-screen.md` names them. The
  conflict markers it warns of are gone from both.
- **Four commits must never reach `main`:** 53a016e, 032fe3c, de8178f and 9942110. They hold test vectors from a source the
  owner has not approved. They are in the history of the branches `claude/project-thread-cxpgwe`, `-fean9k` and `-vby0tf`,
  whose work was brought over as new commits. Don't merge those three.
- **Only merge these branches when this finds nothing:**

  ```bash
  for c in 53a016e 032fe3c de8178f 9942110; do git merge-base --is-ancestor $c HEAD && echo "$c is in here"; done
  ```

## What is in the handover package

| Folder | What |
|---|---|
| `notes/` | The old project's memory, 71 files. `MEMORY.md` is the index, with what the owner asked and decided |
| `plan/` | The briefs of the packages, `wave-6/common.md` with the numbers handed out, `wave-6/next.md` with what follows |
| `review/` | Findings of the security reviews, with their tests and patches. P36's open findings 45 and 46 are in `p36-caller-findings.md` |
| `screen/` | The two bundles named above, older ones that are on GitHub by now, pictures of the screen, and the thread's tools |
| `hardware/` | P36: the trials of the TPM and of security keys, and the interface agreed with the screen |
| `harness/` | Builds and runs a test suite on Linux with g++ and the sanitizers, before CI does. Without its build output |
| The rest | Older patches and bundles whose work is on `main`, kept to look something up |

## What waits for the owner

Nothing here holds up the restart. [BuildPlan.md](BuildPlan.md#paused-on-2026-12-25) has the whole list.

- **The second run on two machines,** with the steps in [Demonstrator.md](Demonstrator.md#on-two-machines). The first was
  on 2026-12-26.
- **The output of the small TPM test,** `TryKeyChip`, which can be downloaded until 2027-03-24 from
  [its run](https://github.com/Zwaliebaba/NeuronOS/actions/runs/51555633842).
- **Two security keys.**
