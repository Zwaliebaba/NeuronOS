// Tools/NccCore/ParserWarnings.cpp
//
// What the parser warns of (ADR-029): a local or a parameter nothing uses, an implicit conversion that may change a
// value, a `case` the statement before it runs into, and a comparison that makes a signed value unsigned. A warning
// changes nothing the parser builds, and a body with an error is not looked at for the first and the third.
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace Neuron::NccCore
{

namespace
{

bool IsBefore(const Place& _left, const Place& _right) noexcept
{
  if (_left.file != _right.file)
  {
    return _left.file < _right.file;
  }
  if (_left.line != _right.line)
  {
    return _left.line < _right.line;
  }
  return _left.column < _right.column;
}

/// Whether every value of an integer type of `_sourceWidth` bits, signed or not, is one of the target's.
bool HoldsEvery(std::uint32_t _sourceWidth, bool _sourceIsSigned, std::uint32_t _targetWidth, bool _targetIsSigned) noexcept
{
  if (_sourceIsSigned == _targetIsSigned)
  {
    return _sourceWidth <= _targetWidth;
  }
  return !_sourceIsSigned && _sourceWidth < _targetWidth; // unsigned into signed needs a bit more
}

/// Whether the integer `_value`, held as an Integer node holds it for a type whose signedness is `_isSigned`, is a
/// value of the integer type of `_targetWidth` bits.
bool HoldsValue(std::uint64_t _value, bool _isSigned, std::uint32_t _targetWidth, bool _targetIsSigned) noexcept
{
  const bool isNegative = _isSigned && static_cast<std::int64_t>(_value) < 0;
  if (_targetIsSigned)
  {
    const std::uint64_t positiveMax =
      _targetWidth >= 64 ? std::uint64_t{std::numeric_limits<std::int64_t>::max()} : (std::uint64_t{1} << (_targetWidth - 1)) - 1;
    if (!isNegative)
    {
      return _value <= positiveMax;
    }
    // -_value as an unsigned magnitude: at most one more than the largest positive value.
    const std::uint64_t magnitude = ~_value + 1;
    return magnitude <= positiveMax + 1;
  }
  if (isNegative)
  {
    return false;
  }
  return _targetWidth >= 64 || _value < (std::uint64_t{1} << _targetWidth);
}

/// How deep FitsIn looks into an expression: far enough for the conditionals and masks code writes.
constexpr std::uint32_t FITS_DEPTH_MAX = 16;

/// Whether every value the integer expression `_value` can have is one of the integer type of `_targetWidth` bits: by
/// its type, its constant, or what it is. A comparison is 0 or 1, a conditional holds what its arms hold, and `x & y`
/// no more than an operand that is not negative.
bool FitsIn(const Program& _program, ExprId _value, std::uint32_t _targetWidth, bool _targetIsSigned, std::uint32_t _depth) noexcept
{
  const Expr& expr = _program.expressions[_value];
  const TypeTable& types = _program.types;
  const TypeId type = types.Unqualified(expr.type);
  if (types.KindOf(type) == TypeKind::Bool)
  {
    return HoldsValue(1, false, _targetWidth, _targetIsSigned);
  }
  if (!types.IsInteger(type))
  {
    return false;
  }
  std::uint64_t constant = 0;
  if (EvaluateInteger(_program, _value, constant) == ConstantStatus::Constant)
  {
    return HoldsValue(constant, types.IsSigned(type), _targetWidth, _targetIsSigned);
  }
  if (HoldsEvery(types.BitWidthOf(type), types.IsSigned(type), _targetWidth, _targetIsSigned))
  {
    return true;
  }
  if (_depth >= FITS_DEPTH_MAX)
  {
    return false;
  }
  switch (expr.kind)
  {
  case ExprKind::LogicalNot:
  case ExprKind::LogicalAnd:
  case ExprKind::LogicalOr:
    return HoldsValue(1, false, _targetWidth, _targetIsSigned);
  case ExprKind::Conditional:
    return FitsIn(_program, expr.second, _targetWidth, _targetIsSigned, _depth + 1) &&
           FitsIn(_program, expr.third, _targetWidth, _targetIsSigned, _depth + 1);
  case ExprKind::Convert:
  {
    // A conversion that keeps every value of its operand: the operand's values are the ones to judge.
    const TypeId operand = types.Unqualified(_program.expressions[expr.first].type);
    const bool keeps = types.KindOf(operand) == TypeKind::Bool ||
                       (types.IsInteger(operand) &&
                        HoldsEvery(types.BitWidthOf(operand), types.IsSigned(operand), types.BitWidthOf(type), types.IsSigned(type)));
    return keeps && FitsIn(_program, expr.first, _targetWidth, _targetIsSigned, _depth + 1);
  }
  case ExprKind::Binary:
    switch (expr.op)
    {
    case Operator::Equal:
    case Operator::NotEqual:
    case Operator::Less:
    case Operator::LessEqual:
    case Operator::Greater:
    case Operator::GreaterEqual:
      return HoldsValue(1, false, _targetWidth, _targetIsSigned);
    case Operator::BitAnd:
    {
      // An operand that is not negative and that the target holds bounds the result; a signed target keeps its sign bit.
      const std::uint32_t boundWidth = _targetIsSigned ? _targetWidth - 1 : _targetWidth;
      return FitsIn(_program, expr.first, boundWidth, false, _depth + 1) || FitsIn(_program, expr.second, boundWidth, false, _depth + 1);
    }
    default:
      return false;
    }
  default:
    return false;
  }
}

} // namespace

void ParserState::Warn(CompileWarningKind _kind, const Place& _place)
{
  m_warnings.Add(CompileWarning{_kind, _place});
}

void ParserState::WarnUnused(const Scope& _scope)
{
  if (!m_function.isActive || m_recoveryCount != m_function.recoveriesAtStart)
  {
    return;
  }
  std::vector<std::pair<Place, CompileWarningKind>> found;
  for (const auto& [name, id] : _scope.names)
  {
    const Decl& decl = D(id);
    if (name.empty() || decl.kind != DeclKind::Object || decl.isUsed || decl.isMaybeUnused || decl.linkage != Linkage::None)
    {
      continue;
    }
    found.emplace_back(decl.place, decl.isParameter ? CompileWarningKind::UnusedParameter : CompileWarningKind::UnusedVariable);
  }
  // The scope's names are in the order of their spelling: the warnings are in the order of the source.
  std::ranges::sort(found, [](const auto& _left, const auto& _right) { return IsBefore(_left.first, _right.first); });
  for (const auto& [place, kind] : found)
  {
    Warn(kind, place);
  }
}

void ParserState::WarnConversion(ExprId _value, TypeId _target, const Place& _place)
{
  const TypeId source = T().Unqualified(E(_value).type);
  const TypeId target = T().Unqualified(_target);
  if (source == target || T().KindOf(target) == TypeKind::Bool || T().KindOf(source) == TypeKind::Bool)
  {
    return;
  }
  std::uint64_t constant = 0;
  const bool isConstant = EvaluateArithmetic(m_program, _value, constant) == ConstantStatus::Constant;
  const bool sourceIsInteger = T().IsInteger(source);
  const bool targetIsInteger = T().IsInteger(target);
  bool losesValue = false;
  if (sourceIsInteger && targetIsInteger)
  {
    const bool targetIsSigned = T().IsSigned(target);
    const std::uint32_t targetWidth = T().BitWidthOf(target);
    losesValue = !FitsIn(m_program, _value, targetWidth, targetIsSigned, 0);
  }
  else if (targetIsInteger)
  {
    // Floating to an integer: only a constant the integer holds exactly keeps its value.
    losesValue = !isConstant || ConvertConstant(T(), ConvertConstant(T(), constant, source, target), target, source) != constant;
  }
  else if (sourceIsInteger)
  {
    // An integer to a floating type: a constant that does not come back the same. Any other is not warned of.
    losesValue = isConstant && ConvertConstant(T(), ConvertConstant(T(), constant, source, target), target, source) != constant;
  }
  else
  {
    // A floating value to a narrower floating type, unless it is a constant: a literal rounds as it is written.
    losesValue = !isConstant && T().SizeOf(target) < T().SizeOf(source);
  }
  if (losesValue)
  {
    Warn(CompileWarningKind::ConversionLosesValue, _place);
  }
}

void ParserState::WarnSignedComparison(ExprId _left, ExprId _right, const Place& _place)
{
  const TypeId left = T().Unqualified(E(_left).type);
  const TypeId right = T().Unqualified(E(_right).type);
  if (!T().IsInteger(left) || !T().IsInteger(right) || T().KindOf(left) == TypeKind::Bool || T().KindOf(right) == TypeKind::Bool ||
      T().IsSigned(T().CommonArithmetic(left, right)))
  {
    return;
  }
  for (const ExprId side : {_left, _right})
  {
    if (!T().IsSigned(T().Unqualified(E(side).type)))
    {
      continue;
    }
    std::uint64_t value = 0;
    if (EvaluateInteger(m_program, side, value) == ConstantStatus::Constant && static_cast<std::int64_t>(value) >= 0)
    {
      continue;
    }
    Warn(CompileWarningKind::SignedUnsignedCompared, _place);
    return;
  }
}

bool ParserState::MayCompleteNormally(StmtId _statement) const noexcept
{
  const Stmt& statement = m_program.statements[_statement];
  switch (statement.kind)
  {
  case StmtKind::Break:
  case StmtKind::Continue:
  case StmtKind::Return:
  case StmtKind::Goto:
    return false;
  case StmtKind::Null:
    return !statement.isFallthrough; // `[[fallthrough]];` says that it goes on, on purpose
  case StmtKind::Expression:
  {
    // A call of a function that does not return.
    ExprId callee = NO_NODE;
    if (statement.expr != NO_NODE && E(statement.expr).kind == ExprKind::Call)
    {
      callee = E(statement.expr).first;
    }
    while (callee != NO_NODE && E(callee).kind == ExprKind::Convert)
    {
      callee = E(callee).first;
    }
    return callee == NO_NODE || E(callee).kind != ExprKind::FunctionAddress || !D(E(callee).decl).isNoreturn;
  }
  case StmtKind::Compound:
    return statement.childCount == 0 || MayCompleteNormally(m_program.children[statement.childFirst + statement.childCount - 1]);
  case StmtKind::If:
    return statement.otherwise == NO_NODE || MayCompleteNormally(statement.body) || MayCompleteNormally(statement.otherwise);
  case StmtKind::Case:
  case StmtKind::Default:
  case StmtKind::Label:
    return statement.body == NO_NODE || MayCompleteNormally(statement.body);
  default:
    return true;
  }
}

void ParserState::WarnFallthrough(StmtId _body)
{
  const Stmt& body = m_program.statements[_body];
  if (body.kind != StmtKind::Compound || m_recoveryCount != m_function.recoveriesAtStart)
  {
    return;
  }
  for (std::uint32_t index = 1; index < body.childCount; ++index)
  {
    const StmtId child = m_program.children[body.childFirst + index];
    const StmtKind kind = m_program.statements[child].kind;
    if ((kind == StmtKind::Case || kind == StmtKind::Default) && MayCompleteNormally(m_program.children[body.childFirst + index - 1]))
    {
      Warn(CompileWarningKind::ImplicitFallthrough, m_program.statements[child].place);
    }
  }
}

} // namespace Neuron::NccCore
