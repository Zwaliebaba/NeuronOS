# ADR-008 — A hash and its kind

**Status:** accepted. That a hash says its kind, the width of a kind and the numbers are the
owner's decisions (2026-12-19, [Objects.md](../Objects.md#what-an-object-is), AGENTS.md R28). What
this records beyond them is where the function lives, how it is built and how the rule is held.

## Context

R28 arrived after the first code that takes a hash. Three places hashed an interface's description
as bare bytes: the verifier, the assembler and the printer. That hash is not only compared in
memory. An interface that passes a handle names the handle's interface by its hash, and the
assembler writes those 32 bytes into the description, so what a hash covers is part of the
component file's format.

[Objects.md](../Objects.md#what-an-object-is) had left the list of kinds to be settled with the
encodings. The code could not wait for that: a hash with no kind in it would have been in every
component written until then.

## Decision

- **A kind is four bytes in front of the thing's bytes: a number, little-endian.** The first are 1
  to 8, in the order the design lists the kinds, and later records added more
  ([Objects.md](../Objects.md#what-an-object-is) has the list): blob, chunk, change, manifest, key
  event, epoch's record, component, interface. Zero is never a kind.
- **`Neuron::Crypto::HashOf(kind, bytes)` is the one function**, in `Crypto/HashKind.h`. It has no
  default kind and no overload without one. It is in `Crypto` because every project that takes a
  hash already references `Crypto`, and `CoreLibrary`, which `Crypto` stands on, cannot call it.
- **The list of kinds is in `Crypto` too**, as the enumeration `HashKind`. So the smallest project
  names things that belong to layers far above it: a key event, a manifest. That is accepted. The
  list is one list by the owner's decision, and a list held in pieces by the projects that own each
  kind could give one number twice with nothing to notice.
- **The kind is the caller's knowledge.** It is never read from the bytes or from another machine,
  so the function does not check that a number is on the list: the type does.
- **BLAKE2b takes a message in two parts.** The kind and the bytes do not lie together in memory,
  and copying a component's file to put four bytes in front of it would be an allocation the size
  of the file. The primitive now hashes `first` followed by `second` as one message, and the
  one-part form is the two-part form with an empty first part, so every known answer the primitive
  already had runs through the new code.
- **The type of a hash moved to `Crypto/Hash256.h`**, out of the primitive's header, so that a
  project can hold a hash without being able to take a bare one.
- **`Build/CheckProjectFiles.py` holds the rule** (`OneHash`): `Crypto/Blake2b.h` is included only
  by a `.cpp` of `Crypto` and by `CryptoTests`. A header of `Crypto` may not include it either, or
  it would reach every project behind that header's back.

## How it was tested

- **Known answers from CPython 3.13's `hashlib`**, which shares no code with this: `abc` as an
  interface and as a blob, no bytes as a component, and 300 bytes as a key event.
- **The function against the primitive**: for every kind and for sizes either side of the first
  block's edge, `HashOf(kind, bytes)` is the primitive over the four bytes and the bytes laid
  together.
- **The same bytes have nine different hashes**: one as each kind, and one bare. Bytes that begin
  with a kind's four bytes are not hashed as that kind.
- **The two-part primitive**: messages of 0, 1, 3, 127, 128, 129, 255, 256, 257 and 400 bytes,
  divided at every place there is, at result sizes 1, 32 and 64, give the one-part answer.
- **The numbers themselves** are a test: changing one fails the suite.
- **One known answer in the tree changed**: the hash of the interface `T` in
  `Tests/RuntimeTests/WholeComponentTests.cpp`, worked out again with `hashlib` over the kind and
  the description. That test failing is how the change was seen to reach the verifier.

Built and run under clang with AddressSanitizer and UndefinedBehaviorSanitizer and under g++, in
the container; MSVC builds it in CI only.

## What this forecloses

- **A component written before this change that passes a handle no longer verifies**: the hash it
  holds for the handle's interface is the bare one. There are none outside the tests.
- **BLAKE2b's own personalization field is not used**, as the owner decided: bytes in front work
  the same with any hash that may replace this one.
- **A kind cannot be widened.** Four bytes are in every hash from here on.
- **A component's own hash**, which an app's publishing and loading take
  ([ADR-096](ADR-096-publishing-an-app.md)), is `HashOf(HashKind::Component, file)`, and the kind is
  not part of the file ([Components.md](../Components.md#the-component-file)).
- **`Hash256` is still 32 bytes of one algorithm.** R28 lets no format fix the size or the
  algorithm of a key or a signature; it says nothing of the kind about a hash, and neither does
  this.
