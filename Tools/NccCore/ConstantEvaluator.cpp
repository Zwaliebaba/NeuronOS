// Tools/NccCore/ConstantEvaluator.cpp
//
// EvaluateInteger and EvaluateArithmetic: a constant expression, worked out by P-code's rules (Design/Compiler.md,
// "What C means here"). All integer arithmetic is done on unsigned 64-bit numbers and narrowed with masks, so that no
// step of it is undefined in C++ whatever the operands are. Floating arithmetic is C++'s binary32 and binary64, which
// rounds to nearest with ties to even as P-code's does; what C++ would leave undefined or to the machine is decided
// first, the same way the interpreter decides it (Runtime/Arithmetic.h): a division by zero, a number too large for the
// integer it is converted to, an unsigned 64-bit integer converted to a floating number, and the bits of a result that
// is not a number.
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <concepts>
#include <limits>
#include <type_traits>

namespace Neuron::NccCore
{

std::uint64_t NormalizeInteger(const TypeTable& _types, std::uint64_t _value, TypeId _type) noexcept
{
  const std::uint64_t bits = _types.BitWidthOf(_type);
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

/// The one bit pattern of a result that is not a number (Design/Components.md, "The P-code machine").
constexpr std::uint32_t NOT_A_NUMBER_BITS_32 = 0x7FC00000u;
constexpr std::uint64_t NOT_A_NUMBER_BITS_64 = 0x7FF8000000000000u;
constexpr std::uint32_t SIGN_BIT_32 = 0x80000000u;
constexpr std::uint64_t SIGN_BIT_64 = 0x8000000000000000u;

static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559);

std::uint64_t Normalize(const TypeTable& _types, std::uint64_t _value, TypeId _type) noexcept
{
  return NormalizeInteger(_types, _value, _type);
}

/// The kind of the slot a `_BitInt` lives in, which is how the generator reads and converts it: 32 bits up to a width of 32,
/// 64 above, and signed or unsigned as the type is.
TypeKind SlotKindOfBitInt(const TypeTable& _types, TypeId _type) noexcept
{
  const bool isSigned = _types.IsSigned(_type);
  if (_types.BitWidthOf(_type) <= 32)
  {
    return isSigned ? TypeKind::Int : TypeKind::UnsignedInt;
  }
  return isSigned ? TypeKind::LongLong : TypeKind::UnsignedLongLong;
}

/// The kind an arithmetic type is computed in: an enum as its underlying type, long double as double.
TypeKind ArithmeticKind(const TypeTable& _types, TypeId _type) noexcept
{
  const TypeId type = _types.Unqualified(_type);
  const TypeKind kind = _types.KindOf(type);
  if (kind == TypeKind::Enum)
  {
    return ArithmeticKind(_types, _types.EnumOf(type).underlying);
  }
  return kind == TypeKind::LongDouble ? TypeKind::Double : kind;
}

float SingleOf(std::uint64_t _bits) noexcept
{
  return std::bit_cast<float>(static_cast<std::uint32_t>(_bits));
}

double DoubleOf(std::uint64_t _bits) noexcept
{
  return std::bit_cast<double>(_bits);
}

std::uint64_t BitsOf(float _value) noexcept
{
  return std::isnan(_value) ? NOT_A_NUMBER_BITS_32 : std::bit_cast<std::uint32_t>(_value);
}

std::uint64_t BitsOf(double _value) noexcept
{
  return std::isnan(_value) ? NOT_A_NUMBER_BITS_64 : std::bit_cast<std::uint64_t>(_value);
}

/// Whether a value of an arithmetic type is zero, as a condition tests it: minus zero is zero, and what is not a
/// number is not.
bool IsZero(const TypeTable& _types, std::uint64_t _bits, TypeId _type) noexcept
{
  switch (ArithmeticKind(_types, _type))
  {
  case TypeKind::Float:
    return (_bits & ~std::uint64_t{SIGN_BIT_32}) == 0;
  case TypeKind::Double:
    return (_bits & ~SIGN_BIT_64) == 0;
  default:
    return _bits == 0;
  }
}

template <std::floating_point F> constexpr F PowerOfTwo(int _exponent) noexcept
{
  F value{1};
  for (int doubled = 0; doubled < _exponent; ++doubled)
  {
    value *= F{2};
  }
  return value;
}

/// An unsigned 64-bit integer as a floating number, rounded once: half of it, with the dropped bit kept as a mark,
/// converted as a signed number and doubled, which is exact.
template <std::floating_point F> F FloatOfUnsigned64(std::uint64_t _value) noexcept
{
  if ((_value >> 63u) == 0)
  {
    return static_cast<F>(static_cast<std::int64_t>(_value));
  }
  const std::uint64_t halved = (_value >> 1u) | (_value & 1u);
  const F half = static_cast<F>(static_cast<std::int64_t>(halved));
  return half + half;
}

/// A floating number as a signed integer, rounded towards zero and saturating; what is not a number gives zero.
template <std::signed_integral To, std::floating_point F> To SaturateToSigned(F _value) noexcept
{
  constexpr F TOO_LARGE = PowerOfTwo<F>(std::numeric_limits<To>::digits);
  if (std::isnan(_value))
  {
    return 0;
  }
  if (_value >= TOO_LARGE)
  {
    return std::numeric_limits<To>::max();
  }
  if (_value <= -TOO_LARGE)
  {
    return std::numeric_limits<To>::min();
  }
  return static_cast<To>(_value);
}

/// The same for an unsigned integer, whose smallest is zero.
template <std::unsigned_integral To, std::floating_point F> To SaturateToUnsigned(F _value) noexcept
{
  constexpr F TOO_LARGE = PowerOfTwo<F>(std::numeric_limits<To>::digits);
  constexpr F SIGNED_TOO_LARGE = PowerOfTwo<F>(63);
  if (std::isnan(_value) || _value <= F{0})
  {
    return 0;
  }
  if (_value >= TOO_LARGE)
  {
    return std::numeric_limits<To>::max();
  }
  if (_value < SIGNED_TOO_LARGE)
  {
    return static_cast<To>(static_cast<std::int64_t>(_value));
  }
  return static_cast<To>(static_cast<std::uint64_t>(static_cast<std::int64_t>(_value - SIGNED_TOO_LARGE)) + (std::uint64_t{1} << 63u));
}

/// A floating number converted to an integer kind, as the generator converts it: a type narrower than int through int.
template <std::floating_point F> std::uint64_t IntegerOfFloating(F _value, TypeKind _to) noexcept
{
  switch (_to)
  {
  case TypeKind::Long:
  case TypeKind::LongLong:
    return static_cast<std::uint64_t>(SaturateToSigned<std::int64_t>(_value));
  case TypeKind::UnsignedLong:
  case TypeKind::UnsignedLongLong:
    return SaturateToUnsigned<std::uint64_t>(_value);
  case TypeKind::UnsignedInt:
    return SaturateToUnsigned<std::uint32_t>(_value);
  default:
    return static_cast<std::uint64_t>(static_cast<std::int64_t>(SaturateToSigned<std::int32_t>(_value)));
  }
}

/// A quotient. A divisor of zero never reaches C++'s division: zero or what is not a number divided by zero is not a
/// number, and anything else is infinity with the sign the two give it.
template <std::floating_point F> F DivideFloat(F _dividend, F _divisor) noexcept
{
  if (_divisor != F{0})
  {
    return _dividend / _divisor;
  }
  if (std::isnan(_dividend) || _dividend == F{0})
  {
    return std::numeric_limits<F>::quiet_NaN();
  }
  return std::signbit(_dividend) != std::signbit(_divisor) ? -std::numeric_limits<F>::infinity() : std::numeric_limits<F>::infinity();
}

/// `_left op _right` for one of Add to Divide and Equal to GreaterEqual, on two floating numbers of one format. A
/// comparison gives 1 or 0, and is false whenever a side is not a number, but for NotEqual.
template <std::floating_point F> std::uint64_t FloatingBinary(Operator _op, F _left, F _right, bool& _outIsDefined) noexcept
{
  _outIsDefined = true;
  switch (_op)
  {
  case Operator::Add:
    return BitsOf(static_cast<F>(_left + _right));
  case Operator::Subtract:
    return BitsOf(static_cast<F>(_left - _right));
  case Operator::Multiply:
    return BitsOf(static_cast<F>(_left * _right));
  case Operator::Divide:
    return BitsOf(DivideFloat(_left, _right));
  case Operator::Equal:
    return _left == _right ? 1 : 0;
  case Operator::NotEqual:
    return _left != _right ? 1 : 0;
  case Operator::Less:
    return _left < _right ? 1 : 0;
  case Operator::LessEqual:
    return _left <= _right ? 1 : 0;
  case Operator::Greater:
    return _right < _left ? 1 : 0;
  case Operator::GreaterEqual:
    return _right <= _left ? 1 : 0;
  default:
    _outIsDefined = false;
    return 0;
  }
}

class Evaluator
{
public:
  /// `_allowsFloating`: an arithmetic constant expression, in which floating numbers may be anywhere; otherwise an
  /// integer constant expression, in which a floating constant may only be what a conversion to an integer converts.
  Evaluator(const Program& _program, bool _allowsFloating) noexcept
    : m_program(_program),
      m_types(_program.types),
      m_allowsFloating(_allowsFloating)
  {
  }

