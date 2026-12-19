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
    if (const Result<void> item = ParseBlockItem(children); !item)
    {
      return Failure(item.error());
    }
  }
  Take();
  if (_newScope)
  {
    PopScope();
  }
  S(id).childFirst = static_cast<std::uint32_t>(m_program.children.size());
  S(id).childCount = static_cast<std::uint32_t>(children.size());
  m_program.children.insert(m_program.children.end(), children.begin(), children.end());
  return id;
}

Result<void> ParserState::ParseBlockItem(std::vector<StmtId>& _children)
{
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
  if (IsAttributeStart())
  {
    const Place place = Peek().place;
    Result<Attributes> attributes = ParseAttributeSequence();
    if (!attributes)
    {
      return Failure(attributes.error());
    }
    if (IsPunct(Punctuator::Semicolon))
    {
      if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::Other); !checked)
      {
        return checked;
      }
      Take();
      _children.push_back(NewStmt(StmtKind::Null, place));
      return {};
    }
    if (StartsDeclaration())
    {
      return ParseDeclaration(&_children, std::move(*attributes));
    }
    if (const Result<void> checked = CheckAttributes(*attributes, AttributePlace::Other); !checked)
    {
      return checked;
    }
  }
  else if (StartsDeclaration())
  {
    return ParseDeclaration(&_children, Attributes{});
  }
  const Result<StmtId> statement = ParseStatement();
  if (!statement)
  {
    return Failure(statement.error());
  }
  _children.push_back(*statement);
  return {};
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
  if (const Result<Place> semicolon = Expect(Punctuator::Semicolon); !semicolon)
  {
    return Failure(semicolon.error());
  }
  return id;
}

Result<StmtId> ParserState::ParseStatement()
{
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return Failure(nesting.error());
  }
  const DepthScope scope(m_depth);
  if (IsAttributeStart())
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
      return NewStmt(StmtKind::Null, place);
    }
    return ParseStatement();
  }
  const Token& token = Peek();
  if (token.kind == TokenKind::Identifier)
  {
    if (IsName() && IsPunct(Punctuator::Colon, 1))
    {
      return ParseLabeled();
    }
    const std::string_view text = token.text;
    if (text == "if")
    {
      return ParseIf();
    }
    if (text == "while")
    {
      return ParseWhile();
    }
    if (text == "do")
    {
      return ParseDoWhile();
    }
    if (text == "for")
    {
      return ParseFor();
    }
    if (text == "switch")
    {
      return ParseSwitch();
    }
    if (text == "case")
    {
      return ParseCase();
    }
    if (text == "default")
    {
      return ParseDefault();
    }
    if (text == "break")
    {
      return ParseJump(StmtKind::Break);
    }
    if (text == "continue")
    {
      return ParseJump(StmtKind::Continue);
    }
    if (text == "return")
    {
      return ParseReturn();
    }
    if (text == "goto")
    {
      return ParseGoto();
    }
  }
  else if (token.kind == TokenKind::Punctuator)
  {
    if (token.punctuator == Punctuator::LeftBrace)
    {
      return ParseCompound(true);
    }
    if (token.punctuator == Punctuator::Semicolon)
    {
      return NewStmt(StmtKind::Null, Take().place);
    }
  }
  return ParseExpressionStatement();
}

} // namespace Neuron::NccCore
