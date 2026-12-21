// Tools/NccCore/ParserStatements.cpp
//
// Statements (C23 6.8).
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>

namespace Neuron::NccCore
{

StmtId ParserState::SingleStatement(const std::vector<StmtId>& _statements, const Place& _place)
{
  if (_statements.empty())
  {
    return NewStmt(StmtKind::Null, _place);
  }
  if (_statements.size() == 1)
  {
    return _statements[0];
  }
  const StmtId id = NewStmt(StmtKind::Compound, _place);
  S(id).childFirst = static_cast<std::uint32_t>(m_program.children.size());
  S(id).childCount = static_cast<std::uint32_t>(_statements.size());
  m_program.children.insert(m_program.children.end(), _statements.begin(), _statements.end());
  return id;
}

std::uint32_t ParserState::LabelNumber(std::string_view _name, const Place& _place)
{
  const auto found = m_function.labels.find(_name);
  if (found != m_function.labels.end())
  {
    return found->second.number;
  }
  LabelInfo info;
  info.number = static_cast<std::uint32_t>(m_function.labels.size());
  info.firstUse = _place;
  m_function.labels.emplace(_name, info);
  return info.number;
}

Result<StmtId> ParserState::ParseCompound(bool _newScope)
{
  const Result<Place> open = Expect(Punctuator::LeftBrace);
  if (!open)
  {
    return Failure(open.error());
  }
  if (_newScope)
  {
    PushScope();
  }
  const StmtId id = NewStmt(StmtKind::Compound, *open);
  std::vector<StmtId> children;
  while (!IsPunct(Punctuator::RightBrace))
  {
    if (Peek().kind == TokenKind::End)
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    const RecoveryMark mark = Mark(StartsDeclaration());
    if (const Result<void> item = ParseBlockItem(children); !item && !Recover(item.error(), mark, RecoveryLevel::Block))
    {
      return Failure(item.error());
    }
  }
  Take();
  if (_newScope)
  {
    WarnUnused(CurrentScope());
    PopScope();
  }
  S(id).childFirst = static_cast<std::uint32_t>(m_program.children.size());
  S(id).childCount = static_cast<std::uint32_t>(children.size());
  m_program.children.insert(m_program.children.end(), children.begin(), children.end());
  return id;
}

Result<void> ParserState::ParseBlockItem(std::vector<StmtId>& _children)
{
  // On the stack once for each level of nested blocks: a declaration, and attributes, are ParseDeclarationItem's.
  if (IsName() && IsPunct(Punctuator::Colon, 1))
  {
    const Result<StmtId> labeled = ParseLabeled();
    if (!labeled)
    {
      return Failure(labeled.error());
    }
    _children.push_back(*labeled);
    return {};
  }
  if (IsAttributeStart() || StartsDeclaration())
  {
    const Result<bool> declared = ParseDeclarationItem(_children);
    if (!declared)
    {
      return Failure(declared.error());
    }
    if (*declared)
    {
      return {};
    }
  }
  const Result<StmtId> statement = ParseStatement();
  if (!statement)
  {
    return Failure(statement.error());
  }
  _children.push_back(*statement);
  return {};
}

Result<bool> ParserState::ParseDeclarationItem(std::vector<StmtId>& _children)
{
  // True when the item is done: a declaration, or attributes alone. False when a statement follows the attributes.
  Attributes leading;
  if (IsAttributeStart())
  {
    const Place place = Peek().place;
    Result<Attributes> attributes = ParseAttributeSequence();
    if (!attributes)
    {
      return Failure(attributes.error());
    }
    if (!IsPunct(Punctuator::Semicolon) && StartsDeclaration())
    {
      leading = std::move(*attributes);
    }
    else
    {
      if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::Other); !checked)
      {
        return Failure(checked.error());
      }
      if (!IsPunct(Punctuator::Semicolon))
      {
        return false;
      }
      Take();
      const StmtId null = NewStmt(StmtKind::Null, place);
      S(null).isFallthrough = attributes->isFallthrough;
      _children.push_back(null);
      return true;
    }
  }
  if (const Result<void> declaration = ParseDeclaration(&_children, std::move(leading)); !declaration)
  {
    return Failure(declaration.error());
  }
  return true;
}

Result<StmtId> ParserState::ParseLabelBody()
{
  const Place place = Peek().place;
  if (IsPunct(Punctuator::RightBrace))
  {
    return NewStmt(StmtKind::Null, place);
  }
  if (StartsDeclaration() && !(IsName() && IsPunct(Punctuator::Colon, 1)))
  {
    std::vector<StmtId> statements;
    if (const Result<void> declaration = ParseDeclaration(&statements, Attributes{}); !declaration)
    {
      return Failure(declaration.error());
    }
    return SingleStatement(statements, place);
  }
  return ParseStatement();
}

