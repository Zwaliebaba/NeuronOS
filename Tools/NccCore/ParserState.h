// Tools/NccCore/ParserState.h
//
// The parser's own state, shared by the files that make it up (Parser.cpp, ParserDeclarations.cpp, ParserAttributes.cpp,
// ParserExpressions.cpp, ParserInitializers.cpp and ParserStatements.cpp). Nothing outside the parser includes it.
//
// Every function that can fail returns a std::expected and stops at the first fault (ADR-002). The loops over block
// items, over the members of a struct and over external declarations catch a fault, report it and skip to where the
// next item can begin (ADR-028), which puts back what the failed one left pushed. Every recursion counts
// its depth against NESTING_DEPTH_MAX, and so does the height of every expression it builds, so that a tree the parser
// hands over is never deeper than a later phase may recurse.
#pragma once

#include "Tools/NccCore/Parser.h"
#include "Tools/NccCore/ParserLiterals.h"
#include "Tools/NccCore/Program.h"

#include "PCode/InterfaceEncoding.h"

#include <cstdint>
#include <expected>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::NccCore
{

template <typename T> using Result = std::expected<T, CompileError>;
using Failure = std::unexpected<CompileError>;

/// The most bytes an object, or an array type, may have (Design/Compiler.md, "Errors and ceilings").
inline constexpr std::uint64_t OBJECT_SIZE_MAX_BYTES = std::uint64_t{1} << 48u;

/// `_value` as the integer type `_type` holds it: its low bits, sign-extended or zero-extended to 64 bits.
[[nodiscard]] std::uint64_t NormalizeInteger(const TypeTable& _types, std::uint64_t _value, TypeId _type) noexcept;

/// The value `_bits` of the arithmetic type `_from` converted to the arithmetic type `_to`, as the instructions the
/// generator emits for it would convert it (Design/Components.md, "The P-code machine"): rounded to nearest, a
/// floating number saturating into an integer, and a result that is not a number given its one bit pattern.
[[nodiscard]] std::uint64_t ConvertConstant(const TypeTable& _types, std::uint64_t _bits, TypeId _from, TypeId _to) noexcept;

enum class StorageClass : std::uint8_t
{
  None,
  Typedef,
  Extern,
  Static,
  Auto,
  Register
};

/// Where an attribute sequence stands, which says which attributes it may hold.
enum class AttributePlace : std::uint8_t
{
  Declaration,    // the start of a declaration, among its specifiers, or after a declarator's name
  StructTag,      // between `struct` and its tag
  EnumTag,        // between `enum` and its tag
  FunctionSuffix, // after a function declarator's parameter list
  Parameter,      // after the name of a parameter
  Other           // anywhere else the grammar allows one
};

/// What the attributes of one sequence, or of several in a row, said.
struct Attributes
{
  bool any = false;
  Place place; // the first

  bool isNodiscard = false;
  Place nodiscardPlace;

  bool isBuiltIn = false;
  Place builtInPlace;

  bool isMaybeUnused = false; // `[[maybe_unused]]`
  bool isFallthrough = false; // `[[fallthrough]]`
  bool isNoreturn = false;    // `[[noreturn]]` or `[[_Noreturn]]`

  bool hasInterface = false;
  PCode::LinkKind linkKind = PCode::LinkKind::Fused;
  Place interfacePlace;
  bool hasStates = false;
  TypeId statesType = NO_TYPE;
  Place statesPlace;

  bool hasRead = false;
  bool hasWrite = false;
  Place operationPlace;
  bool hasProtocol = false;
  std::vector<ProtocolMarker> protocol;
  Place protocolPlace;

  ParameterMarkerKind markerKind = ParameterMarkerKind::None;
  Place markerPlace;
  std::string_view markerNames[2];
  Place markerNamePlaces[2];
};

struct ParameterInfo
{
  std::string_view name;
  Place place;
  TypeId type = NO_TYPE; // as declared and adjusted, with its qualifiers
  Attributes attributes;
  bool isRegister = false;
  DeclId decl = NO_NODE;        // the parameter, declared where its list is read so that a later size can name it
  std::vector<ExprId> sizes;    // what a function's entry evaluates for it: each count of a variable length array type it holds
  bool hasUnsizedArray = false; // `[*]` is somewhere in it
};

enum class OpKind : std::uint8_t
{
  Pointer,
  Array,
  Function
};

/// One step of a declarator, applied to the type it declares in the order they are listed.
struct DeclaratorOp
{
  OpKind kind = OpKind::Pointer;
  Place place;
  std::uint8_t qualifiers = 0;               // a pointer's own qualifiers; for an array of a parameter, the pointer's
  bool isStatic = false;                     // an array's `static` in a parameter
  std::uint64_t count = ARRAY_COUNT_UNKNOWN; // an array's number of elements, or ARRAY_COUNT_VARIABLE
  ExprId sizeExpr = NO_NODE;                 // an array of ARRAY_COUNT_VARIABLE: its size, an integer; NO_NODE for `[*]`
  std::vector<ParameterInfo> parameters;     // a function's
  bool isVariadic = false;
  Place variadicPlace;
  Attributes attributes;                // those after it
  std::vector<ParameterMarker> markers; // a function's, one for each parameter, resolved
  bool hasMarkers = false;
};

struct Declarator
{
  std::string_view name;
  Place place; // the name, or where it would stand
  bool hasName = false;
  Attributes attributes; // those after the name
  std::vector<DeclaratorOp> ops;
};

/// What a statement is, from its first tokens.
enum class StatementStart : std::uint8_t
{
  Attributes,
  Labeled,
  If,
  While,
  Do,
  For,
  Switch,
  Case,
  Default,
  Break,
  Continue,
  Return,
  Goto,
  Compound,
  Null,
  Expression
};

/// The words of a run of declaration specifiers that ParseSpecifiers has read so far.
struct SpecifierWords
{
  int voidCount = 0;
  int charCount = 0;
  int shortCount = 0;
  int intCount = 0;
  int longCount = 0;
  int signedCount = 0;
  int unsignedCount = 0;
  int boolCount = 0;
  int floatCount = 0;
  int doubleCount = 0;
  int bitIntCount = 0; // `_BitInt(N)`, with N in bitIntWidth
  std::uint32_t bitIntWidth = 0;
  Place bitIntPlace;     // where its width was written
  bool hasOther = false; // a struct, an enum or a typedef name
  bool sawAuto = false;
  Place autoPlace;
  Place typePlace;
  bool hasTypeWord = false;
  TypeId otherType = NO_TYPE;
};

/// The strictest `alignas` ncc takes: a page of the memory. An object on the stack may ask for no more than 16, which
/// is what every frame is aligned to (ADR-018).
inline constexpr std::uint64_t ALIGNMENT_MAX_BYTES = 4096;
inline constexpr std::uint64_t AUTOMATIC_ALIGNMENT_MAX_BYTES = 16;

enum class SpecifierContext : std::uint8_t
{
  Declaration,
  Member,    // a specifier-qualifier list: no storage class, no function specifier
  Parameter, // `register` only
  TypeName
};

struct Specifiers
{
  StorageClass storage = StorageClass::None;
  Place storagePlace;
  bool isConstexpr = false;
  Place constexprPlace;
  bool isInline = false;
  bool isNoreturn = false;
  bool hasType = false;
  TypeId type = NO_TYPE; // without qualifiers
  std::uint8_t qualifiers = 0;
  Attributes attributes;
  Place place;              // the first token
  bool declaresTag = false; // `struct S`, or `enum E`, which the declaration names
  bool tagIsNamed = false;
  std::uint64_t alignBytes = 0; // the strictest `alignas` among them; zero when there is none, or each was zero
  bool hasAlignas = false;
  Place alignasPlace;
  bool infersType = false; // `auto` and no type: each declarator's type is its initializer's (C23 6.7.10)
  Place autoPlace;
};

struct ConstantValue
{
  std::uint64_t value = 0;
  TypeId type = NO_TYPE;
  Place place;
};

struct LabelInfo
{
  std::uint32_t number = 0;
  bool isDefined = false;
  Place firstUse;
  std::vector<std::uint32_t> variablyModified; // where it is defined: the variably modified identifiers in scope there
  std::vector<std::pair<Place, std::vector<std::uint32_t>>>
    jumps; // each `goto` to it before it is defined: where it stands, and the same there
};

struct SwitchContext
{
  std::uint32_t variablyModifiedCount = 0; // how many variably modified identifiers had been declared when it began
  StmtId id = NO_NODE;
  TypeId type = NO_TYPE;
  std::vector<std::uint64_t> values;
  bool hasDefault = false;
  std::vector<StmtId> cases;
};

struct FunctionContext
{
  bool isActive = false;
  std::size_t recoveriesAtStart = 0; // the parser's count of recoveries when its body began: more, and it had an error
  TypeId returnType = NO_TYPE;
  std::map<std::string_view, LabelInfo> labels;
  std::vector<SwitchContext> switches;
  std::vector<StmtId> breakTargets;
  std::vector<StmtId> continueTargets;
};

struct Scope
{
  std::map<std::string_view, DeclId> names;
  std::set<std::string_view> poisoned; // names a declaration that failed would have declared (ADR-028)
  std::map<std::string_view, TypeId> tags;
  std::size_t variablyModifiedMark = 0; // how many variably modified identifiers were in scope when it began
};

/// What the initializer being read is building.
struct InitState
{
  std::vector<InitPiece> pieces;
  bool isStatic = false;
  bool hasDesignator = false; // once one is read, an initializer may write a subobject a second time
  std::uint8_t bitOffset = 0; // the bit-field the next scalar is for, if it is one: see InitPiece
  std::uint8_t bitWidth = 0;
};

/// Where a brace-enclosed list stands: the aggregate, and the subobject of it the next initializer is for. A designator
/// makes a chain of these, from the list's own object down to the one it names (C23 6.7.10).
struct InitLevel
{
  TypeId type = NO_TYPE;
  std::uint64_t offsetBytes = 0;
  std::uint64_t index = 0;
  bool isDone = false; // a union, once one of its members is initialized
};

/// Where a parser that met an error goes on from.
enum class RecoveryLevel : std::uint8_t
{
  Block,   // a block item, or a member of a struct: never past the `}` that ends the block, or the struct
  External // an external declaration: a `}` with no `{` is skipped
};

/// The parser's state where a block item, a member or an external declaration began: what a recovery puts back.
struct RecoveryMark
{
  std::size_t position = 0;
  std::size_t scopeCount = 0;
  std::size_t variablyModifiedCount = 0;
  std::size_t pendingSizeCount = 0;
  std::size_t switchCount = 0;
  std::size_t breakTargetCount = 0;
  std::size_t continueTargetCount = 0;
  std::uint32_t prototypeDepth = 0;
  bool sawUnsizedArray = false;
  std::string_view inferredName;
  bool startsDeclaration = false; // what began there is a declaration, whose names a failure poisons
};

class DepthScope
{
public:
  explicit DepthScope(std::uint32_t& _counter) noexcept
    : m_counter(_counter)
  {
    ++m_counter;
  }
  ~DepthScope()
  {
    --m_counter;
  }
  DepthScope(const DepthScope&) = delete;
  DepthScope& operator=(const DepthScope&) = delete;

private:
  std::uint32_t& m_counter;
};

class ParserState
{
public:
  ParserState(const TokenList& _tokens, std::uint32_t _file, Program& _program, ErrorList& _errors, WarningList& _warnings) noexcept;

  void Run() noexcept;

private:
  // ---- Parser.cpp: tokens, scopes, nodes -------------------------------------------------------------------------
  [[nodiscard]] const Token& Peek(std::size_t _ahead = 0) const noexcept;
  const Token& Take() noexcept;
  [[nodiscard]] bool IsPunct(Punctuator _punctuator, std::size_t _ahead = 0) const noexcept;
  [[nodiscard]] bool IsWord(std::string_view _text, std::size_t _ahead = 0) const noexcept;
  [[nodiscard]] bool IsName(std::size_t _ahead = 0) const noexcept;
  [[nodiscard]] bool IsAttributeStart(std::size_t _ahead = 0) const noexcept;
  [[nodiscard]] bool StartsTypeName(std::size_t _ahead = 0) const noexcept;
  [[nodiscard]] bool StartsDeclaration() const noexcept;
  [[nodiscard]] Result<Place> Expect(Punctuator _punctuator) noexcept;
  [[nodiscard]] static Failure Fault(CompileFault _fault, const Place& _place) noexcept;
  [[nodiscard]] Failure FaultHere(CompileFault _fault) const noexcept;
  [[nodiscard]] Result<void> EnterNesting(const Place& _place) const noexcept;
  [[nodiscard]] const Token& TokenAt(std::size_t _index) const noexcept;

  // ---- Parser.cpp: going on after an error (ADR-028) ---------------------------------------------------------------
  [[nodiscard]] RecoveryMark Mark(bool _startsDeclaration) const noexcept;
  /// Reports `_error`, puts the state back as `_mark` holds it, and skips what is left of what failed. False when the
  /// parser is to stop: the list of errors is full.
  [[nodiscard]] bool Recover(const CompileError& _error, const RecoveryMark& _mark, RecoveryLevel _level);
  void SkipFailed(std::size_t _start, RecoveryLevel _level) noexcept;
  [[nodiscard]] bool OpensBody(std::size_t _brace, std::size_t _start) const noexcept;
  void Poison(const CompileError& _error, const RecoveryMark& _mark);
  [[nodiscard]] bool IsPoisoned(std::string_view _name) const noexcept;

  // ---- ParserWarnings.cpp (ADR-029) ------------------------------------------------------------------------------
  void Warn(CompileWarningKind _kind, const Place& _place);
  /// Warns of each local object, or named parameter, of `_scope` that nothing named; not in a body with an error.
  void WarnUnused(const Scope& _scope);
  /// Warns when converting `_value` to the arithmetic type `_target`, as by assignment, may change its value.
  void WarnConversion(ExprId _value, TypeId _target, const Place& _place);
  /// Warns when comparing `_left` with `_right` converts a signed value to unsigned.
  void WarnSignedComparison(ExprId _left, ExprId _right, const Place& _place);
  /// Warns of each `case` or `default` of the switch body `_body` that the statement before it can run into.
  void WarnFallthrough(StmtId _body);
  [[nodiscard]] bool MayCompleteNormally(StmtId _statement) const noexcept;

  void PushScope();
  void PopScope() noexcept;
  [[nodiscard]] Scope& CurrentScope() noexcept;
  [[nodiscard]] bool IsFileScope() const noexcept;
  [[nodiscard]] DeclId LookupName(std::string_view _name) const noexcept;
  [[nodiscard]] TypeId LookupTag(std::string_view _tag) const noexcept;
  [[nodiscard]] bool IsTypedefName(std::string_view _name) const noexcept;

  [[nodiscard]] Decl& D(DeclId _id) noexcept
  {
    return m_program.declarations[_id];
  }
  [[nodiscard]] const Decl& D(DeclId _id) const noexcept
  {
    return m_program.declarations[_id];
  }
  [[nodiscard]] Expr& E(ExprId _id) noexcept
  {
    return m_program.expressions[_id];
  }
  [[nodiscard]] const Expr& E(ExprId _id) const noexcept
  {
    return m_program.expressions[_id];
  }
  [[nodiscard]] Stmt& S(StmtId _id) noexcept
  {
    return m_program.statements[_id];
  }
  [[nodiscard]] TypeTable& T() noexcept
  {
    return m_program.types;
  }
  [[nodiscard]] const TypeTable& T() const noexcept
  {
    return m_program.types;
  }

  [[nodiscard]] DeclId NewDecl(DeclKind _kind, std::string_view _name, TypeId _type, const Place& _place);
  void ListInUnit(DeclId _id);
  [[nodiscard]] ExprId NewExpr(const Expr& _expr);
  [[nodiscard]] StmtId NewStmt(StmtKind _kind, const Place& _place);
  [[nodiscard]] bool IsDesignator(ExprId _id) const noexcept;
  [[nodiscard]] bool IsCast(ExprId _id) const noexcept;
  void SetDesignator(ExprId _id, bool _value) noexcept;
  [[nodiscard]] Result<void> CheckHeight(const Place& _place) const noexcept;
  [[nodiscard]] Result<void> CheckTypeDepth(TypeId _type, const Place& _place);
  [[nodiscard]] Result<void> CheckObjectSize(TypeId _type, const Place& _place) const noexcept;

  [[nodiscard]] std::uint8_t EffectiveQualifiers(TypeId _type) const noexcept;
  [[nodiscard]] TypeId StripQualifiers(TypeId _type);
  [[nodiscard]] bool HasConstMember(TypeId _type) const noexcept;
  [[nodiscard]] Result<void> FinishUnit();

  // ---- ParserAttributes.cpp ----------------------------------------------------------------------------------------
  [[nodiscard]] Result<Attributes> ParseAttributeSequence();
  [[nodiscard]] Result<void> ParseOneAttribute(Attributes& _into);
  [[nodiscard]] Result<void> ParseStandardArguments(const Token& _name);
  [[nodiscard]] Result<void> CheckAttributes(const Attributes& _attributes, AttributePlace _where) const noexcept;
  static void MergeAttributes(Attributes& _into, Attributes&& _from);

  // ---- ParserDeclarations.cpp ------------------------------------------------------------------------------------
  [[nodiscard]] Result<void> ParseExternalDeclaration();
  [[nodiscard]] Result<void> ParseDeclaration(std::vector<StmtId>* _statements, Attributes _leading);
  [[nodiscard]] Result<void> ParseInferredDeclaration(const Specifiers& _specifiers, std::vector<StmtId>* _statements);
  void ListDeclaration(std::vector<StmtId>* _statements, DeclId _decl, const Place& _place);
  [[nodiscard]] Result<void> ParseStaticAssert();
  [[nodiscard]] Result<Specifiers> ParseSpecifiers(SpecifierContext _context);
  [[nodiscard]] Result<void> ParseTagSpecifier(Specifiers& _specifiers, SpecifierWords& _words);
  [[nodiscard]] Result<bool> TakeSpecifierWord(SpecifierContext _context, Specifiers& _specifiers, SpecifierWords& _words);
  [[nodiscard]] Result<void> ResolveSpecifiers(SpecifierContext _context, Specifiers& _specifiers, const SpecifierWords& _words);
  [[nodiscard]] Result<TypeId> ParseStructSpecifier(Specifiers& _specifiers);
  [[nodiscard]] Result<TypeId> ParseStructHead(Specifiers& _specifiers, Place& _tagPlace);
  [[nodiscard]] Result<void> ParseStructBody(TypeId _record, const Place& _place);
  [[nodiscard]] Result<void> ParseMemberDeclaration(std::vector<Member>& _members);
  [[nodiscard]] Result<void> ParseMemberDeclarators(const Specifiers& _specifiers, std::vector<Member>& _members);
  [[nodiscard]] Result<void> ParseAlignas(SpecifierContext _context, Specifiers& _specifiers);
  [[nodiscard]] Result<void> ParseBitIntWord(SpecifierWords& _words);
  [[nodiscard]] Result<void> CheckAlignas(const Specifiers& _specifiers, TypeId _type, bool _isAutomatic);
  [[nodiscard]] Result<void> AddAnonymousMember(const Specifiers& _specifiers, std::vector<Member>& _members);
  [[nodiscard]] bool HasMemberNamed(const std::vector<Member>& _members, std::string_view _name) const noexcept;
  [[nodiscard]] bool FindMemberPath(const std::vector<Member>& _members, std::string_view _name, std::vector<Member>& _path) const;
  [[nodiscard]] Result<TypeId> ParseEnumSpecifier(Specifiers& _specifiers);
  [[nodiscard]] Result<void> ParseEnumBody(TypeId _enum, bool _isFixed);
  [[nodiscard]] Result<Declarator> ParseDeclarator(bool _abstractAllowed);
  [[nodiscard]] Result<void> ParseDeclaratorPointers(std::vector<DeclaratorOp>& _prefix);
  [[nodiscard]] Result<void> ParseDeclaratorName(Declarator& _declarator);
  [[nodiscard]] Result<void> FinishDeclarator(Declarator& _declarator, std::vector<DeclaratorOp>& _prefix,
                                              std::vector<DeclaratorOp>& _inner);
  [[nodiscard]] Result<void> ParseArraySuffix(DeclaratorOp& _op);
  [[nodiscard]] Result<void> ParseFunctionSuffix(DeclaratorOp& _op);
  [[nodiscard]] Result<ParameterInfo> ParseParameter();
  [[nodiscard]] bool IsNestedDeclaratorStart() const noexcept;
  [[nodiscard]] Result<TypeId> ApplyDeclarator(TypeId _base, const Declarator& _declarator, bool _isParameter);
  [[nodiscard]] Result<TypeId> ParseTypeName();
  [[nodiscard]] Result<TypeId> ParseTypeof();
  [[nodiscard]] Result<TypeId> MakeVariableArray(TypeId _element, const DeclaratorOp& _op);
  /// The evaluations of variable length array counts that the types read since `_base` call for, taken off the list
  /// of those waiting; and an expression that does them first.
  [[nodiscard]] std::vector<ExprId> TakeSizes(std::size_t _base);
  [[nodiscard]] ExprId WithSizes(std::size_t _base, ExprId _expr);
  void ListSizes(std::vector<StmtId>* _statements, const std::vector<ExprId>& _sizes);
  /// An identifier of variably modified type has come into scope; and a refusal of a type where C allows none.
  void NoteVariablyModified(TypeId _type);
  [[nodiscard]] Result<void> CheckVariablyModifiedDeclaration(const Specifiers& _specifiers, TypeId _type, bool _isFunction,
                                                              const Place& _place) const noexcept;
  [[nodiscard]] bool IsVariablyModifiedJump(const std::vector<std::uint32_t>& _from, const std::vector<std::uint32_t>& _to) const noexcept;
  [[nodiscard]] Result<TypeId> BaseType(const Specifiers& _specifiers);
  [[nodiscard]] Result<DeclId> DeclareTypedef(const Declarator& _declarator, TypeId _type);
  [[nodiscard]] Result<DeclId> DeclareFunction(const Specifiers& _specifiers, const Declarator& _declarator, TypeId _type);
  [[nodiscard]] Result<DeclId> DeclareObject(const Specifiers& _specifiers, const Declarator& _declarator, TypeId _type,
                                             bool _hasInitializer);
  [[nodiscard]] Result<void> SetOperation(DeclId _function, const Specifiers& _specifiers, const Declarator& _declarator);
  [[nodiscard]] Result<void> ParseFunctionDefinition(const Specifiers& _specifiers, const Declarator& _declarator, TypeId _type);
  [[nodiscard]] Result<void> ResolveMarkers(DeclaratorOp& _op);

  // ---- ParserExpressions.cpp -------------------------------------------------------------------------------------
  [[nodiscard]] Result<ExprId> ParseExpression();
  [[nodiscard]] Result<ExprId> ParseCommaOperators(ExprId _first);
  [[nodiscard]] Result<ExprId> ParseAssignment();
  [[nodiscard]] Result<ExprId> ParseAssignmentOperator(ExprId _left);
  [[nodiscard]] Result<ExprId> ParseConditional();
  [[nodiscard]] Result<ExprId> ParseConditionalOperator(ExprId _condition);
  [[nodiscard]] Result<ExprId> ParseBinary(int _minimumPrecedence);
  [[nodiscard]] Result<ExprId> ParseBinaryOperator(ExprId _left);
  [[nodiscard]] Result<ExprId> ParseCast();
  [[nodiscard]] Result<ExprId> ParseCastOperator();
  [[nodiscard]] Result<ExprId> ParseUnary();
  [[nodiscard]] Result<ExprId> BuildUnaryOperator(Punctuator _punctuator, ExprId _operand, const Place& _place);
  [[nodiscard]] Result<ExprId> ParsePostfix();
  [[nodiscard]] Result<ExprId> ParsePostfixOperator(ExprId _operand);
  [[nodiscard]] Result<ExprId> ParseSubscript(ExprId _base, const Place& _place);
  [[nodiscard]] Result<ExprId> ParseCallArguments(ExprId _callee, const Place& _place);
  [[nodiscard]] Result<ExprId> ParsePrimary();
  [[nodiscard]] Result<ExprId> ParseLeaf(); // a primary expression that is not in parentheses
  [[nodiscard]] Result<ExprId> ParseIdentifier();
  [[nodiscard]] Result<ExprId> ParseStringLiteral();
  [[nodiscard]] Result<ExprId> ParseSizeof();
  [[nodiscard]] Result<ExprId> ParseAlignof();
  [[nodiscard]] Result<ExprId> ParseImport();
  [[nodiscard]] Result<ExprId> ParseAttempt(PCode::CallAttempt _attempt);
  [[nodiscard]] Result<ExprId> ParseGeneric();
  [[nodiscard]] Result<TextEncoding> StringEncodingAhead() const;
  [[nodiscard]] Result<ConstantValue> ParseConstantExpression();
  [[nodiscard]] Result<ExprId> ParseCondition();

  [[nodiscard]] Result<ExprId> Value(ExprId _raw);
  [[nodiscard]] Result<ExprId> ConvertAssign(ExprId _value, TypeId _target, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildCast(TypeId _type, ExprId _raw, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildBinary(Punctuator _operator, ExprId _left, ExprId _right, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildComparison(Operator _operator, ExprId _left, ExprId _right, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildAssignment(Punctuator _operator, ExprId _left, ExprId _right, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildIncrement(ExprKind _kind, ExprId _operand, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildAddressOf(ExprId _operand, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildDereference(ExprId _operand, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildMember(ExprId _base, bool _isArrow, const Token& _name, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildCall(ExprId _callee, const std::vector<ExprId>& _arguments, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildConditional(ExprId _condition, ExprId _second, ExprId _third, const Place& _place);
  [[nodiscard]] Result<ExprId> BuildPointerAdd(ExprId _pointer, ExprId _index, bool _negate, const Place& _place);
  [[nodiscard]] Result<void> CheckModifiable(ExprId _lvalue, const Place& _place) const noexcept;
  [[nodiscard]] Result<void> CheckPointeeComplete(TypeId _pointer, const Place& _place) const noexcept;
  [[nodiscard]] ExprId MakeInteger(std::uint64_t _value, TypeId _type, const Place& _place);
  [[nodiscard]] ExprId MakeFloating(std::uint64_t _bits, TypeId _type, const Place& _place);
  [[nodiscard]] ExprId MakeUnary(ExprKind _kind, TypeId _type, ExprId _first, const Place& _place);
  [[nodiscard]] ExprId ConvertTo(ExprId _value, TypeId _type);
  [[nodiscard]] bool IsNullPointerConstant(ExprId _value) const noexcept;
  [[nodiscard]] bool IsPointerAssignable(TypeId _left, TypeId _right);
  [[nodiscard]] bool ArePointeesCompatible(TypeId _left, TypeId _right);
  [[nodiscard]] bool IsNodiscardCall(ExprId _expr) const noexcept;
  /// A call, by its name, of an operation that is a write on a splittable interface.
  [[nodiscard]] bool IsSplittableWrite(ExprId _expr) const noexcept;

  // ---- ParserInitializers.cpp ------------------------------------------------------------------------------------
  /// `_parsed`: the initializer's expression, already parsed after the `=` at `_equalsPlace` (an inferred type's).
  [[nodiscard]] Result<void> ParseInitializer(DeclId _decl, bool _isCompoundLiteral = false, ExprId _parsed = NO_NODE,
                                              Place _equalsPlace = {});
  [[nodiscard]] Result<ExprId> ParseCompoundLiteral(TypeId _type, const Place& _open);
  [[nodiscard]] Result<ExprId> ParseVaArg();
  [[nodiscard]] Result<void> AddBitField(const Specifiers& _specifiers, TypeId _type, std::string_view _name, const Place& _place,
                                         std::vector<Member>& _members);
  [[nodiscard]] TypeId BitFieldPromoted(ExprId _lvalue) const noexcept;
  [[nodiscard]] bool IsBitField(ExprId _expr) const noexcept;
  [[nodiscard]] std::uint64_t NextSubobject(TypeId _aggregate, std::uint64_t _index) const noexcept;
  void NoteBitField(TypeId _aggregate, std::uint64_t _index, InitState& _state) const noexcept;
  [[nodiscard]] Result<void> InitItem(TypeId _type, std::uint64_t _offset, InitState& _state);
  [[nodiscard]] Result<void> InitBraced(TypeId _type, std::uint64_t _offset, InitState& _state, std::uint64_t& _consumed);
  [[nodiscard]] Result<void> ParseDesignation(std::vector<InitLevel>& _levels);
  [[nodiscard]] bool IsExhausted(const InitLevel& _level) const noexcept;
  void Advance(InitLevel& _level) const noexcept;
  [[nodiscard]] bool FindMemberIndexPath(TypeId _record, std::string_view _name, std::vector<std::uint64_t>& _path) const;
  [[nodiscard]] Result<void> InitElided(TypeId _type, std::uint64_t _offset, InitState& _state, ExprId _pending);
  [[nodiscard]] Result<void> InitFromPending(TypeId _type, std::uint64_t _offset, InitState& _state, ExprId _pending);
  [[nodiscard]] Result<void> InitScalar(TypeId _type, std::uint64_t _offset, InitState& _state, ExprId _raw);
  [[nodiscard]] Result<void> InitStringTokens(TypeId _type, std::uint64_t _offset, InitState& _state, std::uint64_t& _count);
  [[nodiscard]] Result<void> InitStringLiteral(TypeId _type, std::uint64_t _offset, InitState& _state, std::uint32_t _stringIndex,
                                               const Place& _place, std::uint64_t& _count);
  [[nodiscard]] Result<void> CheckStaticPiece(ExprId _value, TypeId _type, const Place& _place) const noexcept;
  [[nodiscard]] bool IsAddressConstant(ExprId _value) const noexcept;
  [[nodiscard]] bool IsStaticLvalue(ExprId _lvalue) const noexcept;
  [[nodiscard]] bool IsStringArray(TypeId _type, TypeKind _unit) const noexcept;
  [[nodiscard]] bool StringInitializes(TypeId _type) const;
  [[nodiscard]] bool IsAggregate(TypeId _type) const noexcept;
  [[nodiscard]] std::uint64_t SubobjectCount(TypeId _type) const noexcept;
  [[nodiscard]] TypeId SubobjectType(TypeId _type, std::uint64_t _index) const noexcept;
  [[nodiscard]] std::uint64_t SubobjectOffset(TypeId _type, std::uint64_t _index) const noexcept;
  [[nodiscard]] Result<std::uint32_t> ReadStrings(Place& _place);

  // ---- ParserStatements.cpp --------------------------------------------------------------------------------------
  [[nodiscard]] Result<StmtId> ParseStatement();
  [[nodiscard]] StatementStart StartOfStatement() const noexcept;
  [[nodiscard]] Result<StmtId> ParseAttributedStatement();
  [[nodiscard]] Result<StmtId> ParseCompound(bool _newScope);
  [[nodiscard]] Result<void> ParseBlockItem(std::vector<StmtId>& _children);
  [[nodiscard]] Result<bool> ParseDeclarationItem(std::vector<StmtId>& _children);
  [[nodiscard]] Result<StmtId> ParseLabeled();
  [[nodiscard]] Result<StmtId> ParseLabelBody();
  [[nodiscard]] Result<StmtId> ParseExpressionStatement();
  [[nodiscard]] Result<StmtId> ParseIf();
  [[nodiscard]] Result<StmtId> ParseWhile();
  [[nodiscard]] Result<StmtId> ParseDoWhile();
  [[nodiscard]] Result<StmtId> ParseFor();
  [[nodiscard]] Result<StmtId> ParseSwitch();
  [[nodiscard]] Result<StmtId> ParseCase();
  [[nodiscard]] Result<StmtId> ParseDefault();
  [[nodiscard]] Result<StmtId> ParseReturn();
  [[nodiscard]] Result<StmtId> ParseGoto();
  [[nodiscard]] Result<StmtId> ParseJump(StmtKind _kind);
  [[nodiscard]] StmtId SingleStatement(const std::vector<StmtId>& _statements, const Place& _place);
  [[nodiscard]] std::uint32_t LabelNumber(std::string_view _name, const Place& _place);

  struct ExprInfo
  {
    std::uint32_t height = 1;
    bool isDesignator = false;
    bool isCast = false; // a Convert the source wrote, and not one C made
  };

  const std::vector<Token>& m_tokens;
  std::uint32_t m_file;
  Program& m_program;
  ErrorList& m_errors;
  WarningList& m_warnings;
  std::size_t m_recoveryCount = 0; // how many times the parser has gone on after an error, reported or not
  std::uint32_t m_unit = 0;
  std::size_t m_position = 0;
  std::uint32_t m_depth = 0;

  // Variable length arrays (ADR-023). Each count is saved in a hidden local when the declaration, or the type name, that
  // holds it is reached, and what does that waits here until the statement or the expression that holds it is built.
  std::vector<ExprId> m_pendingSizes;
  std::uint32_t m_prototypeDepth = 0;            // above 0 while a function declarator's parameters are read
  bool m_sawUnsizedArray = false;                // a `[*]` was read in the parameter being read
  std::vector<std::uint32_t> m_variablyModified; // the identifiers of variably modified type in scope, by when they were declared
  std::uint32_t m_variablyModifiedCount = 0;

  std::vector<Scope> m_scopes;
  std::string_view m_inferredName; // the name whose type its initializer, being read, infers: it may not appear there
  std::map<std::string_view, DeclId> m_blockExterns;
  std::vector<DeclId> m_tentative;
  std::set<DeclId> m_registerDecls;
  std::set<std::uint32_t> m_constRecords; // records with a const member at any depth, by their index

  std::size_t m_expressionBase = 0;
  std::vector<ExprInfo> m_expressionInfo;
  mutable bool m_isTooDeep = false;
  mutable Place m_tooDeepPlace;
  std::vector<std::uint32_t> m_typeDepth;

  FunctionContext m_function;
};

} // namespace Neuron::NccCore
