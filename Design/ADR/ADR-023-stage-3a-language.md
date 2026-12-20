# ADR-023 — Stage 3a's language: what C23 adds

**Status:** proposed, with all four pieces, for the owner to accept.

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

### Piece 3: `_BitInt` up to 64 bits

- **A bit-precise type is at most 64 bits wide**, the width of one slot, so that each operation stays one instruction
  and a normalization. `_BitInt(N)` and `signed _BitInt(N)` take 2 ≤ N ≤ 64, `unsigned _BitInt(N)` takes
  1 ≤ N ≤ 64, and `BITINT_MAXWIDTH` in `<limits.h>` is 64. N is an integer constant expression; a width outside its
  range is refused. `_BitInt` goes with `signed` or `unsigned` and with no other type word.
- **Each width is a type of its own.** `_BitInt(7)` and `_BitInt(9)` are two types, and two declarations of one name
  in different files agree only at one width.
- **It takes 1, 2, 4 or 8 bytes**, the fewest of those that hold N bits, and is aligned to its size, as clang lays
  it out on x86-64 for N ≤ 64.
- **It is never promoted** (C23 6.3.1.1), and the usual arithmetic conversions rank it by its width. A standard type
  ranks above a bit-precise type of its own width and below any bit-precise type that is wider. So
  `_BitInt(7) + int` is `int`, `_BitInt(40) + int` is `_BitInt(40)`, `unsigned _BitInt(8) + _BitInt(9)` is
  `_BitInt(9)` and `_BitInt(64) + unsigned long` is `unsigned long`. Each answer is checked against clang.
- **A literal with `wb` is the narrowest `_BitInt` that holds it, and with `uwb` the narrowest `unsigned _BitInt`**:
  `0wb` is `_BitInt(2)` and `0uwb` is `unsigned _BitInt(1)`. The `w` and the `b` are in one case, as C23 6.4.4.1
  writes them, and a value that needs more than 64 bits is refused. In `#if` such a constant is an `intmax_t`, or a
  `uintmax_t` with the `u`.
- **A value lives in a slot of 32 bits up to a width of 32, and of 64 above, cut to its width.** A signed one is
  sign-extended from its top bit and an unsigned one has nothing above it.
  - Every operation whose result is bit-precise cuts it again: arithmetic, the shifts, the bitwise operators, unary
    `-` and `~`, `++`, `--`, compound assignment and every conversion to the type. A width of 8 or 16 takes the
    extension instructions, and any other width a shift left and an arithmetic shift right, or a mask.
  - An unsigned one therefore wraps modulo 2^N, as C says. A signed one wraps too where C leaves its overflow
    undefined, as `int` does ([Compiler.md](../Compiler.md#what-c-means-here)).
  - A shift count is taken modulo the slot's width, not the type's, and the result is then cut.
  - A load reads the type's bytes and cuts them to its width, so bits above the width in memory are never part of
    a value.
  - A constant the compiler works out follows the same rules, so it is what the instructions would have given.
- **A bit-field may be bit-precise**, no wider than its type, and is not promoted either: a `_BitInt(7)` bit-field
  reads as `_BitInt(7)`, as clang has it.
- **A bit-precise type is not an enum's fixed underlying type** (C23 6.7.2.2), and does not cross an interface: an
  interface names the kinds of value P-code has ([Components.md](../Components.md#writing-an-interface)), and a
  bit-precise one is none of them.

### Piece 4: variably modified types

- **A type may have an array whose size is not constant, and no object may be such an array** (C23 makes variably
  modified types mandatory and variable length array objects optional; `__STDC_NO_VLA__` stays 1).
  - Offered: a pointer to such an array, as a local, a parameter, a cast or a type name; a parameter declared as an
    array of them, such as `double a[n][m]`, which becomes `double (*)[m]`; a `typedef` at block scope; `sizeof`,
    `alignof`, `typeof` and `auto` with such types; and `[*]` among the parameters of a declaration that is not a
    definition. A block-scope `static` pointer to such an array may be declared without an initializer, as clang
    allows; any initializer it has must be a constant, and none is.
  - An object whose own type is such an array is refused as not supported yet, at any scope.
  - C23 6.7.6.2 refuses the type, as a wrong array size, at file scope, on a member, with `extern`, as a function's
    return type, as a compound literal and as a `_Generic` association. Where a constant is required, `sizeof` of such
    a type is not one. An interface's parameter of such a type cannot cross, and its result is an `NcResult`.
- **A size is evaluated once, when its declaration is reached, and kept.** A parameter's sizes are evaluated on entry
  to the function, in the order of the parameters, the outer size that the adjustment to a pointer drops included,
  as clang does. A `typedef` keeps the size it had when it was reached, whatever its operands do later. A type name
  in `sizeof`, a cast or `va_arg` has its sizes evaluated where the expression is. The sizes of one declarator are
  evaluated in the order they are written; C leaves that order unspecified. A size becomes an `unsigned long`, and a
  size of zero or below is not checked: the arithmetic gives what it gives
  ([Compiler.md](../Compiler.md#what-c-means-here)).
- **Each such array type is its own**, never shared between two declarators, and holds the local its size is kept in.
  It is compatible with any array type of a compatible element, and nothing checks at run time that two sizes agree.
- **What depends on the size is worked out at run time**: `sizeof` of such an array, and the stride of `+`, `-`, `[]`,
  `++`, `--`, `+=` and the difference of two pointers to one. `sizeof` evaluates its operand when the operand's type
  is such an array, so `sizeof *p++` steps `p`, and only then (C23 6.5.3.4). `sizeof` of a pointer to one is 8 and
  evaluates nothing.
- **A jump may not enter the scope of a variably modified name** (C23 6.8.6.1, 6.8.4.2): a `goto` into it, or a
  `switch` whose `case` or `default` follows such a declaration inside its body, is a bad jump. A jump out of the
  scope, or within it, is not.
- **The difference of two pointers to such arrays is tested in the suite and not as a compiler test**, because clang
  23 warns about it as a difference of zero-sized elements, which the reference build's `-Werror` refuses.

## What this forecloses

- A program that leans on clang's extensions to these — a statement expression in an initializer, `__auto_type`,
  or `__typeof__` spelled with underscores — does not compile.
- A `_BitInt` wider than 64 bits is refused, and widening the limit means arithmetic over more than one slot. A
  program that reads a bit-precise object's bytes, or writes it through them, gets what the representation above
  gives, which C does not promise and no test relies on.
- An array whose size is not constant is never an object: a program that declares `int a[n];` does not compile,
  and one that wants such storage takes it from `malloc` through a pointer to the array type.
