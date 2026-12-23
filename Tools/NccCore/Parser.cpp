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
  {"alignas",  "alignof",    "auto",      "bool",           "break",         "case",          "char",         "const",      "constexpr",
   "continue", "default",    "do",        "double",         "else",          "enum",          "extern",       "false",      "float",
   "for",      "goto",       "if",        "inline",         "int",           "long",          "nullptr",      "register",   "restrict",
   "return",   "short",      "signed",    "sizeof",         "static",        "static_assert", "struct",       "switch",     "thread_local",
   "true",     "typedef",    "typeof",    "typeof_unqual",  "union",         "unsigned",      "void",         "volatile",   "while",
   "_Alignas", "_Alignof",   "_Atomic",   "_BitInt",        "_Bool",         "_Complex",      "_Decimal128",  "_Decimal32", "_Decimal64",
   "_Generic", "_Imaginary", "_Noreturn", "_Static_assert", "_Thread_local", "__nc_import",   "__nc_look_up", "__nc_retry"});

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

void Parse(const TokenList& _tokens, std::uint32_t _file, Program& _program, ErrorList& _errors, WarningList& _warnings) noexcept
{
  ParserState state(_tokens, _file, _program, _errors, _warnings);
  state.Run();
}

ParserState::ParserState(const TokenList& _tokens, std::uint32_t _file, Program& _program, ErrorList& _errors,
                         WarningList& _warnings) noexcept
  : m_tokens(_tokens.tokens),
    m_file(_file),
    m_program(_program),
    m_errors(_errors),
    m_warnings(_warnings)
{
  m_unit = static_cast<std::uint32_t>(m_program.units.size());
  TranslationUnit unit;
  unit.file = _file;
  m_program.units.push_back(std::move(unit));
  m_expressionBase = m_program.expressions.size();
  m_scopes.emplace_back();
}

void ParserState::Run() noexcept
{
  // A run of statements at file scope, which is what follows a `}` that closed a function early, is one error.
  bool afterStatement = false;
  while (Peek().kind != TokenKind::End)
  {
    const RecoveryMark mark = Mark(true);
    const Result<void> result = ParseExternalDeclaration();
    if (result)
    {
      afterStatement = false;
      continue;
    }
    CompileError error = result.error();
    const Place& first = TokenAt(mark.position).place;
    const bool isStatement = error.fault == CompileFault::BadDeclarationSpecifiers && error.place.file == first.file &&
                             error.place.line == first.line && error.place.column == first.column;
    if (isStatement && afterStatement)
    {
      error.fault = CompileFault::FollowsAnError;
    }
    afterStatement = isStatement;
    if (!Recover(error, mark, RecoveryLevel::External))
    {
      return;
    }
  }
  // What the end of a unit checks is about declarations an error may have left half made: only a unit with none.
  if (m_recoveryCount == 0)
  {
    if (const Result<void> finished = FinishUnit(); !finished)
    {
      m_errors.Add(finished.error());
    }
  }
}

// ---- going on after an error (ADR-028) -------------------------------------------------------------------------------

const Token& ParserState::TokenAt(std::size_t _index) const noexcept
{
  if (m_tokens.empty())
  {
    return EndToken();
  }
  return _index < m_tokens.size() ? m_tokens[_index] : m_tokens.back();
}

RecoveryMark ParserState::Mark(bool _startsDeclaration) const noexcept
{
  RecoveryMark mark;
  mark.position = m_position;
  mark.scopeCount = m_scopes.size();
  mark.variablyModifiedCount = m_variablyModified.size();
  mark.pendingSizeCount = m_pendingSizes.size();
  mark.switchCount = m_function.switches.size();
  mark.breakTargetCount = m_function.breakTargets.size();
  mark.continueTargetCount = m_function.continueTargets.size();
  mark.prototypeDepth = m_prototypeDepth;
  mark.sawUnsizedArray = m_sawUnsizedArray;
  mark.inferredName = m_inferredName;
  mark.startsDeclaration = _startsDeclaration;
  return mark;
}

bool ParserState::Recover(const CompileError& _error, const RecoveryMark& _mark, RecoveryLevel _level)
{
  ++m_recoveryCount;
  if (!m_errors.Add(_error))
  {
    return false;
  }
  // What the failed item pushed and did not pop. A scope it opened goes with what was declared in it.
  m_scopes.resize(_mark.scopeCount);
  m_variablyModified.resize(_mark.variablyModifiedCount);
  m_pendingSizes.resize(_mark.pendingSizeCount);
  if (_level == RecoveryLevel::External)
  {
    m_function = FunctionContext{};
  }
  else
  {
    m_function.switches.resize(_mark.switchCount);
    m_function.breakTargets.resize(_mark.breakTargetCount);
    m_function.continueTargets.resize(_mark.continueTargetCount);
  }
  m_prototypeDepth = _mark.prototypeDepth;
  m_sawUnsizedArray = _mark.sawUnsizedArray;
  m_inferredName = _mark.inferredName;
  m_isTooDeep = false;
  m_tooDeepPlace = Place{};
  SkipFailed(_mark.position, _level);
  Poison(_error, _mark);
  return true;
}

