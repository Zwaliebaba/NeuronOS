// Tools/NccCore/CompileFault.h
//
// Why ncc refused its sources (Design/Compiler.md, "Errors and ceilings"). Each error is one number and one place, and
// no text (ADR-002): the words for each number are Describe's, for whoever shows the error to a person. A compile reads
// on past an error to the next statement, and returns every error it found, up to COMPILE_ERRORS_MAX (ADR-028).
//
// The numbers are fixed: the front shows each as its code, NCE and four digits, and a code once shown keeps its meaning.
// Each group has a hundred, and a new fault takes the next free number of its group.
#pragma once

#include "Tools/NccCore/Source.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::NccCore
{

enum class CompileFault : std::uint32_t
{
  None = 0,

  // The source set.
  NoSource = 101,          // no file of the set is to be compiled
  DuplicateFileName = 102, // two files of the set have one name
  BadEncoding = 103,       // bytes that are not UTF-8
  SourceTooLarge = 104,    // a file, or the set together, over its ceiling

  // Reading tokens (translation phases 1 to 3).
  UnterminatedComment = 201,
  UnterminatedCharacter = 202, // a character constant that does not end on its line
  UnterminatedString = 203,    // a string literal, or a header name, that does not end on its line
  StrayCharacter = 204,        // a character that begins no token: `@`, `$`, a backquote, a control character
  EmptyCharacter = 205,        // `''`

  // Directives.
  UnknownDirective = 301,
  BadDirective = 302,           // a directive that is not written as its grammar says
  IncludeNotFound = 303,        // no file of the set has the name
  IncludeTooDeep = 304,         // files that include each other more deeply than the ceiling
  ConditionalUnbalanced = 305,  // an `#else`, `#elif` or `#endif` without its `#if`, or an `#if` that does not end
  BadCondition = 306,           // the expression of an `#if` or an `#elif` is not one
  ConditionDividesByZero = 307, // a division or a remainder by zero in an `#if`
  ErrorDirective = 308,         // `#error`
  UnknownPragma = 309,          // every `#pragma` but `once`
  BadLineDirective = 310,

  // Macros.
  MacroRedefined = 401,     // defined again, and not the same as before
  BadMacroDefinition = 402, // a definition that is not written as its grammar says, or defines a name that can't be
  BadMacroCall = 403,       // too many or too few arguments, or a call that does not end
  BadStringize = 404,       // a `#` in a function-like macro that is not followed by a parameter
  BadPaste = 405,           // a `##` at either end of a replacement list, or one whose result is not one token
  BadVaOpt = 406,           // `__VA_OPT__` where it may not stand, or not written as `__VA_OPT__( ... )`
  ExpansionTooLarge = 407,  // a translation unit, or one macro's expansion, of more tokens than its ceiling

  // Tokens, read as C (translation phases 5 to 7).
  BadNumber = 501,        // a number that is not a C constant, or does not fit any type it may have
  BadEscape = 502,        // an escape sequence there is none of, or one whose value does not fit
  BadCharacter = 503,     // a character constant of more than one character, or one whose value does not fit
  StringsDoNotJoin = 504, // adjacent string literals whose prefixes differ and are not one with none
  UnexpectedToken = 505,  // something that does not belong where it stands
  ExpectedToken = 506,    // something that must stand here does not: a `;`, a `)`, a name

  // Declarations.
  BadDeclarationSpecifiers = 601, // specifiers that can't go together, or none where one is needed
  UnknownType = 602,              // a name that is no type, where a type is needed
  Redeclared = 603,               // declared again with another type, or another linkage, in the same scope
  Redefined = 604,                // defined twice: an object, a function, a struct, a label
  IncompleteType = 605,           // an object, a member or a value of a type whose size is not known
  BadArraySize = 606,             // an array's size that is not a positive integer constant, or not constant where C requires one
  BadBitField = 607,              // a bit-field
  BadInitializer = 608,           // an initializer that does not fit what it initializes
  BadAttribute = 609,             // an attribute ncc does not know, or one written wrongly, or where it can't stand
  StaticAssertFailed = 610,

  // Expressions and statements.
  UndeclaredName = 701,
  NotAnLvalue = 702,           // assigned to, incremented, or its address taken, and it is not an object
  NotModifiable = 703,         // a `const` object, an array, or a member of something `const`, written to
  IncompatibleTypes = 704,     // operands, or a value and what it is assigned to, that C does not let go together
  NotConstant = 705,           // where C needs a constant expression, and this is not one
  ConstantDividesByZero = 706, // a division or a remainder by zero in a constant expression C needs
  BadCall = 707,               // not a function, or not as many arguments as it has parameters
  BadMember = 708,             // no member of that name, or `.` on what is not a struct or a union
  BadJump = 709,               // `break` or `continue` outside what they belong to, a `case` outside a `switch`, a `goto`
                               // to a label the function does not have, or one that jumps into the scope of an identifier of
                               // variably modified type, as does a `case` or `default` label inside that scope
  DuplicateCase = 710,         // two `case`s of one value, or two `default`s, in one `switch`
  ResultDiscarded = 711,       // the result of a call of a `[[nodiscard]]` type or function is dropped
  ReturnMismatch = 712,        // a `return` with a value in a function that returns none, or the other way
  FollowsAnError = 713,        // a name an earlier error left undeclared: never reported, so that one mistake is one error

  // Joining the translation units.
  UndefinedName = 801,           // a name used where it is reached, and defined nowhere
  ConflictingDeclarations = 802, // two files declare one external name with types that do not agree

  // Interfaces (Design/Components.md, "Writing an interface").
  BadInterface = 901,    // an interface's operations, or its markers, not as the design says
  TypeCannotCross = 902, // a parameter or a result of an operation of a type that may not cross an interface
  PartlyDefined = 903,   // a component defines some of an interface's operations and not all of them
  NotImported = 904,     // `NC_IMPORT` of an interface this component does not import
  CallOutOfOrder = 905,  // a call that no state its import's handle can be in where it stands allows (ADR-026)
  BadRetry = 906,        // `NC_RETRY` or `NC_LOOK_UP` of what is not a call of an import's write across a splittable link

  // Built in.
  BadBuiltIn = 1001, // a function marked as built in that ncc does not know, or a call of one it can't make

  // What this stage of ncc does not build yet (Design/Compiler.md, "The stages").
  NotSupportedYet = 1101,

  // Ceilings (AGENTS.md R16).
  NestedTooDeeply = 1201,  // an expression, a statement or a declarator nested more deeply than the ceiling
  TooManySlots = 1202,     // a function needs more than 65,536 slots
  TooManyFunctions = 1203, // more than 65,535 functions
  OutOfRange = 1204,       // an offset, a size or a number that a field of P-code or of the component can't hold
  ComponentTooLarge = 1205 // a component, or its memory, larger than its ceiling
};

struct CompileError
{
  CompileFault fault = CompileFault::None;
  Place place; // file NO_FILE for a fault that belongs to no place
};

/// What a fault is, in words for whoever wrote the source.
[[nodiscard]] std::string_view Describe(CompileFault _fault) noexcept;

/// What ncc warns of: something C allows that is often a mistake (ADR-029). A warning does not stop a compile, and the
/// component is the same with it or without it. The numbers are fixed as the faults' are, and shown as NCW and four
/// digits.
enum class CompileWarningKind : std::uint32_t
{
  // Names.
  UnusedVariable = 101,  // a local object nothing names after its declaration
  UnusedParameter = 102, // a named parameter of a function definition that its body never names

  // Conversions.
  ConversionLosesValue = 201, // an implicit conversion to a type that can't hold every value of the one converted:
                              // narrower, of the other signedness, floating to integer, or to a narrower floating type

  // Statements.
  ImplicitFallthrough = 301, // a `case` or `default` label that the statement before it can run into

  // Comparisons.
  SignedUnsignedCompared = 401 // a comparison that converts a signed value to unsigned
};

struct CompileWarning
{
  CompileWarningKind kind = CompileWarningKind::UnusedVariable;
  Place place;
};

[[nodiscard]] std::string_view Describe(CompileWarningKind _kind) noexcept;

/// The most warnings one compile reports (AGENTS.md R16). Past it, the compile goes on and reports no more of them.
inline constexpr std::size_t COMPILE_WARNINGS_MAX = 1000;

/// The warnings a compile has found, in the order it found them, and no more than COMPILE_WARNINGS_MAX.
class WarningList
{
public:
  void Add(const CompileWarning& _warning);

  [[nodiscard]] bool IsTruncated() const noexcept
  {
    return m_isTruncated;
  }
  [[nodiscard]] const std::vector<CompileWarning>& Warnings() const noexcept
  {
    return m_warnings;
  }
  [[nodiscard]] std::vector<CompileWarning> Take() noexcept
  {
    return std::move(m_warnings);
  }

private:
  std::vector<CompileWarning> m_warnings;
  bool m_isTruncated = false;
};

/// The most errors one compile reports. It stops at the next one (ADR-028).
inline constexpr std::size_t COMPILE_ERRORS_MAX = 20;

/// The errors a compile has found, in the order it found them: no more than COMPILE_ERRORS_MAX, never FollowsAnError,
/// and never one just like the error before it.
class ErrorList
{
public:
  /// Adds `_error`. False when the list was full: there is one more error than it holds, and whoever found it stops.
  bool Add(const CompileError& _error);

  [[nodiscard]] bool IsStopped() const noexcept
  {
    return m_isStopped;
  }
  [[nodiscard]] bool IsEmpty() const noexcept
  {
    return m_errors.empty();
  }
  [[nodiscard]] std::size_t Count() const noexcept
  {
    return m_errors.size();
  }
  [[nodiscard]] const std::vector<CompileError>& Errors() const noexcept
  {
    return m_errors;
  }
  [[nodiscard]] std::vector<CompileError> Take() noexcept
  {
    return std::move(m_errors);
  }

private:
  std::vector<CompileError> m_errors;
  bool m_isStopped = false;
};

} // namespace Neuron::NccCore
