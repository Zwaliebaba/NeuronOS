// Tools/NccCore/CompileFault.h
//
// Why ncc refused its sources (Design/Compiler.md, "Errors and ceilings"). A compile stops at the first fault and
// returns it with the place it was found at: one number and one place, and no text (ADR-002). The words for each
// number are Describe's, for whoever shows the fault to a person.
#pragma once

#include "Tools/NccCore/Source.h"

#include <cstdint>
#include <string_view>

namespace Neuron::NccCore
{

enum class CompileFault : std::uint32_t
{
  None = 0,

  // The source set.
  NoSource,          // no file of the set is to be compiled
  DuplicateFileName, // two files of the set have one name
  BadEncoding,       // bytes that are not UTF-8
  SourceTooLarge,    // a file, or the set together, over its ceiling

  // Reading tokens (translation phases 1 to 3).
  UnterminatedComment,
  UnterminatedCharacter, // a character constant that does not end on its line
  UnterminatedString,    // a string literal, or a header name, that does not end on its line
  StrayCharacter,        // a character that begins no token: `@`, `$`, a backquote, a control character
  EmptyCharacter,        // `''`

  // Directives.
  UnknownDirective,
  BadDirective,           // a directive that is not written as its grammar says
  IncludeNotFound,        // no file of the set has the name
  IncludeTooDeep,         // files that include each other more deeply than the ceiling
  ConditionalUnbalanced,  // an `#else`, `#elif` or `#endif` without its `#if`, or an `#if` that does not end
  BadCondition,           // the expression of an `#if` or an `#elif` is not one
  ConditionDividesByZero, // a division or a remainder by zero in an `#if`
  ErrorDirective,         // `#error`
  UnknownPragma,          // every `#pragma` but `once`
  BadLineDirective,

  // Macros.
  MacroRedefined,     // defined again, and not the same as before
  BadMacroDefinition, // a definition that is not written as its grammar says, or defines a name that can't be
  BadMacroCall,       // too many or too few arguments, or a call that does not end
  BadStringize,       // a `#` in a function-like macro that is not followed by a parameter
  BadPaste,           // a `##` at either end of a replacement list, or one whose result is not one token
  BadVaOpt,           // `__VA_OPT__` where it may not stand, or not written as `__VA_OPT__( ... )`
  ExpansionTooLarge,  // a translation unit, or one macro's expansion, of more tokens than its ceiling

  // Tokens, read as C (translation phases 5 to 7).
  BadNumber,        // a number that is not a C constant, or does not fit any type it may have
  BadEscape,        // an escape sequence there is none of, or one whose value does not fit
  BadCharacter,     // a character constant of more than one character, or one whose value does not fit
  StringsDoNotJoin, // adjacent string literals whose prefixes differ and are not one with none
  UnexpectedToken,  // something that does not belong where it stands
  ExpectedToken,    // something that must stand here does not: a `;`, a `)`, a name

  // Declarations.
  BadDeclarationSpecifiers, // specifiers that can't go together, or none where one is needed
  UnknownType,              // a name that is no type, where a type is needed
  Redeclared,               // declared again with another type, or another linkage, in the same scope
  Redefined,                // defined twice: an object, a function, a struct, a label
  IncompleteType,           // an object, a member or a value of a type whose size is not known
  BadArraySize,             // an array's size that is not a positive integer constant, or not constant where C requires one
  BadBitField,              // a bit-field
  BadInitializer,           // an initializer that does not fit what it initializes
  BadAttribute,             // an attribute ncc does not know, or one written wrongly, or where it can't stand
  StaticAssertFailed,

  // Expressions and statements.
  UndeclaredName,
  NotAnLvalue,           // assigned to, incremented, or its address taken, and it is not an object
  NotModifiable,         // a `const` object, an array, or a member of something `const`, written to
  IncompatibleTypes,     // operands, or a value and what it is assigned to, that C does not let go together
  NotConstant,           // where C needs a constant expression, and this is not one
  ConstantDividesByZero, // a division or a remainder by zero in a constant expression C needs
  BadCall,               // not a function, or not as many arguments as it has parameters
  BadMember,             // no member of that name, or `.` on what is not a struct or a union
  BadJump,               // `break` or `continue` outside what they belong to, a `case` outside a `switch`, a `goto`
                         // to a label the function does not have, or one that jumps into the scope of an identifier of
                         // variably modified type, as does a `case` or `default` label inside that scope
  DuplicateCase,         // two `case`s of one value, or two `default`s, in one `switch`
  ResultDiscarded,       // the result of a call of a `[[nodiscard]]` type or function is dropped
  ReturnMismatch,        // a `return` with a value in a function that returns none, or the other way

  // Joining the translation units.
  UndefinedName,           // a name used where it is reached, and defined nowhere
  ConflictingDeclarations, // two files declare one external name with types that do not agree

  // Interfaces (Design/Components.md, "Writing an interface").
  BadInterface,    // an interface's operations, or its markers, not as the design says
  TypeCannotCross, // a parameter or a result of an operation of a type that may not cross an interface
  PartlyDefined,   // a component defines some of an interface's operations and not all of them
  NotImported,     // `NC_IMPORT` of an interface this component does not import
  CallOutOfOrder,  // a call that no state its import's handle can be in where it stands allows (ADR-026)

  // Built in.
  BadBuiltIn, // a function marked as built in that ncc does not know, or a call of one it can't make

  // What this stage of ncc does not build yet (Design/Compiler.md, "The stages").
  NotSupportedYet,

  // Ceilings (AGENTS.md R16).
  NestedTooDeeply,  // an expression, a statement or a declarator nested more deeply than the ceiling
  TooManySlots,     // a function needs more than 65,536 slots
  TooManyFunctions, // more than 65,535 functions
  OutOfRange,       // an offset, a size or a number that a field of P-code or of the component can't hold
  ComponentTooLarge // a component, or its memory, larger than its ceiling
};

struct CompileError
{
  CompileFault fault = CompileFault::None;
  Place place; // file NO_FILE for a fault that belongs to no place
};

/// What a fault is, in words for whoever wrote the source.
[[nodiscard]] std::string_view Describe(CompileFault _fault) noexcept;

} // namespace Neuron::NccCore
