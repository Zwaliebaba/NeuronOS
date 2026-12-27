# ADR-159 — A bar that only the screen colours

**Status:** the owner chose on 2026-12-27 to give the page of the fallback key a mark of its own, after the security
review of [ADR-158](ADR-158-the-fallback-key-on-paper-and-at-the-screen.md) named the gap. What the mark is, is decided
here, by the package. The text is not yet reviewed by the owner. Built, and run on Linux alone.

## Context

The fallback key is typed into `Screen`, on a page that `Screen` draws itself. That page had the amber band and edge
of a question. The runtime raises the same band and edge for its own questions, and draws everything inside them. So
a runtime that was taken over could show a page that looked like the key's, word for word, and read the key as it was
typed, since all typing outside a sitting goes to the runtime. Nothing on the screen let the person tell the pages
apart.

What the runtime can't reach is small. Its lists are placed below the band, and no list is drawn over the band
(`ScreenCore/ShownPicture`). The words of the band are `Screen`'s, but for the name of an app. Without a question the
runtime's own list does reach the sides and the foot of the window.

## Decision

**1. The page of the fallback key has a green band, and no other page has.** `Screen` draws the band of every picture
that the runtime asks for in one of two colours, dark for the workspace and amber for a question, and draws it green
only for a sitting with the fallback key. The edge of that page is green too, but the edge is not the mark: the mark
is the band, the bar at the very top of the window.

**2. The page says so, and says it both ways.** The band reads that only this page has a green bar at the very top.
The page asks the person to type only while that bar is green, and says that a page which asks for this key under a
bar of another colour is not this page.

**3. The rule goes on the paper.** A person sees this page for the first time on the day a root key was stolen. So the
heading that they write above a new key ends with *Type it only under a green top bar*. The paper is the one thing
that reaches them before the page does.

**4. It is told by more than its colour.** A page that imitates this one has `Screen`'s usual band above it, which
reads *Neuron OS* or *NeuronCore asks you*. The real page has neither line. Who can't tell green from amber can tell
by that.

## Alternatives that were not chosen

- **A word or picture of the person's choosing, which only `Screen` knows and shows on this page.** A runtime that
  lies could not show it, wherever it draws. It is the stronger mark, since it does not rest on where a list may
  draw. `Screen` keeps nothing today, so it needs a place that the runtime can't read, a page of `Screen`'s own to
  set it, and an answer to what a person does who forgot it. It can be added to this band later.
- **A second window, or a page that covers the whole screen.** Any program in the person's Windows session can open
  the same.
- **A security key's touch before the page is shown.** The runtime asks for touches too, and the person can't see what
  a touch was for.

## What was checked

On Linux with g++ 13, in `Tests/ScreenCoreTests/ShownPictureTests.cpp`: the band of the sitting's page is of one
colour along the top; and with lists that fill everything with that very colour, handed over as the workspace, as an
app and as a question, no pixel of the band has it.

## Limits

- **It works only for a person who looks.** Nothing stops a person from typing the key into a page under an amber
  bar. The page and the paper say what to look for, and that is all.
- **A paper that was written before this has no such line**, and the first fallback key of a new identity is not made
  at the screen yet ([ADR-158](ADR-158-the-fallback-key-on-paper-and-at-the-screen.md), limits). A fixture's key
  has no paper at all.
- **A list of the runtime can draw a green bar right below the real band.** The page then has two bars, a dark or
  amber one above a green one. The rule is the very top of the window, and the test holds it there.
- **It is `Screen`'s word.** A `Screen` that was taken over draws what it likes
  ([ADR-123](ADR-123-who-holds-the-window.md)). So does another program in the person's Windows session, which can
  put a window of its own over this one. Neither is new here.
- **The colours were not tried on a real display**, nor with people who see colours differently.