Result<StmtId> ParserState::ParseLabeled()
{
  const Token name = Take();
  Take(); // `:`
  const std::uint32_t number = LabelNumber(name.text, name.place);
  LabelInfo& info = m_function.labels.find(name.text)->second;
  if (info.isDefined)
  {
    return Fault(CompileFault::Redefined, name.place);
  }
  info.isDefined = true;
  // A `goto` that came before may not jump into the scope of an identifier of variably modified type (C23 6.8.6.1).
  info.variablyModified = m_variablyModified;
  for (const auto& [jumpPlace, scope] : info.jumps)
  {
    if (IsVariablyModifiedJump(scope, m_variablyModified))
    {
      return Fault(CompileFault::BadJump, jumpPlace);
    }
  }
  info.jumps.clear();
  const StmtId id = NewStmt(StmtKind::Label, name.place);
  S(id).label = number;
  const Result<StmtId> body = ParseLabelBody();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  return id;
}

Result<StmtId> ParserState::ParseExpressionStatement()
{
  const Place place = Peek().place;
  const Result<ExprId> raw = ParseExpression();
  if (!raw)
  {
    return Failure(raw.error());
  }
  if (IsNodiscardCall(*raw))
  {
    return Fault(CompileFault::ResultDiscarded, place);
  }
  const Result<ExprId> value = Value(*raw);
  if (!value)
  {
    return Failure(value.error());
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return Failure(height.error());
  }
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  const StmtId id = NewStmt(StmtKind::Expression, place);
  S(id).expr = *value;
  return id;
}

