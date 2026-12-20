# ADR-023 — Stage 3a's language: what C23 adds

**Status:** proposed. It grows with each piece of stage 3a, and is put to the owner when the last piece lands.

## Context

Stage 3 of [Compiler.md](../Compiler.md#the-stages) is the rest of C23. The owner split it into three: 3a is the
language, 3b the library and 3c the check of a call against its protocol. Stage 3a lands in four pieces, one pull
request each:

1. `typeof` and `typeof_unqual`, `auto` that infers a type, and `_Generic`;
2. wide and UTF-8 characters and strings, and `#embed`;
3. `_BitInt` up to 64 bits;
4. variably modified types.

Where C leaves a choice, ncc makes the one the reference compiler makes ([ADR-015](ADR-015-the-reference-compiler.md)),
since every program that stays inside what C defines must print the same on both. Where clang accepts more than C,
ncc does not. This ADR holds the decisions of every piece, and each piece adds its own section.

## Decision

### Piece 1: `typeof`, `auto` and `_Generic`

- **`typeof` names the type of its operand as written** (C23 6.7.2.5).
  - The operand is an expression or a type name. An expression is never evaluated, and its type is taken before any
    conversion: an array stays an array, a function a function, and a `const` object keeps its `const`.
  - `typeof_unqual` is the same type without its qualifiers.
  - A bit-field is refused, as C says. `typeof` stands where a type specifier stands, and is not combined with
    another.
  - Since there is no variably modified type until piece 4, nothing `typeof` names needs to be evaluated.
- **`auto` without a type infers one from the initializer** (C23 6.7.10).
  - Each declarator is a name and nothing more: no `*`, no `[]`, no parameters. Its initializer is one expression,
    never a brace list.
  - The type is the initializer's after it is converted to a value: an array becomes a pointer to its first element,
    a function a pointer to it, and the qualifiers go. Qualifiers written in the declaration are added back, so
    `const auto x = c;` is `const`.
  - Several declarators must infer the same type, or the declaration is refused: clang refuses `auto x = 1, y = 2.0;`.
  - The name may not appear in its own initializer, not even under `sizeof`, as clang refuses it.
  - `static`, `extern` at file scope, `register` and `constexpr` may stand beside it. `typedef` may not.
  - `auto` beside a type is still the storage class of an object in a block, and is refused at file scope, with
    another storage class, and in a parameter or a type name.
- **`_Generic` chooses by the type of its controlling expression** (C23 6.5.2.1).
  - That type is taken after the expression is converted to a value, without its qualifiers, and the expression is
    never evaluated.
  - Each association names a complete object type, and no two name compatible types. There is at most one
    `default`. Every association's expression is parsed and checked, and only the chosen one is evaluated.
  - The result is the chosen expression as it was written, so it is an lvalue when that one is.
  - No association that matches, and no `default`, is an error.
  - A type name as the controlling operand is C2y, and is not taken.
- **After `enum` and a tag, a colon is a fixed underlying type only when a type follows it.** Otherwise it belongs to
  what surrounds the specifier: a generic association, as in `_Generic(e, enum E: 1)`, or a bit-field's width.

### Piece 2: wide and UTF-8 characters and strings, and `#embed`

- **Each prefix names an encoding and a type for its code units**, as clang has them on x86-64 Linux and as
  [Compiler.md](../Compiler.md#what-c-means-here) gives their sizes.
  - No prefix is UTF-8 in `char`, and `u8` is UTF-8 in `char8_t`, which is `unsigned char` in C23.
  - `u` is UTF-16 in `char16_t`, which is `unsigned short`.
  - `U` is UTF-32 in `char32_t`, which is `unsigned int`, and `L` is UTF-32 in `wchar_t`, which is `int`.
  - `<uchar.h>` names the three types and `<stddef.h>` names `wchar_t`. `__STDC_UTF_16__` and `__STDC_UTF_32__`
    are predefined, as they were from stage 1.
- **A universal character name is a code point**: exactly four or eight digits, never a surrogate, at most
  U+10FFFF. In a string it is encoded, and a UTF-16 string takes a surrogate pair above the first plane. A numeric
  escape is one code unit and must fit one, so `"\x100"` and `u"\x10000"` are refused, as clang refuses them.
- **A character constant must be one code unit of its encoding** (C23 6.4.4.5).
  - A plain or `u8` one must be ASCII, whether it is written as itself or as a universal character name. A `u` one
    must be in the first plane.
  - A plain one is an `int` with the value of a `char`, which is signed, so `'\xff'` is −1. An `L` one is an `int`,
    and the others have their unit's type.
  - More than one character is refused. Clang accepts `'ab'` with a warning and an implementation-defined value; a
    program has no use for one that the compiler would have to invent.
  - `#if` reads a character constant with the same decoder, so it has the value it has in an expression. A
    constant whose type is unsigned is evaluated as `uintmax_t`, as C23 6.10.2 says.
- **Adjacent literals join, and take the prefix of any that has one** (C23 6.4.5). Two different prefixes do not
  join, as clang refuses them, and a plain literal joined to a prefixed one is read in the prefix's encoding.
- **A prefixed literal initializes an array of its unit's type**, and a plain or `u8` one an array of any character
  type. Any other pairing, such as `char` from `L""` or `unsigned int` from `L""`, is refused. A literal that is
  wider than one unit is stored aligned to its unit.
- **`#embed` reads a file of the source set, and the front decides what is in it** *(owner)*.
  - The front's `--embed-dir <directory>` adds every file under it as a resource. A resource holds any bytes, is
    never lexed, never checked as UTF-8, and is never found by `#include`. It counts against the set's ceilings on
    files and bytes. A file that is under an include directory as well stays a header.
  - `#embed "name"` looks beside the file that has it and then in the embed directories in order; `#embed <name>` in
    the embed directories only. Any file of the set may be embedded, a header too.
  - The parameters are C23's four, each also spelled with two underscores on each side: `limit`, `prefix`, `suffix`
    and `if_empty`. Each may appear once. Any other parameter, a vendor's included, is refused by `#embed` and makes
    `__has_embed` answer `__STDC_EMBED_NOT_FOUND__`.
  - `limit` is evaluated as an `#if` expression and may not be below zero.
  - Each byte becomes a decimal constant and the bytes are separated by commas. One `#embed` may bring in at most
    `EMBED_BYTES_MAX` bytes after its `limit`: 524,288, half the tokens one macro may expand to, since each byte is
    two tokens.
  - When the name is not written as a header name, the whole rest of the line is macro-expanded first, parameters
    included, as C23 6.10.4.1 says the directive is processed.

## What this forecloses

- A program that leans on clang's extensions to these — a statement expression in an initializer, `__auto_type`,
  or `__typeof__` spelled with underscores — does not compile.