bool ParserState::OpensBody(std::size_t _brace, std::size_t _start) const noexcept
{
  // A `{` that begins a body: of a function, after its parameters or its attributes; of `if`, `while`, `for` or
  // `switch`, after the `)`; of `else`; or a block that is the whole item. A `{` after `=`, a tag or `do` does not end
  // what it is in: an initializer, a struct, an enumeration or a `do` statement, which go on after its `}`.
  if (_brace == _start)
  {
    return true;
  }
  const Token& before = TokenAt(_brace - 1);
  if (before.kind == TokenKind::Punctuator)
  {
    return before.punctuator == Punctuator::RightParenthesis || before.punctuator == Punctuator::RightBracket;
  }
  return before.kind == TokenKind::Identifier && before.text == "else";
}

void ParserState::SkipFailed(std::size_t _start, RecoveryLevel _level) noexcept
{
  // An item that took tokens is read again from where it began, so that its brackets are counted from a place where
  // none was open, and it ends at the first of these at or after the last token the parser took: a `;` outside every
  // brace; the `}` that closes a body (and a `;` straight after it); or, for a block item or a member, before the `}`
  // of the block it stands in. A `)` or a `]` with nothing to close is passed over, and so is an `else` after a body.
  const std::size_t taken = m_position;
  const Token& first = TokenAt(_start);
  if (taken == _start && first.kind != TokenKind::End && !(first.kind == TokenKind::Identifier && !IsKeyword(first.text)))
  {
    // It failed at its first token and took none, and that is no name, which could begin a statement: a keyword or a
    // punctuator that does not belong, which alone is skipped.
    m_position = _start + 1;
    return;
  }
  struct Open
  {
    Punctuator punctuator = Punctuator::None;
    std::size_t index = 0;
    bool isBody = false; // a `{` that begins a body
  };
  std::vector<Open> open; // each bracket still open
  const auto isPunct = [&](std::size_t _index, Punctuator _punctuator)
  {
    const Token& token = TokenAt(_index);
    return token.kind == TokenKind::Punctuator && token.punctuator == _punctuator;
  };
  const auto isWord = [&](std::size_t _index, std::string_view _word)
  {
    const Token& token = TokenAt(_index);
    return token.kind == TokenKind::Identifier && token.text == _word;
  };
  for (std::size_t index = _start;; ++index)
  {
    const Token& token = TokenAt(index);
    if (token.kind == TokenKind::End)
    {
      m_position = std::min(index, m_tokens.empty() ? std::size_t{0} : m_tokens.size() - 1);
      return;
    }
    const bool mayEnd = index + 1 >= taken;
    if (token.kind != TokenKind::Punctuator)
    {
      continue;
    }
    const bool hasBrace = std::ranges::any_of(open, [](const Open& _entry) { return _entry.punctuator == Punctuator::LeftBrace; });
    switch (token.punctuator)
    {
    case Punctuator::LeftParenthesis:
    case Punctuator::LeftBracket:
      open.push_back(Open{token.punctuator, index, false});
      break;
    case Punctuator::LeftBrace:
    {
      // A `[` still open is one a `]` is missing from: `{` does not stand in one. Inside parentheses a `{` begins
      // something only after a `)`, as a compound literal's does; any other is a stray one, and passed over.
      std::size_t from = index;
      while (!open.empty() && open.back().punctuator == Punctuator::LeftBracket)
      {
        from = open.back().index;
        open.pop_back();
      }
      if (!open.empty() && open.back().punctuator == Punctuator::LeftParenthesis &&
          !(index > _start && isPunct(index - 1, Punctuator::RightParenthesis)))
      {
        break;
      }
      open.push_back(Open{Punctuator::LeftBrace, index, OpensBody(from, _start)});
      break;
    }
    case Punctuator::RightParenthesis:
    case Punctuator::RightBracket:
    {
      const Punctuator opener = token.punctuator == Punctuator::RightParenthesis ? Punctuator::LeftParenthesis : Punctuator::LeftBracket;
      if (!open.empty() && open.back().punctuator == opener)
      {
        open.pop_back();
      }
      break;
    }
    case Punctuator::RightBrace:
    {
      const auto brace =
        std::ranges::find_if(open.rbegin(), open.rend(), [](const Open& _entry) { return _entry.punctuator == Punctuator::LeftBrace; });
      if (brace == open.rend())
      {
        // A `}` that closes nothing the item opened. One on the line of the token before it, and inside parentheses or
        // with more of the statement after it on that line, is a stray one, which is passed over. Any other is the
        // block's own, or at file scope a stray one.
        const Token& before = TokenAt(index - 1);
        const Token& after = TokenAt(index + 1);
        const bool goesOn = after.kind != TokenKind::End && after.place.line == token.place.line && !isWord(index + 1, "else") &&
                            !isWord(index + 1, "while") && !isPunct(index + 1, Punctuator::Semicolon) &&
                            !isPunct(index + 1, Punctuator::RightBrace);
        if (index > _start && before.place.line == token.place.line && (!open.empty() || goesOn))
        {
          break;
        }
        if (_level == RecoveryLevel::Block)
        {
          m_position = index;
          return;
        }
        if (mayEnd)
        {
          m_position = index + 1;
          return;
        }
        break;
      }
      const bool isBody = brace->isBody;
      open.erase(std::prev(brace.base()), open.end());
      if (open.empty() && mayEnd && isBody)
      {
        if (isWord(index + 1, "else"))
        {
          break;
        }
        m_position = isPunct(index + 1, Punctuator::Semicolon) ? index + 2 : index + 1;
        return;
      }
      break;
    }
    case Punctuator::Semicolon:
    {
      // A `;` ends the item outside every brace the item opened, unless it stands in the parentheses of a `for`: a `(`
      // or a `[` still open there is one a `)` or a `]` is missing from.
      const bool inFor = std::ranges::any_of(
        open, [&](const Open& _entry)
        { return _entry.punctuator == Punctuator::LeftParenthesis && _entry.index > _start && isWord(_entry.index - 1, "for"); });
      if (!hasBrace && !inFor && mayEnd)
      {
        m_position = index + 1;
        return;
      }
      break;
    }
    default:
      break;
    }
  }
}