Result<StmtId> ParserState::ParseIf()
{
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ExprId> condition = ParseCondition();
  if (!condition)
  {
    return Failure(condition.error());
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  const StmtId id = NewStmt(StmtKind::If, place);
  S(id).expr = *condition;
  const Result<StmtId> body = ParseStatement();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  if (IsWord("else"))
  {
    Take();
    const Result<StmtId> otherwise = ParseStatement();
    if (!otherwise)
    {
      return otherwise;
    }
    S(id).otherwise = *otherwise;
  }
  return id;
}

Result<StmtId> ParserState::ParseWhile()
{
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ExprId> condition = ParseCondition();
  if (!condition)
  {
    return Failure(condition.error());
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  const StmtId id = NewStmt(StmtKind::While, place);
  S(id).expr = *condition;
  m_function.breakTargets.push_back(id);
  m_function.continueTargets.push_back(id);
  const Result<StmtId> body = ParseStatement();
  m_function.breakTargets.pop_back();
  m_function.continueTargets.pop_back();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  return id;
}

Result<StmtId> ParserState::ParseDoWhile()
{
  const Place place = Take().place;
  const StmtId id = NewStmt(StmtKind::DoWhile, place);
  m_function.breakTargets.push_back(id);
  m_function.continueTargets.push_back(id);
  const Result<StmtId> body = ParseStatement();
  m_function.breakTargets.pop_back();
  m_function.continueTargets.pop_back();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  if (!IsWord("while"))
  {
    return FaultHere(CompileFault::ExpectedToken);
  }
  Take();
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ExprId> condition = ParseCondition();
  if (!condition)
  {
    return Failure(condition.error());
  }
  S(id).expr = *condition;
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  return id;
}

Result<StmtId> ParserState::ParseFor()
{
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  PushScope();
  const StmtId id = NewStmt(StmtKind::For, place);
  if (IsPunct(Punctuator::Semicolon))
  {
    Take();
  }
  else if (StartsDeclaration())
  {
    const Place initPlace = Peek().place;
    std::vector<StmtId> statements;
    if (const Result<void> declaration = ParseDeclaration(&statements, Attributes{}); !declaration)
    {
      return Failure(declaration.error());
    }
    S(id).init = SingleStatement(statements, initPlace);
  }
  else
  {
    const Result<StmtId> init = ParseExpressionStatement();
    if (!init)
    {
      return init;
    }
    S(id).init = *init;
  }
  if (!IsPunct(Punctuator::Semicolon))
  {
    const Result<ExprId> condition = ParseCondition();
    if (!condition)
    {
      return Failure(condition.error());
    }
    S(id).expr = *condition;
  }
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  if (!IsPunct(Punctuator::RightParenthesis))
  {
    const Place stepPlace = Peek().place;
    const Result<ExprId> raw = ParseExpression();
    if (!raw)
    {
      return Failure(raw.error());
    }
    if (IsNodiscardCall(*raw))
    {
      return Fault(CompileFault::ResultDiscarded, stepPlace);
    }
    const Result<ExprId> step = Value(*raw);
    if (!step)
    {
      return Failure(step.error());
    }
    if (const Result<void> height = CheckHeight(stepPlace); !height)
    {
      return Failure(height.error());
    }
    S(id).step = *step;
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  m_function.breakTargets.push_back(id);
  m_function.continueTargets.push_back(id);
  const Result<StmtId> body = ParseStatement();
  m_function.breakTargets.pop_back();
  m_function.continueTargets.pop_back();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  WarnUnused(CurrentScope());
  PopScope();
  return id;
}

Result<StmtId> ParserState::ParseSwitch()
{
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Place expressionPlace = Peek().place;
  const Result<ExprId> raw = ParseExpression();
  if (!raw)
  {
    return Failure(raw.error());
  }
  const Result<ExprId> value = Value(*raw);
  if (!value)
  {
    return Failure(value.error());
  }
  if (!T().IsInteger(E(*value).type))
  {
    return Fault(CompileFault::IncompatibleTypes, expressionPlace);
  }
  const TypeId promoted = T().Promoted(E(*value).type);
  const ExprId expression = ConvertTo(*value, promoted);
  if (const Result<void> height = CheckHeight(expressionPlace); !height)
  {
    return Failure(height.error());
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  const StmtId id = NewStmt(StmtKind::Switch, place);
  S(id).expr = expression;
  SwitchContext context;
  context.variablyModifiedCount = m_variablyModifiedCount;
  context.id = id;
  context.type = promoted;
  m_function.switches.push_back(std::move(context));
  m_function.breakTargets.push_back(id);
  const Result<StmtId> body = ParseStatement();
  m_function.breakTargets.pop_back();
  const SwitchContext finished = std::move(m_function.switches.back());
  m_function.switches.pop_back();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  WarnFallthrough(*body);
  S(id).childFirst = static_cast<std::uint32_t>(m_program.children.size());
  S(id).childCount = static_cast<std::uint32_t>(finished.cases.size());
  m_program.children.insert(m_program.children.end(), finished.cases.begin(), finished.cases.end());
  return id;
}

Result<StmtId> ParserState::ParseCase()
{
  const Place place = Take().place;
  if (m_function.switches.empty())
  {
    return Fault(CompileFault::BadJump, place);
  }
  const Result<ConstantValue> constant = ParseConstantExpression();
  if (!constant)
  {
    return Failure(constant.error());
  }
  SwitchContext& context = m_function.switches.back();
  if (!m_variablyModified.empty() && m_variablyModified.back() > context.variablyModifiedCount)
  {
    return Fault(CompileFault::BadJump, place); // inside the scope of an identifier the switch is not (C23 6.8.5.3)
  }
  const std::uint64_t value = NormalizeInteger(T(), constant->value, context.type);
  if (std::ranges::find(context.values, value) != context.values.end())
  {
    return Fault(CompileFault::DuplicateCase, place);
  }
  context.values.push_back(value);
  const StmtId id = NewStmt(StmtKind::Case, place);
  S(id).value = value;
  context.cases.push_back(id);
  if (const Result<Place> colon = Expect(Punctuator::Colon); !colon)
  {
    return Failure(colon.error());
  }
  const Result<StmtId> body = ParseLabelBody();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  return id;
}

Result<StmtId> ParserState::ParseDefault()
{
  const Place place = Take().place;
  if (m_function.switches.empty())
  {
    return Fault(CompileFault::BadJump, place);
  }
  SwitchContext& context = m_function.switches.back();
  if (!m_variablyModified.empty() && m_variablyModified.back() > context.variablyModifiedCount)
  {
    return Fault(CompileFault::BadJump, place);
  }
  if (context.hasDefault)
  {
    return Fault(CompileFault::DuplicateCase, place);
  }
  context.hasDefault = true;
  const StmtId id = NewStmt(StmtKind::Default, place);
  context.cases.push_back(id);
  if (const Result<Place> colon = Expect(Punctuator::Colon); !colon)
  {
    return Failure(colon.error());
  }
  const Result<StmtId> body = ParseLabelBody();
  if (!body)
  {
    return body;
  }
  S(id).body = *body;
  return id;
}

Result<StmtId> ParserState::ParseJump(StmtKind _kind)
{
  const Place place = Take().place;
  const std::vector<StmtId>& targets = _kind == StmtKind::Break ? m_function.breakTargets : m_function.continueTargets;
  if (targets.empty())
  {
    return Fault(CompileFault::BadJump, place);
  }
  const StmtId id = NewStmt(_kind, place);
  S(id).target = targets.back();
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  return id;
}

Result<StmtId> ParserState::ParseReturn()
{
  const Place place = Take().place;
  const StmtId id = NewStmt(StmtKind::Return, place);
  const bool returnsVoid = T().IsVoid(m_function.returnType);
  if (IsPunct(Punctuator::Semicolon))
  {
    if (!returnsVoid)
    {
      return Fault(CompileFault::ReturnMismatch, place);
    }
  }
  else
  {
    if (returnsVoid)
    {
      return Fault(CompileFault::ReturnMismatch, place);
    }
    const Place expressionPlace = Peek().place;
    const Result<ExprId> raw = ParseExpression();
    if (!raw)
    {
      return Failure(raw.error());
    }
    const Result<ExprId> value = Value(*raw);
    if (!value)
    {
      return Failure(value.error());
    }
    const Result<ExprId> converted = ConvertAssign(*value, m_function.returnType, expressionPlace);
    if (!converted)
    {
      return Failure(converted.error());
    }
    if (const Result<void> height = CheckHeight(expressionPlace); !height)
    {
      return Failure(height.error());
    }
    S(id).expr = *converted;
  }
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  return id;
}

Result<StmtId> ParserState::ParseGoto()
{
  const Place place = Take().place;
  if (!IsName())
  {
    return FaultHere(CompileFault::ExpectedToken);
  }
  const Token name = Take();
  const StmtId id = NewStmt(StmtKind::Goto, place);
  S(id).label = LabelNumber(name.text, name.place);
  LabelInfo& label = m_function.labels.find(name.text)->second;
  if (!label.isDefined)
  {
    label.jumps.emplace_back(place, m_variablyModified);
  }
  else if (IsVariablyModifiedJump(m_variablyModified, label.variablyModified))
  {
    return Fault(CompileFault::BadJump, place);
  }
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  return id;
}

Result<StmtId> ParserState::ParseStatement()
{
  // On the stack once for each level of nesting, so it holds the recursion and nothing else: which statement this is
  // is StartOfStatement's (ADR-012, the nesting ceiling).
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return Failure(nesting.error());
  }
  const DepthScope scope(m_depth);
  switch (StartOfStatement())
  {
  case StatementStart::Attributes:
    return ParseAttributedStatement();
  case StatementStart::Labeled:
    return ParseLabeled();
  case StatementStart::If:
    return ParseIf();
  case StatementStart::While:
    return ParseWhile();
  case StatementStart::Do:
    return ParseDoWhile();
  case StatementStart::For:
    return ParseFor();
  case StatementStart::Switch:
    return ParseSwitch();
  case StatementStart::Case:
    return ParseCase();
  case StatementStart::Default:
    return ParseDefault();
  case StatementStart::Break:
    return ParseJump(StmtKind::Break);
  case StatementStart::Continue:
    return ParseJump(StmtKind::Continue);
  case StatementStart::Return:
    return ParseReturn();
  case StatementStart::Goto:
    return ParseGoto();
  case StatementStart::Compound:
    return ParseCompound(true);
  case StatementStart::Null:
    return NewStmt(StmtKind::Null, Take().place);
  case StatementStart::Expression:
    break;
  }
  return ParseExpressionStatement();
}

StatementStart ParserState::StartOfStatement() const noexcept
{
  if (IsAttributeStart())
  {
    return StatementStart::Attributes;
  }
  const Token& token = Peek();
  if (token.kind == TokenKind::Identifier)
  {
    if (IsName() && IsPunct(Punctuator::Colon, 1))
    {
      return StatementStart::Labeled;
    }
    const std::string_view text = token.text;
    if (text == "if")
    {
      return StatementStart::If;
    }
    if (text == "while")
    {
      return StatementStart::While;
    }
    if (text == "do")
    {
      return StatementStart::Do;
    }
    if (text == "for")
    {
      return StatementStart::For;
    }
    if (text == "switch")
    {
      return StatementStart::Switch;
    }
    if (text == "case")
    {
      return StatementStart::Case;
    }
    if (text == "default")
    {
      return StatementStart::Default;
    }
    if (text == "break")
    {
      return StatementStart::Break;
    }
    if (text == "continue")
    {
      return StatementStart::Continue;
    }
    if (text == "return")
    {
      return StatementStart::Return;
    }
    if (text == "goto")
    {
      return StatementStart::Goto;
    }
  }
  else if (token.kind == TokenKind::Punctuator)
  {
    if (token.punctuator == Punctuator::LeftBrace)
    {
      return StatementStart::Compound;
    }
    if (token.punctuator == Punctuator::Semicolon)
    {
      return StatementStart::Null;
    }
  }
  return StatementStart::Expression;
}

Result<StmtId> ParserState::ParseAttributedStatement()
{
  const Place place = Peek().place;
  const Result<Attributes> attributes = ParseAttributeSequence();
  if (!attributes)
  {
    return Failure(attributes.error());
  }
  if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::Other); !checked)
  {
    return Failure(checked.error());
  }
  if (IsPunct(Punctuator::Semicolon))
  {
    Take();
    const StmtId null = NewStmt(StmtKind::Null, place);
    S(null).isFallthrough = attributes->isFallthrough;
    return null;
  }
  return ParseStatement();
}

} // namespace Neuron::NccCore
