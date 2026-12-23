// Tools/NccCore/Program.h
//
// What the parser builds and every later phase reads (Design/Compiler.md, "The parser"): a tree of declarations,
// statements and expressions in which every expression has its type, every conversion C makes without being asked is a
// node of its own, every name is joined to its declaration, and every constant C requires has been worked out. The
// phases after the parser report no error of the language; what they can still refuse is a size, or what joining the
// translation units finds.
//
// Nodes live in vectors and name each other by index, and every translation unit of a compile is parsed into one
// Program. A list of nodes, such as a call's arguments, is a run of entries in one of the index vectors, named by its
// first entry and its count.
//
// Values. An expression is either an lvalue, which names an object, or a value. Every lvalue that is read is under a
// Load, an array under an ArrayToPointer, and a function under a FunctionAddress, so the generator never guesses which
// is meant. A value of struct or union type is the address of memory that holds it: a Load of such an lvalue is the
// lvalue's own address, and a call that returns one gives the address where the result was put.
#pragma once

#include "Tools/NccCore/Source.h"
#include "Tools/NccCore/TypeTable.h"

#include "PCode/CallAttempt.h"
#include "PCode/InterfaceEncoding.h"

#include <cstdint>
#include <deque>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::NccCore
{

using ExprId = std::uint32_t;
using StmtId = std::uint32_t;
using DeclId = std::uint32_t;

inline constexpr std::uint32_t NO_NODE = 0xFFFFFFFFu; // no expression, statement, declaration or initializer

/// How deeply an expression, a statement or a declarator may nest (Design/Compiler.md, "Errors and ceilings"). The
/// parser and the generator call themselves once for each level, so this is what keeps a compile inside a thread's
/// stack, which is 1 MiB on Windows. At 96 the deepest input, structs nested in structs, needs 294 KiB of stack built
/// by g++ at -O0 on Linux (measured with `ulimit -s`); at 256 it needed 717 KiB, and MSVC's Debug build overflowed.
/// It is above C23's least limits for parentheses and nested structs, 63, and below the one for blocks, 127 (ADR-012).
inline constexpr std::uint32_t NESTING_DEPTH_MAX = 96;

enum class ExprKind : std::uint8_t
{
  // A constant. `value` holds it: an integer, a character constant, an enum constant, `true`, `false`, `nullptr`,
  // `sizeof`, `alignof`. A signed type's value is sign-extended to 64 bits, an unsigned type's zero-extended.
  Integer,
  // A floating constant: `value` holds its bits, binary64 for double and long double and binary32 in the low half for
  // float, exactly as a slot holds it.
  Floating,

  // Lvalues.
  Object,          // `decl` names an object: a local, a parameter, or one with static storage
  String,          // `value` is the index of a string literal in Program::strings; of array type
  Dereference,     // `*first`: `first` is a value of pointer type
  Member,          // `first.m`: `first` is an lvalue or a value of struct or union type; `value` is the member's offset in bytes.
                   // `p->m` is a Member of a Dereference. An lvalue when `first` is one
  CompoundLiteral, // `(T){...}` in a function: `decl` is an unnamed local, initialized each time this is evaluated. One
                   // outside a function is an Object with static storage

  // Values.
  Load,              // what the lvalue `first` holds, of its type without qualifiers
  ArrayToPointer,    // the address of the first element of `first`, an lvalue of array type
  FunctionAddress,   // the function `decl`, as a pointer to it
  AddressOf,         // `&first`, the address of an lvalue; of pointer type
  Convert,           // `first` converted to this node's type, written or not: between arithmetic types, to or from a
                     // pointer, pointer to pointer, anything scalar to bool, anything to void
  Negate,            // `-first`, of the promoted type
  BitNot,            // `~first`, of the promoted type
  LogicalNot,        // `!first`: int, 1 if `first` is 0, else 0. `first` is a scalar
  Binary,            // `first op second`: see Operator
  PointerAdd,        // `first + second`: `first` a pointer to a complete object type, `second` an integer converted to
                     // long; the pointer moves by `second` elements. `p - i` is a PointerAdd of a Negate. An element that
                     // is a variable length array is as many bytes as the program works out when it runs
  PointerDifference, // `first - second`, two pointers to one complete type: how many elements apart, as long
  LogicalAnd,        // `first && second`: int, and `second` is evaluated only if `first` is not 0. Both are scalars
  LogicalOr,         // `first || second`: the same, `second` evaluated only if `first` is 0
  Conditional,       // `first ? second : third`; `second` and `third` are converted to this node's type
  Comma,             // `first, second`: the value of `second`
  Assign,            // `first = second`: `first` a modifiable lvalue, `second` converted to its type without qualifiers.
                     // The value of the node is what was stored
  CompoundAssign,    // `first op= second`, `first` evaluated once. See Operator and `operationType`
  PreIncrement,      // `++first`; and the three below, on a modifiable lvalue of a real, bool or pointer type.
  PreDecrement,      // A pointer moves by one element.
  PostIncrement,     // The value is what `first` held before.
  PostDecrement,     //
  Call,              // calls `first`, a value of type pointer to function, with the arguments, each converted to its
                     // parameter's type. The arguments are `arguments[argumentFirst ...]`
  ImportHandle,      // `NC_IMPORT(Type)`: the handle number of the import of the interface `type` points to
  VariableSize,      // `sizeof` of a variable length array type, `operationType`: its size in bytes, worked out as the program runs
                     // from the counts its hidden locals hold (ADR-023). Of type unsigned long
  VaArg              // `va_arg(first, type)`: `first` a modifiable lvalue of pointer type into a block of further
                     // arguments, 8 bytes each. The value is read from where it points, and it moves on by 8. A
                     // struct or a union is there as the address of a copy, and that address is the value
};

/// The operator of a Binary or a CompoundAssign.
///
/// For Add to BitXor, both operands have the node's type, which is what the usual arithmetic conversions gave; a shift's
/// operands are each promoted, and then the right one is converted to the left one's type. Only Add to Divide take a
/// floating type.
///
/// For Equal to GreaterEqual the node is int, 1 or 0, and both operands have one type: the arithmetic type the usual
/// conversions gave, or one pointer type (a null pointer constant is converted to the other's type, and `void*` and
/// another object pointer to `void*`), which is compared as an unsigned 64-bit number.
///
/// For a CompoundAssign, `operationType` is the type the operation is done in: the usual arithmetic conversions of
/// `first`'s promoted type and `second`'s, or for a shift `first`'s promoted type. `second` is converted to it, and the
/// result is converted back to `first`'s type. On a pointer, `+=` and `-=` have `operationType` the pointer's type and
/// `second` converted to long, and move the pointer by that many elements.
enum class Operator : std::uint8_t
{
  None,
  Add,
  Subtract,
  Multiply,
  Divide,
  Remainder,
  ShiftLeft,
  ShiftRight,
  BitAnd,
  BitOr,
  BitXor,
  Equal,
  NotEqual,
  Less,
  LessEqual,
  Greater,
  GreaterEqual
};

struct Expr
{
  ExprKind kind = ExprKind::Integer;
  Operator op = Operator::None;
  bool isLvalue = false;
  /// Call: other than First under `NC_RETRY` or `NC_LOOK_UP`, which take a call of a write on a splittable interface (ADR-047, ADR-116).
  PCode::CallAttempt attempt = PCode::CallAttempt::First;
  TypeId type = NO_TYPE;
  TypeId operationType = NO_TYPE; // CompoundAssign: see Operator. ImportHandle: the interface's struct type
  Place place;
  ExprId first = NO_NODE;
  ExprId second = NO_NODE;
  ExprId third = NO_NODE;
  std::uint64_t value = 0;    // Integer: the constant. Member: the offset (a bit-field's: its unit's). String: the literal's index
  std::uint8_t bitOffset = 0; // Member of a bit-field: its first bit in the unit of its type at `value`
  std::uint8_t bitWidth = 0;  // Member of a bit-field: its width; zero for a member that is not one
  DeclId decl = NO_NODE;      // Object, FunctionAddress
  std::uint32_t argumentFirst = 0;
  std::uint32_t argumentCount = 0;
};

enum class StmtKind : std::uint8_t
{
  Null,       // `;`
  Expression, // `expr;`
  Compound,   // `{ ... }`: the statements `children[childFirst ...]`
  If,         // `if (expr) body else otherwise`; `otherwise` is NO_NODE when there is no else
  While,      // `while (expr) body`
  DoWhile,    // `do body while (expr);`
  For,        // `for (init; expr; step) body`: `init` is a statement (a Declaration, an Expression or Null) or
              // NO_NODE, `expr` NO_NODE when there is no condition, `step` NO_NODE when there is none
  Switch,     // `switch (expr) body`: `expr` already promoted; its Case and Default statements are
              // `children[childFirst ...]`, in the order they stand
  Case,       // `case value: body`, `value` converted to the switch's type and held as an Integer's value is
  Default,    // `default: body`
  Break,      // `target` is the loop or the switch it leaves
  Continue,   // `target` is the loop it continues
  Return,     // `expr` converted to the function's return type, or NO_NODE
  Goto,       // `label` is the label's number in its function
  Label,      // `label: body`, `label` its number in its function
  Declaration // a local object `decl` with automatic storage, and its initializer if it has one. A static local and
              // a declaration of anything else is not a statement: it is a Null
};

struct Stmt
{
  StmtKind kind = StmtKind::Null;
  Place place;
  ExprId expr = NO_NODE;
  ExprId step = NO_NODE;
  StmtId init = NO_NODE;
  StmtId body = NO_NODE;
  StmtId otherwise = NO_NODE;
  StmtId target = NO_NODE;
  std::uint32_t childFirst = 0;
  std::uint32_t childCount = 0;
  std::uint64_t value = 0;
  std::uint32_t label = 0;
  DeclId decl = NO_NODE;
  bool isFallthrough = false; // Null: `[[fallthrough]];`
};

/// A piece of an object's first value. The object is first all zeros, whatever its storage, when it has an
/// initializer in braces or is an array; then each piece is written at its offset, in order.
enum class PieceKind : std::uint8_t
{
  Value, // `value` converted to `type`, written at the offset. A value of struct or union type is copied
  Bytes, // the first `byteCount` bytes of the string literal `stringIndex`, written at the offset
  Zero   // `byteCount` zero bytes at the offset: a designated initializer that starts a subobject afresh
};

struct InitPiece
{
  PieceKind kind = PieceKind::Value;
  std::uint64_t offsetBytes = 0;
  TypeId type = NO_TYPE;
  ExprId value = NO_NODE;
  std::uint32_t stringIndex = 0;
  std::uint64_t byteCount = 0;
  std::uint8_t bitOffset = 0; // a Value for a bit-field: as Expr's, in the unit of `type` at the offset
  std::uint8_t bitWidth = 0;
};

struct Initializer
{
  std::uint32_t pieceFirst = 0; // the pieces are `pieces[pieceFirst ...]`
  std::uint32_t pieceCount = 0;
  bool isBraced = false;
};

enum class DeclKind : std::uint8_t
{
  Object,
  Function,
  Typedef,
  EnumConstant
};

enum class Linkage : std::uint8_t
{
  None,
  Internal,
  External
};

/// What an attribute after a parameter of an operation says (Design/Components.md, "Writing an interface").
enum class ParameterMarkerKind : std::uint8_t
{
  None,
  Count, // `NC_COUNT(count)`: a counted array, and `countParameter` holds how many
  Room,  // `NC_ROOM(room, outCount)`: a counted-array result
  Lend,  // `NC_LEND`
  Give   // `NC_GIVE`
};

struct ParameterMarker
{
  ParameterMarkerKind kind = ParameterMarkerKind::None;
  std::uint32_t countParameter = 0;    // Count: the parameter's place in the function's list, from 0
  std::uint32_t roomParameter = 0;     // Room: the same for the room
  std::uint32_t outCountParameter = 0; // Room: and for where the count is written
  Place place;
};

/// One `NC_PROTOCOL(from, done, none)`, as numbers.
struct ProtocolMarker
{
  std::uint32_t fromState = 0;
  std::uint32_t stateWhenDone = 0;
  std::uint32_t stateWhenNone = 0;
};

/// What the attributes after a function's parameters say when it is an operation of an interface.
struct OperationMarker
{
  bool isOperation = false;
  PCode::OperationKind kind = PCode::OperationKind::Write; // `NC_READ` or `NC_WRITE`
  std::vector<ProtocolMarker> protocol;                    // empty: allowed in every state, and changes none
  Place place;
};

struct Decl
{
  DeclKind kind = DeclKind::Object;
  std::string_view name;
  TypeId type = NO_TYPE;
  Place place;            // where it was first declared
  Place definitionPlace;  // where it was defined, if it was
  std::uint32_t unit = 0; // its translation unit, by index in Program::units
  Linkage linkage = Linkage::None;
  bool hasStaticStorage = false; // an object at file scope, or `static` in a block
  bool isDefined = false;        // a function with its body; an object with an initializer, or a tentative definition
  bool isParameter = false;
  bool isAddressTaken = false; // `&` was applied to it, directly or through a member
  bool isConstexpr = false;
  bool isNodiscard = false;
  bool isBuiltIn = false;       // `[[nc::builtin]]`
  bool isNoreturn = false;      // a function declared `_Noreturn` or `[[noreturn]]`
  bool isMaybeUnused = false;   // `[[maybe_unused]]`
  bool isUsed = false;          // an object something has named since it was declared
  std::uint64_t alignBytes = 0; // an object's `alignas`, when it is stricter than its type's; zero otherwise

  std::int64_t value = 0; // EnumConstant: its value

  // A function.
  StmtId body = NO_NODE;            // its body, a Compound, if it is defined
  std::uint32_t parameterFirst = 0; // its parameters' declarations are `parameters[parameterFirst ...]`, if defined
  std::uint32_t parameterCount = 0;
  std::uint32_t localFirst = 0; // the declarations of its locals with automatic storage are `locals[localFirst ...]`
  std::uint32_t localCount = 0;
  std::uint32_t labelCount = 0;
  OperationMarker operation;
  std::vector<ParameterMarker> parameterMarkers; // one for each parameter, if it is an operation

  // An object, of either storage.
  std::uint32_t initializer = NO_NODE; // its first value, as an index in Program::initializers, or NO_NODE
};

struct StringLiteral
{
  std::string bytes; // with the zero byte that ends it
  TypeId type = NO_TYPE;
  Place place;
};

/// A translation unit: its file, and its declarations at file scope and its block-scope statics, one entry for each
/// thing declared, in the order they were first declared. A function's definition and an object's are in the Decl.
struct TranslationUnit
{
  std::uint32_t file = NO_FILE;
  std::vector<DeclId> declarations;
};

struct Program
{
  TypeTable types;

  std::vector<Expr> expressions;
  std::vector<ExprId> arguments;
  std::vector<Stmt> statements;
  std::vector<StmtId> children;
  std::vector<Decl> declarations;
  std::vector<DeclId> parameters;
  std::vector<DeclId> locals;
  std::vector<InitPiece> pieces;
  std::vector<Initializer> initializers;
  std::deque<StringLiteral> strings;
  std::vector<TranslationUnit> units;
};

} // namespace Neuron::NccCore