  [[nodiscard]] ConstantStatus Evaluate(ExprId _id, std::uint32_t _depth, std::uint64_t& _out) const noexcept
  {
    if (_id >= m_program.expressions.size() || _depth > EVALUATION_DEPTH_MAX)
    {
      return ConstantStatus::NotConstant;
    }
    const Expr& expr = m_program.expressions[_id];
    if (expr.type == NO_TYPE || !(m_types.IsInteger(expr.type) || (m_allowsFloating && m_types.IsFloating(expr.type))))
    {
      return ConstantStatus::NotConstant;
    }
    switch (expr.kind)
    {
    case ExprKind::Integer:
    case ExprKind::Floating:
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
      const bool isTrue = !IsZero(m_types, condition, m_program.expressions[expr.first].type);
      return Evaluate(isTrue ? expr.second : expr.third, _depth + 1, _out);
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
    if (_expr.first >= m_program.expressions.size())
    {
      return ConstantStatus::NotConstant;
    }
    const Expr& source = m_program.expressions[_expr.first];
    std::uint64_t value = 0;
    if (!m_allowsFloating && m_types.IsInteger(_expr.type) && m_types.IsFloating(source.type) &&
        (source.kind == ExprKind::Floating || source.kind == ExprKind::Load))
    {
      // C23 6.6: a floating constant, or a named constant of a floating type, converted straight to an integer type is
      // in an integer constant expression. Where one is asked for, nothing but a cast puts it straight under such a
      // conversion: everything else that converts a floating value to an integer is not a constant.
      const ConstantStatus status = Evaluator(m_program, true).Evaluate(_expr.first, _depth + 1, value);
      if (status != ConstantStatus::Constant)
      {
        return status;
      }
    }
    else
    {
      const ConstantStatus status = Evaluate(_expr.first, _depth + 1, value);
      if (status != ConstantStatus::Constant)
      {
        return status;
      }
    }
    _out = ConvertConstant(m_types, value, source.type, _expr.type);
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
    const TypeKind kind = ArithmeticKind(m_types, _expr.type);
    switch (_expr.kind)
    {
    case ExprKind::Negate:
      // A floating number changes its sign bit and nothing else, as `xor` does it, even one that is not a number.
      if (kind == TypeKind::Float)
      {
        _out = value ^ SIGN_BIT_32;
      }
      else if (kind == TypeKind::Double)
      {
        _out = value ^ SIGN_BIT_64;
      }
      else
      {
        _out = Normalize(m_types, std::uint64_t{0} - value, _expr.type);
      }
      break;
    case ExprKind::BitNot:
      _out = Normalize(m_types, ~value, _expr.type);
      break;
    default:
      _out = IsZero(m_types, value, m_program.expressions[_expr.first].type) ? 1 : 0;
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
    const TypeKind operandKind = ArithmeticKind(m_types, operandType);
    if (operandKind == TypeKind::Float || operandKind == TypeKind::Double)
    {
      bool isDefined = false;
      _out = operandKind == TypeKind::Float ? FloatingBinary(_expr.op, SingleOf(left), SingleOf(right), isDefined)
                                            : FloatingBinary(_expr.op, DoubleOf(left), DoubleOf(right), isDefined);
      return isDefined ? ConstantStatus::Constant : ConstantStatus::NotConstant;
    }
    const bool isSigned = m_types.IsSigned(operandType);
    // A shift count is cut to the bits of the slot, which for a `_BitInt` is 32 or 64 and not its width.
    const std::uint64_t bits = m_types.IsBitInt(operandType) ? (m_types.BitWidthOf(operandType) <= 32 ? 32 : 64)
                                                             : std::max<std::uint64_t>(m_types.SizeOf(operandType) * 8, 8);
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
    const bool leftIsZero = IsZero(m_types, left, m_program.expressions[_expr.first].type);
    if (isAnd == leftIsZero)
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
    _out = IsZero(m_types, right, m_program.expressions[_expr.second].type) ? 0 : 1;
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
  bool m_allowsFloating = false;
};

} // namespace

std::uint64_t ConvertConstant(const TypeTable& _types, std::uint64_t _bits, TypeId _from, TypeId _to) noexcept
{
  const TypeKind from = ArithmeticKind(_types, _from);
  const TypeKind to = ArithmeticKind(_types, _to);
  const bool fromIsFloating = from == TypeKind::Float || from == TypeKind::Double;
  if (to == TypeKind::Bool)
  {
    return IsZero(_types, _bits, _from) ? 0 : 1;
  }
  if (to == TypeKind::Float || to == TypeKind::Double)
  {
    if (from == to)
    {
      return _bits;
    }
    if (from == TypeKind::Float)
    {
      return BitsOf(static_cast<double>(SingleOf(_bits)));
    }
    if (from == TypeKind::Double)
    {
      return BitsOf(static_cast<float>(DoubleOf(_bits)));
    }
    // An integer, as its slot holds it: a signed one sign-extended, an unsigned one zero-extended.
    const bool isSigned = _types.IsSigned(_from) && from != TypeKind::Bool;
    if (to == TypeKind::Float)
    {
      return BitsOf(isSigned ? static_cast<float>(static_cast<std::int64_t>(_bits)) : FloatOfUnsigned64<float>(_bits));
    }
    return BitsOf(isSigned ? static_cast<double>(static_cast<std::int64_t>(_bits)) : FloatOfUnsigned64<double>(_bits));
  }
  if (fromIsFloating)
  {
    const TypeKind slotKind = _types.IsBitInt(_to) ? SlotKindOfBitInt(_types, _to) : to;
    const std::uint64_t value =
      from == TypeKind::Float ? IntegerOfFloating(SingleOf(_bits), slotKind) : IntegerOfFloating(DoubleOf(_bits), slotKind);
    return Normalize(_types, value, _to);
  }
  return Normalize(_types, _bits, _to);
}

ConstantStatus EvaluateInteger(const Program& _program, ExprId _expr, std::uint64_t& _outValue) noexcept
{
  std::uint64_t value = 0;
  const ConstantStatus status = Evaluator(_program, false).Evaluate(_expr, 0, value);
  if (status == ConstantStatus::Constant)
  {
    _outValue = value;
  }
  return status;
}

ConstantStatus EvaluateArithmetic(const Program& _program, ExprId _expr, std::uint64_t& _outValue) noexcept
{
  std::uint64_t value = 0;
  const ConstantStatus status = Evaluator(_program, true).Evaluate(_expr, 0, value);
  if (status == ConstantStatus::Constant)
  {
    _outValue = value;
  }
  return status;
}

} // namespace Neuron::NccCore
