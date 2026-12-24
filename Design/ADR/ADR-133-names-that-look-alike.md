# ADR-133 — Names that look alike when you approve something

**Status:** not yet reviewed by the owner. Taken while carrying out the build plan the owner asked for, 2026-12-23
(package P51).

## Context

An approval rests on names that you read. A name is any text without control characters, compared byte by byte
([ADR-087](ADR-087-the-workspace-as-merge-objects.md)), and an app, an agent or a device that somebody else holds can give
it. A Cyrillic *а* and a Latin *a* are one drawing in our font ([ADR-132](ADR-132-the-font.md)), and two letters that it
lacks were the same empty box.

## Decision

**In a question of NeuronCore's, no two different names are ever drawn the same.** The writing is made so that it can be
read back: from what is drawn, one name follows. `Views/NameWords.h` does it.

- **What isn't written as itself stands between ‹ and ›**, as `‹U+200B›` or `‹Cyrillic а U+0430›`. A name's own ‹, ›, “ and
  ” are written that way too, so nothing in a name passes for a mark, or for the end of one name and the start of another.
- **A word is read in the alphabet that most of its letters are of.** Letters of another alphabet in it are spelled out.
- **A word that could be read in two alphabets says which one it is in**, such as `сосо‹Cyrillic›`, unless a word beside it
  shows what the name is written in. `Диплом` has letters that no other alphabet has, and is left alone.
- **Within one alphabet a drawing has one letter.** *Đ* is written, and *Ð* is spelled out. So are single letters that are
  drawn like two, such as *ĳ*.
- **Of the signs, those of ASCII are written and a few more**: ’ – — € £ § ° ¿ ¡. Every other one is spelled out.
- **A space is seen or spelled out.** At the start, at the end, beside another space, after a hyphen and beside a word of
  more than 20 letters it is `‹space›`, because the end of a line would hide it there.
- **A name is shown whole**, over as many pages as it takes, and the answer comes after the last one.

**Wherever else a name is shown**, only what has no drawing is written as its code point: letters the font lacks, spaces of
other widths, joiners, direction marks and accents that stand alone.

**A question also says what a name could be taken for.** It compares the name with those of your other things of the same
kind: devices, tasks, or objects, which apps are among. It leaves out accents, case, spaces and signs, and takes letters
that look alike as one, also *0* and *o*, *1*, *l* and *I*, *rn* and *m*. If the two are then the same, it says that this is
not the other one, or that both are called the same, with the other's number. A word with letters of two alphabets gets a
line too. No name is refused or changed.

**With each name stands what the thing is**: a device's role, the task that an object is in, or that it is new and in none
of your tasks.

## Where this differs from the package

- **The same outlines are not enough.** Our font draws 58 groups of letters exactly alike, and other pairs differ by a
  few hundredths of their area: *ό* and *ó*, *ν* and *v*, *Ă* and *Ӑ*, *Θ* and *Ө*. Unicode's list has them, but it is licensed
  content (AGENTS.md R14) and it isn't needed: reading each word in one alphabet covers all of them at once, and what tells
  an alphabet is a list of our own, made by comparing the drawings of our fonts. A letter that is wrongly in that list
  costs a mark and no more.
- **No table is made at build time.** Which letters are written is a short list in the code. A test works out from the four
  faces what is drawn alike, and tries every pair of it. A new font that draws two more letters alike fails the test.
- **"Since when" is not said.** The workspace has no record of when a thing came to you, and a change carries only the time
  its maker gave it. A question says that a thing is new when no task of yours has it.
- **Publishers are not compared.** No question names one yet. Whichever question approves an app first has to add it.
- **The number stays at 32 digits.** Few will compare it with anything, but it is what is signed. Shorter ones, of eight
  digits, only tell your own things apart.

## Consequences

- Marks appear on some honest names. A name of one short Russian word such as *Кот* says that it is Cyrillic, and a goal
  with curly quotes shows them as code points. That is in questions alone.
- Arabic, Hebrew, Chinese and every other script that the font lacks are code points everywhere. They can't be mistaken,
  and they can't be read either.
- The warning works on names you already have. A name that copies something you know from elsewhere is only spelled out.
- What an app draws in its own frame is not covered.

## Verification

`Tests/ViewsTests/NameWordsTests.cpp`, on Linux: every pair of letters that are drawn alike in any face, in six
surroundings and in the questions about a device, a task and an object; every name of up to three out of 48 difficult
letters, and 20,000 longer ones; lines as they are really broken; goals of 4,096 bytes in five sizes of window
(`QuestionViewTests.cpp`). "Nearly alike" is a list in the test, made by comparing areas and by eye. Nobody has tried it on
readers.
