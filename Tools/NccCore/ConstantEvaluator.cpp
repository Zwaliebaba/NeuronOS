// Tools/NccCore/ConstantEvaluator.cpp
//
// EvaluateInteger: an integer constant expression, worked out by P-code's rules (Design/Compiler.md, "What C means
// here"). All arithmetic is done on unsigned 64-bit numbers and narrowed with masks, so that no step of it is undefined
// in C++ whatever the operands are.
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>

namespace Neuron::NccCore
{

std::uint64_t NormalizeInteger(const TypeTable& _types, std::uint64_t _value, TypeId _type) noexcept
{
  const std::uint64_t bits = _types.SizeOf(_type) * 8;
  if (bits == 0 || bits >= 64)
  {
    return _value;
  }
  const std::uint64_t mask = (std::uint64_t{1} << bits) - 1;
  _value &= mask;
  if (_types.IsSigned(_type) && ((_value >> (bits - 1)) & 1u) != 0)
  {
    _value |= ~mask;
  }
  return _value;
}

namespace
{

/// A tree that parsed holds at most NESTING_DEPTH_MAX levels. Hand-made trees may hold more, and are not constants.
constexpr std::uint32_t EVALUATION_DEPTH_MAX = 1024;

std::uint64_t Normalize(const TypeTable& _types, std::uint64_t _value, TypeId _type) noexcept
{
  return NormalizeInteger(_types, _value, _type);
}

class Evaluator
{
public:
  explicit Evaluator(const Program& _program) noexcept
    : m_program(_program),
      m_types(_program.types)
  {
  }

  [[nodiscard]] ConstantStatus Evaluate(ExprId _id, std::uint32_t _depth, std::uint64_t& _out) const noexcept
  {
    if (_id >= m_program.expressions.size() || _depth > EVALUATION_DEPTH_MAX)
    {
      return ConstantStatus::NotConstant;
    }
    const Expr& expr = m_program.expressions[_id];
    if (expr.type == NO_TYPE || !m_types.IsInteger(expr.type))
    {
      return ConstantStatus::NotConstant;
    }
    switch (expr.kind)
    {
    case ExprKind::Integer:
      _out = expr.value;
      return ConstantStatus::Constant;
    case ExprKind::Convert:
      return EvaluateConvert(expr, _depth, _out);
    case ExprKind::Negate:
    case ExprKind::BitNot:
    case ExprKind::LogicalNot:
      return EvaluateUnary(expr, _depth, _out);
    case ExprKind::Binary:
      return EvaluateBinary(expr, _depth, _out);
    case ExprKind::LogicalAnd:
    case ExprKind::LogicalOr:
      return EvaluateLogical(expr, _depth, _out);
    case ExprKind::Conditional:
    {
      std::uint64_t condition = 0;
      const ConstantStatus status = Evaluate(expr.first, _depth + 1, condition);
      if (status != ConstantStatus::Constant)
      {
        return status;
      }
      return Evaluate(condition != 0 ? expr.second : expr.third, _depth + 1, _out);
    }
    case ExprKind::Load:
      return EvaluateLoad(expr, _depth, _out);
    default:
      return ConstantStatus::NotConstant;
    }
  }

private:
  [[nodiscard]] ConstantStatus EvaluateConvert(const Expr& _expr, std::uint32_t _depth, std::uint64_t& _out) const noexcept
  {
    std::uint64_t value = 0;
    const ConstantStatus status = Evaluate(_expr.first, _depth + 1, value);
    if (status != ConstantStatus::Constant)
    {
      return status;
    }
    if (m_types.KindOf(_expr.type) == TypeKind::Bool)
    {
      _out = value != 0 ? 1 : 0;
    }
    else
    {
      _out = Normalize(m_types, value, _expr.type);
    }
    return ConstantStatus::Constant;
  }

  [[nodiscard]] ConstantStatus EvaluateUnary(const Expr& _expr, std::uint32_t _depth, std::uint64_t& _out) const noexcept
  {
    std::uint64_t value = 0;
    const ConstantStatus status = Evaluate(_expr.first, _depth + 1, value);
    if (status != ConstantStatus::Constant)
    {
      return status;
    }
    switch (_expr.kind)
    {
    case ExprKind::Negate:
      _out = Normalize(m_types, std::uint64_t{0} - value, _expr.type);
      break;
    case ExprKind::BitNot:
      _out = Normalize(m_types, ~value, _expr.type);
      break;
    default:
      _out = value == 0 ? 1 : 0;
      break;
    }
    return ConstantStatus::Constant;
  }