void ParserState::Poison(const CompileError& _error, const RecoveryMark& _mark)
{
  // The names a failed declaration would have declared, so that using them later is not an error again. A declaration
  // is what began as one, or an item whose first word is an undeclared name followed by a name or a `*`, which is a
  // declaration whose type is unknown. Its names are the words outside every bracket and outside every initializer
  // that a declarator could end at: before `=`, `;`, `,`, `[`, `(`, or the end of the item.
  const Token& first = TokenAt(_mark.position);
  const bool isFirstUndeclared =
    (_error.fault == CompileFault::UndeclaredName || _error.fault == CompileFault::FollowsAnError) && first.kind == TokenKind::Identifier &&
    _error.place.file == first.place.file && _error.place.line == first.place.line && _error.place.column == first.place.column &&
    (TokenAt(_mark.position + 1).kind == TokenKind::Identifier ||
     (TokenAt(_mark.position + 1).kind == TokenKind::Punctuator && TokenAt(_mark.position + 1).punctuator == Punctuator::Star));
  if (!_mark.startsDeclaration && !isFirstUndeclared)
  {
    return;
  }
  std::size_t depth = 0;
  bool inInitializer = false;
  for (std::size_t index = isFirstUndeclared ? _mark.position + 1 : _mark.position; index < m_position; ++index)
  {
    const Token& token = TokenAt(index);
    if (token.kind == TokenKind::Punctuator)
    {
      switch (token.punctuator)
      {
      case Punctuator::LeftParenthesis:
      case Punctuator::LeftBracket:
      case Punctuator::LeftBrace:
        ++depth;
        break;
      case Punctuator::RightParenthesis:
      case Punctuator::RightBracket:
      case Punctuator::RightBrace:
        if (depth != 0)
        {
          --depth;
        }
        break;
      case Punctuator::Equal:
        inInitializer = inInitializer || depth == 0;
        break;
      case Punctuator::Comma:
        inInitializer = inInitializer && depth != 0;
        break;
      default:
        break;
      }
      continue;
    }
    if (depth != 0 || inInitializer || token.kind != TokenKind::Identifier || IsKeyword(token.text) || IsTypedefName(token.text) ||
        LookupName(token.text) != NO_NODE)
    {
      continue;
    }
    const Token& next = TokenAt(index + 1);
    const bool endsDeclarator =
      index + 1 >= m_position ||
      (next.kind == TokenKind::Punctuator &&
       (next.punctuator == Punctuator::Equal || next.punctuator == Punctuator::Semicolon || next.punctuator == Punctuator::Comma ||
        next.punctuator == Punctuator::LeftBracket || next.punctuator == Punctuator::LeftParenthesis));
    if (endsDeclarator)
    {
      CurrentScope().poisoned.insert(token.text);
    }
  }
}

bool ParserState::IsPoisoned(std::string_view _name) const noexcept
{
  return std::ranges::any_of(m_scopes, [&](const Scope& _scope) { return _scope.poisoned.contains(_name); });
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
