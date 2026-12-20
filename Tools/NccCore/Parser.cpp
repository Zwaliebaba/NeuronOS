// Tools/NccCore/Parser.cpp
//
// The parser's driver, its tokens and scopes, and the nodes it makes. The grammar is in the files beside it.
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>
#include <array>

namespace Neuron::NccCore
{

namespace
{

constexpr std::array KEYWORDS = std::to_array<std::string_view>(
  {"alignas",  "alignof",    "auto",      "bool",           "break",         "case",          "char",        "const",      "constexpr",
   "continue", "default",    "do",        "double",         "else",          "enum",          "extern",      "false",      "float",
   "for",      "goto",       "if",        "inline",         "int",           "long",          "nullptr",     "register",   "restrict",
   "return",   "short",      "signed",    "sizeof",         "static",        "static_assert", "struct",      "switch",     "thread_local",
   "true",     "typedef",    "typeof",    "typeof_unqual",  "union",         "unsigned",      "void",        "volatile",   "while",
   "_Alignas", "_Alignof",   "_Atomic",   "_BitInt",        "_Bool",         "_Complex",      "_Decimal128", "_Decimal32", "_Decimal64",
   "_Generic", "_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local", "__nc_import"});

constexpr std::array TYPE_START_WORDS = std::to_array<std::string_view>(
  {"alignas", "bool",    "char",   "const",    "double",        "enum",       "float",      "int",       "long",     "restrict",
   "short",   "signed",  "struct", "typeof",   "typeof_unqual", "union",      "unsigned",   "void",      "volatile", "_Alignas",
   "_Atomic", "_BitInt", "_Bool",  "_Complex", "_Decimal128",   "_Decimal32", "_Decimal64", "_Imaginary"});

constexpr std::array STORAGE_WORDS = std::to_array<std::string_view>(
  {"auto", "constexpr", "extern", "inline", "register", "static", "thread_local", "typedef", "_Noreturn", "_Thread_local"});

bool IsKeyword(std::string_view _text) noexcept
{
  return std::ranges::find(KEYWORDS, _text) != KEYWORDS.end();
}

const Token& EndToken() noexcept
{
  static const Token END_TOKEN{};
  return END_TOKEN;
}

} // namespace

std::expected<void, CompileError> Parse(const TokenList& _tokens, std::uint32_t _file, Program& _program) noexcept
{
  ParserState state(_tokens, _file, _program);
  return state.Run();
}

ParserState::ParserState(const TokenList& _tokens, std::uint32_t _file, Program& _program) noexcept
  : m_tokens(_tokens.tokens),
    m_file(_file),
    m_program(_program)
{
  m_unit = static_cast<std::uint32_t>(m_program.units.size());
  TranslationUnit unit;
  unit.file = _file;
  m_program.units.push_back(std::move(unit));
  m_expressionBase = m_program.expressions.size();
  m_scopes.emplace_back();
}

Result<void> ParserState::Run() noexcept
{
  while (Peek().kind != TokenKind::End)
  {
    const Result<void> result = ParseExternalDeclaration();
    if (!result)
    {
      return result;
    }
  }
  return FinishUnit();
}

Result<void> ParserState::FinishUnit()
{
  for (const DeclId id : m_tentative)
  {
    Decl& decl = D(id);
    if (decl.initializer != NO_NODE)
    {
      continue;
    }
    const Type type = T().Get(decl.type);
    if (type.kind == TypeKind::Array && type.count == ARRAY_COUNT_UNKNOWN && T().IsComplete(type.target))
    {
      decl.type = T().ArrayOf(type.target, 1);
    }
    else if (!T().IsComplete(decl.type))
    {
      return Fault(CompileFault::IncompleteType, decl.place);
    }
  }
  return {};
}

// ---- tokens ----------------------------------------------------------------------------------------------------------

const Token& ParserState::Peek(std::size_t _ahead) const noexcept
{
  if (m_tokens.empty())
  {
    return EndToken();
  }
  const std::size_t index = m_position + _ahead;
  return index < m_tokens.size() ? m_tokens[index] : m_tokens.back();
}

const Token& ParserState::Take() noexcept
{
  const Token& token = Peek();
  if (token.kind != TokenKind::End && m_position < m_tokens.size())
  {
    ++m_position;
  }
  return token;
}

bool ParserState::IsPunct(Punctuator _punctuator, std::size_t _ahead) const noexcept
{
  const Token& token = Peek(_ahead);
  return token.kind == TokenKind::Punctuator && token.punctuator == _punctuator;
}

bool ParserState::IsWord(std::string_view _text, std::size_t _ahead) const noexcept
{
  const Token& token = Peek(_ahead);
  return token.kind == TokenKind::Identifier && token.text == _text;
}

bool ParserState::IsName(std::size_t _ahead) const noexcept
{
  const Token& token = Peek(_ahead);
  return token.kind == TokenKind::Identifier && !IsKeyword(token.text);
}

bool ParserState::IsAttributeStart(std::size_t _ahead) const noexcept
{
  return IsPunct(Punctuator::LeftBracket, _ahead) && IsPunct(Punctuator::LeftBracket, _ahead + 1);
}

bool ParserState::StartsTypeName(std::size_t _ahead) const noexcept
{
  const Token& token = Peek(_ahead);
  if (token.kind != TokenKind::Identifier)
  {
    return false;
  }
  if (std::ranges::find(TYPE_START_WORDS, token.text) != TYPE_START_WORDS.end())
  {
    return true;
  }
  return !IsKeyword(token.text) && IsTypedefName(token.text);
}

bool ParserState::StartsDeclaration() const noexcept
{
  const Token& token = Peek();
  if (token.kind != TokenKind::Identifier)
  {
    return false;
  }
  if (StartsTypeName())
  {
    return true;
  }
  return std::ranges::find(STORAGE_WORDS, token.text) != STORAGE_WORDS.end() || token.text == "static_assert" ||
         token.text == "_Static_assert";
}

Result<Place> ParserState::Expect(Punctuator _punctuator) noexcept
{
  if (!IsPunct(_punctuator))
  {
    return Fault(CompileFault::ExpectedToken, Peek().place);
  }
  return Take().place;
}

Failure ParserState::Fault(CompileFault _fault, const Place& _place) noexcept
{
  return Failure(CompileError{_fault, _place});
}

Failure ParserState::FaultHere(CompileFault _fault) const noexcept
{
  return Fault(_fault, Peek().place);
}

Result<void> ParserState::EnterNesting(const Place& _place) const noexcept
{
  if (m_depth >= NESTING_DEPTH_MAX)
  {
    return Fault(CompileFault::NestedTooDeeply, _place);
  }
  return {};
}

// ---- scopes ----------------------------------------------------------------------------------------------------------

void ParserState::PushScope()
{
  m_scopes.emplace_back();
  m_scopes.back().variablyModifiedMark = m_variablyModified.size();
}

void ParserState::PopScope() noexcept
{
  m_variablyModified.resize(m_scopes.back().variablyModifiedMark);
  m_scopes.pop_back();
}

Scope& ParserState::CurrentScope() noexcept
{
  return m_scopes.back();
}

bool ParserState::IsFileScope() const noexcept
{
  return m_scopes.size() == 1;
}

DeclId ParserState::LookupName(std::string_view _name) const noexcept
{
  for (auto scope = m_scopes.rbegin(); scope != m_scopes.rend(); ++scope)
  {
    const auto found = scope->names.find(_name);
    if (found != scope->names.end())
    {
      return found->second;
    }
  }
  return NO_NODE;
}

TypeId ParserState::LookupTag(std::string_view _tag) const noexcept
{
  for (auto scope = m_scopes.rbegin(); scope != m_scopes.rend(); ++scope)
  {
    const auto found = scope->tags.find(_tag);
    if (found != scope->tags.end())
    {
      return found->second;
    }
  }
  return NO_TYPE;
}

bool ParserState::IsTypedefName(std::string_view _name) const noexcept
{
  const DeclId id = LookupName(_name);
  return id != NO_NODE && D(id).kind == DeclKind::Typedef;
}

// ---- nodes -----------------------------------------------------------------------------------------------------------

DeclId ParserState::NewDecl(DeclKind _kind, std::string_view _name, TypeId _type, const Place& _place)
{
  Decl decl;
  decl.kind = _kind;
  decl.name = _name;
  decl.type = _type;
  decl.place = _place;
  decl.unit = m_unit;
  const DeclId id = static_cast<DeclId>(m_program.declarations.size());
  m_program.declarations.push_back(std::move(decl));
  return id;
}

void ParserState::ListInUnit(DeclId _id)
{
  m_program.units[m_unit].declarations.push_back(_id);
}

ExprId ParserState::NewExpr(const Expr& _expr)
{
  std::uint32_t height = 0;
  auto consider = [&](ExprId _child)
  {
    if (_child != NO_NODE && _child >= m_expressionBase)
    {
      const std::size_t index = _child - m_expressionBase;
      if (index < m_expressionInfo.size())
      {
        height = std::max(height, m_expressionInfo[index].height);
      }
    }
  };
  consider(_expr.first);
  consider(_expr.second);
  consider(_expr.third);
  if (_expr.kind == ExprKind::Call)
  {
    for (std::uint32_t index = 0; index < _expr.argumentCount; ++index)
    {
      consider(m_program.arguments[_expr.argumentFirst + index]);
    }
  }
  ++height;
  const ExprId id = static_cast<ExprId>(m_program.expressions.size());
  m_program.expressions.push_back(_expr);
  ExprInfo info;
  info.height = height;
  m_expressionInfo.push_back(info);
  if (height > NESTING_DEPTH_MAX && !m_isTooDeep)
  {
    m_isTooDeep = true;
    m_tooDeepPlace = _expr.place;
  }
  return id;
}

StmtId ParserState::NewStmt(StmtKind _kind, const Place& _place)
{
  Stmt stmt;
  stmt.kind = _kind;
  stmt.place = _place;
  const StmtId id = static_cast<StmtId>(m_program.statements.size());
  m_program.statements.push_back(stmt);
  return id;
}

bool ParserState::IsCast(ExprId _id) const noexcept
{
  return _id >= m_expressionBase && _id - m_expressionBase < m_expressionInfo.size() && m_expressionInfo[_id - m_expressionBase].isCast;
}

bool ParserState::IsDesignator(ExprId _id) const noexcept
{
  const std::size_t index = _id - m_expressionBase;
  return _id >= m_expressionBase && index < m_expressionInfo.size() && m_expressionInfo[index].isDesignator;
}

void ParserState::SetDesignator(ExprId _id, bool _value) noexcept
{
  const std::size_t index = _id - m_expressionBase;
  if (_id >= m_expressionBase && index < m_expressionInfo.size())
  {
    m_expressionInfo[index].isDesignator = _value;
  }
}

Result<void> ParserState::CheckHeight(const Place& _place) const noexcept
{
  if (m_isTooDeep)
  {
    return Fault(CompileFault::NestedTooDeeply, m_tooDeepPlace.file == NO_FILE ? _place : m_tooDeepPlace);
  }
  return {};
}

Result<void> ParserState::CheckTypeDepth(TypeId _type, const Place& _place)
{
  const TypeTable& types = T();
  while (m_typeDepth.size() < types.Count())
  {
    const TypeId id = static_cast<TypeId>(m_typeDepth.size());
    const Type& type = types.Get(id);
    std::uint32_t depth = 0;
    if (type.qualifiers != 0 && type.unqualified != id)
    {
      depth = m_typeDepth[type.unqualified];
    }
    else if (type.kind == TypeKind::Pointer || type.kind == TypeKind::Array)
    {
      depth = m_typeDepth[type.target] + 1;
    }
    else if (type.kind == TypeKind::Function)
    {
      depth = m_typeDepth[type.target];
      for (const TypeId parameter : types.SignatureOf(id).parameters)
      {
        depth = std::max(depth, m_typeDepth[parameter]);
      }
      ++depth;
    }
    m_typeDepth.push_back(depth);
  }
  if (m_typeDepth[_type] > NESTING_DEPTH_MAX)
  {
    return Fault(CompileFault::NestedTooDeeply, _place);
  }
  return {};
}

Result<void> ParserState::CheckObjectSize(TypeId _type, const Place& _place) const noexcept
{
  if (T().SizeOf(_type) > OBJECT_SIZE_MAX_BYTES)
  {
    return Fault(CompileFault::OutOfRange, _place);
  }
  return {};
}

std::uint8_t ParserState::EffectiveQualifiers(TypeId _type) const noexcept
{
  while (T().Get(_type).kind == TypeKind::Array)
  {
    _type = T().Get(_type).target;
  }
  return T().Get(_type).qualifiers;
}

TypeId ParserState::StripQualifiers(TypeId _type)
{
  const Type type = T().Get(_type);
  if (type.kind == TypeKind::Array)
  {
    return T().ArrayWithElement(_type, StripQualifiers(type.target));
  }
  return type.unqualified;
}

bool ParserState::HasConstMember(TypeId _type) const noexcept
{
  while (T().Get(_type).kind == TypeKind::Array)
  {
    _type = T().Get(_type).target;
  }
  return T().IsRecord(_type) && m_constRecords.contains(T().Get(_type).index);
}

} // namespace Neuron::NccCore