  [[nodiscard]] ConstantStatus EvaluateBinary(const Expr& _expr, std::uint32_t _depth, std::uint64_t& _out) const noexcept
  {
    std::uint64_t left = 0;
    std::uint64_t right = 0;
    ConstantStatus status = Evaluate(_expr.first, _depth + 1, left);
    if (status != ConstantStatus::Constant)
    {
      return status;
    }
    status = Evaluate(_expr.second, _depth + 1, right);
    if (status != ConstantStatus::Constant)
    {
      return status;
    }
    const TypeId operandType = m_program.expressions[_expr.first].type;
    const bool isSigned = m_types.IsSigned(operandType);
    const std::uint64_t bits = std::max<std::uint64_t>(m_types.SizeOf(operandType) * 8, 8);
    std::uint64_t result = 0;
    switch (_expr.op)
    {
    case Operator::Add:
      result = left + right;
      break;
    case Operator::Subtract:
      result = left - right;
      break;
    case Operator::Multiply:
      result = left * right;
      break;
    case Operator::Divide:
    case Operator::Remainder:
    {
      if (right == 0)
      {
        return ConstantStatus::DividesByZero;
      }
      const bool isDivide = _expr.op == Operator::Divide;
      if (isSigned)
      {
        if (right == ~std::uint64_t{0})
        {
          // Dividing by -1 negates and never overflows here: the most negative number wraps, and the remainder is 0.
          result = isDivide ? std::uint64_t{0} - left : 0;
        }
        else
        {
          const auto signedLeft = static_cast<std::int64_t>(left);
          const auto signedRight = static_cast<std::int64_t>(right);
          result = static_cast<std::uint64_t>(isDivide ? signedLeft / signedRight : signedLeft % signedRight);
        }
      }
      else
      {
        result = isDivide ? left / right : left % right;
      }
      break;
    }
    case Operator::ShiftLeft:
      result = left << (right & (bits - 1));
      break;
    case Operator::ShiftRight:
      if (isSigned)
      {
        // An arithmetic shift, written on unsigned operands: the bits shifted in are copies of the sign bit.
        const std::uint64_t count = right & (bits - 1);
        result = (left >> count) | ((left >> 63u) != 0 ? ~(~std::uint64_t{0} >> count) : std::uint64_t{0});
      }
      else
      {
        result = left >> (right & (bits - 1));
      }
      break;
    case Operator::BitAnd:
      result = left & right;
      break;
    case Operator::BitOr:
      result = left | right;
      break;
    case Operator::BitXor:
      result = left ^ right;
      break;
    case Operator::Equal:
      _out = left == right ? 1 : 0;
      return ConstantStatus::Constant;
    case Operator::NotEqual:
      _out = left != right ? 1 : 0;
      return ConstantStatus::Constant;
    case Operator::Less:
      _out = (isSigned ? static_cast<std::int64_t>(left) < static_cast<std::int64_t>(right) : left < right) ? 1 : 0;
      return ConstantStatus::Constant;
    case Operator::LessEqual:
      _out = (isSigned ? static_cast<std::int64_t>(left) <= static_cast<std::int64_t>(right) : left <= right) ? 1 : 0;
      return ConstantStatus::Constant;
    case Operator::Greater:
      _out = (isSigned ? static_cast<std::int64_t>(left) > static_cast<std::int64_t>(right) : left > right) ? 1 : 0;
      return ConstantStatus::Constant;
    case Operator::GreaterEqual:
      _out = (isSigned ? static_cast<std::int64_t>(left) >= static_cast<std::int64_t>(right) : left >= right) ? 1 : 0;
      return ConstantStatus::Constant;
    case Operator::None:
      return ConstantStatus::NotConstant;
    }
    _out = Normalize(m_types, result, _expr.type);
    return ConstantStatus::Constant;
  }

  [[nodiscard]] ConstantStatus EvaluateLogical(const Expr& _expr, std::uint32_t _depth, std::uint64_t& _out) const noexcept
  {
    std::uint64_t left = 0;
    const ConstantStatus status = Evaluate(_expr.first, _depth + 1, left);
    if (status != ConstantStatus::Constant)
    {
      return status;
    }
    const bool isAnd = _expr.kind == ExprKind::LogicalAnd;
    if (isAnd == (left == 0))
    {
      // `0 && x` and `1 || x`: the second is not evaluated, so nothing in it is an error.
      _out = isAnd ? 0 : 1;
      return ConstantStatus::Constant;
    }
    std::uint64_t right = 0;
    const ConstantStatus second = Evaluate(_expr.second, _depth + 1, right);
    if (second != ConstantStatus::Constant)
    {
      return second;
    }
    _out = right != 0 ? 1 : 0;
    return ConstantStatus::Constant;
  }

  [[nodiscard]] ConstantStatus EvaluateLoad(const Expr& _expr, std::uint32_t _depth, std::uint64_t& _out) const noexcept
  {
    if (_expr.first >= m_program.expressions.size())
    {
      return ConstantStatus::NotConstant;
    }
    const Expr& object = m_program.expressions[_expr.first];
    if (object.kind != ExprKind::Object || object.decl >= m_program.declarations.size())
    {
      return ConstantStatus::NotConstant;
    }
    const Decl& decl = m_program.declarations[object.decl];
    if (!decl.isConstexpr || decl.initializer >= m_program.initializers.size())
    {
      return ConstantStatus::NotConstant;
    }
    const Initializer& initializer = m_program.initializers[decl.initializer];
    if (initializer.pieceCount != 1 || initializer.pieceFirst >= m_program.pieces.size())
    {
      return ConstantStatus::NotConstant;
    }
    const InitPiece& piece = m_program.pieces[initializer.pieceFirst];
    if (piece.kind != PieceKind::Value)
    {
      return ConstantStatus::NotConstant;
    }
    return Evaluate(piece.value, _depth + 1, _out);
  }

  const Program& m_program;
  const TypeTable& m_types;
};

} // namespace

ConstantStatus EvaluateInteger(const Program& _program, ExprId _expr, std::uint64_t& _outValue) noexcept
{
  std::uint64_t value = 0;
  const ConstantStatus status = Evaluator(_program).Evaluate(_expr, 0, value);
  if (status == ConstantStatus::Constant)
  {
    _outValue = value;
  }
  return status;
}

} // namespace Neuron::NccCore
