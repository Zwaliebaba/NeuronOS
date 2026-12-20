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

## What this forecloses

- A program that leans on clang's extensions to these — a statement expression in an initializer, `__auto_type`,
  or `__typeof__` spelled with underscores — does not compile.
