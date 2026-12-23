// Tools/NccCore/ParserExpressions.cpp
//
// Expressions (C23 6.5): typed as they are read, every conversion a node, every read of an lvalue a Load (Program.h).
#include "pch.h"
#include "Tools/NccCore/ParserLiterals.h"
#include "Tools/NccCore/ParserState.h"

namespace Neuron::NccCore
{

namespace
{

int PrecedenceOf(const Token& _token) noexcept
{
  if (_token.kind != TokenKind::Punctuator)
  {
    return 0;
  }
  switch (_token.punctuator)
  {
  case Punctuator::BarBar:
    return 1;
  case Punctuator::AmpersandAmpersand:
    return 2;
  case Punctuator::Bar:
    return 3;
  case Punctuator::Caret:
    return 4;
  case Punctuator::Ampersand:
    return 5;
  case Punctuator::EqualEqual:
  case Punctuator::ExclamationEqual:
    return 6;
  case Punctuator::Less:
  case Punctuator::Greater:
  case Punctuator::LessEqual:
  case Punctuator::GreaterEqual:
    return 7;
  case Punctuator::LessLess:
  case Punctuator::GreaterGreater:
    return 8;
  case Punctuator::Plus:
  case Punctuator::Minus:
    return 9;
  case Punctuator::Star:
  case Punctuator::Slash:
  case Punctuator::Percent:
    return 10;
  default:
    return 0;
  }
}

/// The operator a binary or compound-assignment punctuator stands for.
Operator OperatorOf(Punctuator _punctuator) noexcept
{
  switch (_punctuator)
  {
  case Punctuator::Plus:
  case Punctuator::PlusEqual:
    return Operator::Add;
  case Punctuator::Minus:
  case Punctuator::MinusEqual:
    return Operator::Subtract;
  case Punctuator::Star:
  case Punctuator::StarEqual:
    return Operator::Multiply;
  case Punctuator::Slash:
  case Punctuator::SlashEqual:
    return Operator::Divide;
  case Punctuator::Percent:
  case Punctuator::PercentEqual:
    return Operator::Remainder;
  case Punctuator::LessLess:
  case Punctuator::LessLessEqual:
    return Operator::ShiftLeft;
  case Punctuator::GreaterGreater:
  case Punctuator::GreaterGreaterEqual:
    return Operator::ShiftRight;
  case Punctuator::Ampersand:
  case Punctuator::AmpersandEqual:
    return Operator::BitAnd;
  case Punctuator::Bar:
  case Punctuator::BarEqual:
    return Operator::BitOr;
  case Punctuator::Caret:
  case Punctuator::CaretEqual:
    return Operator::BitXor;
  case Punctuator::EqualEqual:
    return Operator::Equal;
  case Punctuator::ExclamationEqual:
    return Operator::NotEqual;
  case Punctuator::Less:
    return Operator::Less;
  case Punctuator::LessEqual:
    return Operator::LessEqual;
  case Punctuator::Greater:
    return Operator::Greater;
  case Punctuator::GreaterEqual:
    return Operator::GreaterEqual;
  default:
    return Operator::None;
  }
}

bool IsAssignmentPunctuator(Punctuator _punctuator) noexcept
{
  switch (_punctuator)
  {
  case Punctuator::Equal:
  case Punctuator::StarEqual:
  case Punctuator::SlashEqual:
  case Punctuator::PercentEqual:
  case Punctuator::PlusEqual:
  case Punctuator::MinusEqual:
  case Punctuator::LessLessEqual:
  case Punctuator::GreaterGreaterEqual:
  case Punctuator::AmpersandEqual:
  case Punctuator::CaretEqual:
  case Punctuator::BarEqual:
    return true;
  default:
    return false;
  }
}

/// Whether `_punctuator` begins a unary operator (C23 6.5.4).
bool IsUnaryPunctuator(Punctuator _punctuator) noexcept
{
  switch (_punctuator)
  {
  case Punctuator::PlusPlus:
  case Punctuator::MinusMinus:
  case Punctuator::Ampersand:
  case Punctuator::Star:
  case Punctuator::Plus:
  case Punctuator::Minus:
  case Punctuator::Tilde:
  case Punctuator::Exclamation:
    return true;
  default:
    return false;
  }
}

/// Whether `_token` begins a postfix operator (C23 6.5.3).
bool IsPostfixStart(const Token& _token) noexcept
{
  if (_token.kind != TokenKind::Punctuator)
  {
    return false;
  }
  switch (_token.punctuator)
  {
  case Punctuator::LeftBracket:
  case Punctuator::LeftParenthesis:
  case Punctuator::Dot:
  case Punctuator::Arrow:
  case Punctuator::PlusPlus:
  case Punctuator::MinusMinus:
    return true;
  default:
    return false;
  }
}

} // namespace

// ---- small builders --------------------------------------------------------------------------------------------------

ExprId ParserState::MakeInteger(std::uint64_t _value, TypeId _type, const Place& _place)
{
  Expr expr;
  expr.kind = ExprKind::Integer;
  expr.type = _type;
  expr.value = T().IsInteger(_type) ? NormalizeInteger(T(), _value, _type) : _value;
  expr.place = _place;
  return NewExpr(expr);
}

ExprId ParserState::MakeFloating(std::uint64_t _bits, TypeId _type, const Place& _place)
{
  Expr expr;
  expr.kind = ExprKind::Floating;
  expr.type = _type;
  expr.value = _bits;
  expr.place = _place;
  return NewExpr(expr);
}

ExprId ParserState::MakeUnary(ExprKind _kind, TypeId _type, ExprId _first, const Place& _place)
{
  Expr expr;
  expr.kind = _kind;
  expr.type = _type;
  expr.first = _first;
  expr.place = _place;
  return NewExpr(expr);
}

ExprId ParserState::ConvertTo(ExprId _value, TypeId _type)
{
  if (E(_value).type == _type)
  {
    return _value;
  }
  return MakeUnary(ExprKind::Convert, _type, _value, E(_value).place);
}

bool ParserState::IsNullPointerConstant(ExprId _value) const noexcept
{
  const Expr& expr = E(_value);
  if (expr.type == NO_TYPE)
  {
    return false;
  }
  if (T().KindOf(expr.type) == TypeKind::Nullptr)
  {
    return true;
  }
  std::uint64_t value = 0;
  if (T().IsInteger(expr.type))
  {
    return EvaluateInteger(m_program, _value, value) == ConstantStatus::Constant && value == 0;
  }
  if (expr.kind == ExprKind::Convert && T().IsPointer(expr.type))
  {
    const Type& target = T().Get(T().Get(expr.type).target);
    if (target.kind == TypeKind::Void && target.qualifiers == 0 && E(expr.first).type != NO_TYPE && T().IsInteger(E(expr.first).type))
    {
      return EvaluateInteger(m_program, expr.first, value) == ConstantStatus::Constant && value == 0;
    }
  }
  return false;
}

bool ParserState::ArePointeesCompatible(TypeId _left, TypeId _right)
{
  return T().AreCompatible(StripQualifiers(T().Get(_left).target), StripQualifiers(T().Get(_right).target));
}

bool ParserState::IsPointerAssignable(TypeId _left, TypeId _right)
{
  const TypeId leftTarget = T().Get(_left).target;
  const TypeId rightTarget = T().Get(_right).target;
  if ((EffectiveQualifiers(rightTarget) & static_cast<std::uint8_t>(~EffectiveQualifiers(leftTarget))) != 0)
  {
    return false;
  }
  const bool leftIsVoid = T().IsVoid(leftTarget);
  const bool rightIsVoid = T().IsVoid(rightTarget);
  if (leftIsVoid || rightIsVoid)
  {
    const TypeId other = leftIsVoid ? rightTarget : leftTarget;
    return T().KindOf(other) != TypeKind::Function;
  }
  return ArePointeesCompatible(_left, _right);
}

Result<void> ParserState::CheckPointeeComplete(TypeId _pointer, const Place& _place) const noexcept
{
  const TypeId target = T().Get(_pointer).target;
  if (T().IsVoid(target) || T().KindOf(target) == TypeKind::Function)
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  if (!T().IsComplete(target))
  {
    return Fault(CompileFault::IncompleteType, _place);
  }
  return {};
}

Result<void> ParserState::CheckModifiable(ExprId _lvalue, const Place& _place) const noexcept
{
  const Expr& expr = E(_lvalue);
  if (!expr.isLvalue)
  {
    return Fault(CompileFault::NotAnLvalue, _place);
  }
  if (T().KindOf(expr.type) == TypeKind::Array)
  {
    return Fault(CompileFault::NotModifiable, _place);
  }
  if (!T().IsComplete(expr.type))
  {
    return Fault(CompileFault::IncompleteType, _place);
  }
  if ((EffectiveQualifiers(expr.type) & QUALIFIER_CONST) != 0 || HasConstMember(expr.type))
  {
    return Fault(CompileFault::NotModifiable, _place);
  }
  return {};
}

bool ParserState::IsNodiscardCall(ExprId _expr) const noexcept
{
  const Expr& expr = E(_expr);
  if (expr.kind != ExprKind::Call)
  {
    return false;
  }
  const Expr& callee = E(expr.first);
  if (callee.kind == ExprKind::FunctionAddress && D(callee.decl).isNodiscard)
  {
    return true;
  }
  return T().IsRecord(expr.type) && T().RecordOf(expr.type).isNodiscard;
}

// ---- value conversions -----------------------------------------------------------------------------------------------

Result<ExprId> ParserState::Value(ExprId _raw)
{
  const Expr expr = E(_raw);
  if (IsDesignator(_raw))
  {
    return _raw;
  }
  const Type type = T().Get(expr.type);
  if (type.kind == TypeKind::Array)
  {
    return MakeUnary(ExprKind::ArrayToPointer, T().PointerTo(type.target), _raw, expr.place);
  }
  if (!expr.isLvalue && !(expr.kind == ExprKind::Member && !T().IsRecord(expr.type)))
  {
    return _raw;
  }
  if (!T().IsComplete(expr.type))
  {
    return Fault(CompileFault::IncompleteType, expr.place);
  }
  const ExprId loaded = MakeUnary(ExprKind::Load, type.unqualified, _raw, expr.place);
  // A bit-field narrower than int is promoted by its width, not its type: `unsigned u : 5` reads as an int (C23 6.3.1.1).
  const TypeId promoted = BitFieldPromoted(_raw);
  return promoted == type.unqualified ? loaded : MakeUnary(ExprKind::Convert, promoted, loaded, expr.place);
}

bool ParserState::IsBitField(ExprId _expr) const noexcept
{
  const Expr& expr = E(_expr);
  return expr.kind == ExprKind::Member && expr.bitWidth != 0;
}

TypeId ParserState::BitFieldPromoted(ExprId _lvalue) const noexcept
{
  // What an lvalue's value is promoted to, but only where a bit-field's width changes the answer: one of a type no
  // wider than int whose values all fit an int is an int, and the rest of them an unsigned int. Wider types keep theirs,
  // and so does a `_BitInt`, which is never promoted.
  const TypeId type = T().Unqualified(E(_lvalue).type);
  if (!IsBitField(_lvalue) || T().SizeOf(type) > 4 || T().IsBitInt(type))
  {
    return type;
  }
  const std::uint32_t width = E(_lvalue).bitWidth;
  const bool fitsInt = width < 32 || (width == 32 && T().IsSigned(type));
  return T().Basic(fitsInt ? TypeKind::Int : TypeKind::UnsignedInt);
}

Result<ExprId> ParserState::ConvertAssign(ExprId _value, TypeId _target, const Place& _place)
{
  const TypeId target = T().Unqualified(_target);
  const TypeId source = E(_value).type;
  if (source == target)
  {
    return _value;
  }
  const TypeKind targetKind = T().KindOf(target);
  const TypeKind sourceKind = T().KindOf(source);
  if (T().IsArithmetic(target))
  {
    if (T().IsArithmetic(source))
    {
      WarnConversion(_value, target, _place);
      return ConvertTo(_value, target);
    }
    if (targetKind == TypeKind::Bool && (sourceKind == TypeKind::Pointer || sourceKind == TypeKind::Nullptr))
    {
      return ConvertTo(_value, target);
    }
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  if (targetKind == TypeKind::Pointer)
  {
    if (IsNullPointerConstant(_value))
    {
      return ConvertTo(_value, target);
    }
    if (sourceKind == TypeKind::Pointer && IsPointerAssignable(target, source))
    {
      return ConvertTo(_value, target);
    }
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  if (T().IsRecord(target) && T().IsRecord(source) && T().AreCompatible(T().Unqualified(source), target))
  {
    return _value;
  }
  return Fault(CompileFault::IncompatibleTypes, _place);
}

Result<ExprId> ParserState::BuildCast(TypeId _type, ExprId _raw, const Place& _place)
{
  const Result<ExprId> value = Value(_raw);
  if (!value)
  {
    return value;
  }
  const TypeId target = T().Unqualified(_type);
  const TypeId source = E(*value).type;
  if (!T().IsVoid(target) && (!T().IsScalar(target) || !T().IsScalar(source)))
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  // A pointer and a floating number never convert to each other (C23 6.5.5).
  const bool targetIsAddress = T().IsPointer(target) || T().KindOf(target) == TypeKind::Nullptr;
  const bool sourceIsAddress = T().IsPointer(source) || T().KindOf(source) == TypeKind::Nullptr;
  if ((targetIsAddress && T().IsFloating(source)) || (sourceIsAddress && T().IsFloating(target)))
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  const ExprId converted = ConvertTo(*value, target);
  if (converted != *value && converted >= m_expressionBase && converted - m_expressionBase < m_expressionInfo.size())
  {
    m_expressionInfo[converted - m_expressionBase].isCast = true;
  }
  return converted;
}

// ---- operators -------------------------------------------------------------------------------------------------------

Result<ExprId> ParserState::BuildPointerAdd(ExprId _pointer, ExprId _index, bool _negate, const Place& _place)
{
  if (const Result<void> complete = CheckPointeeComplete(E(_pointer).type, _place); !complete)
  {
    return Failure(complete.error());
  }
  ExprId index = ConvertTo(_index, T().Basic(TypeKind::Long));
  if (_negate)
  {
    index = MakeUnary(ExprKind::Negate, T().Basic(TypeKind::Long), index, _place);
  }
  Expr expr;
  expr.kind = ExprKind::PointerAdd;
  expr.type = E(_pointer).type;
  expr.first = _pointer;
  expr.second = index;
  expr.place = _place;
  return NewExpr(expr);
}

Result<ExprId> ParserState::BuildDereference(ExprId _operand, const Place& _place)
{
  const Result<ExprId> value = Value(_operand);
  if (!value)
  {
    return value;
  }
  const TypeId type = E(*value).type;
  if (!T().IsPointer(type))
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  const TypeId target = T().Get(type).target;
  if (T().KindOf(target) == TypeKind::Function)
  {
    SetDesignator(*value, true);
    return *value;
  }
  if (T().IsVoid(target))
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  Expr expr;
  expr.kind = ExprKind::Dereference;
  expr.type = target;
  expr.isLvalue = true;
  expr.first = *value;
  expr.place = _place;
  return NewExpr(expr);
}

Result<ExprId> ParserState::BuildAddressOf(ExprId _operand, const Place& _place)
{
  const Expr operand = E(_operand);
  if (IsDesignator(_operand))
  {
    // `&f` is `f` as a value: a new node, which is no designator.
    Expr copy = operand;
    copy.place = _place;
    const ExprId id = NewExpr(copy);
    SetDesignator(id, false);
    return id;
  }
  if (!operand.isLvalue)
  {
    return Fault(CompileFault::NotAnLvalue, _place);
  }
  if (IsBitField(_operand))
  {
    return Fault(CompileFault::BadBitField, _place); // a bit-field has no address
  }
  ExprId root = _operand;
  while (E(root).kind == ExprKind::Member && E(E(root).first).isLvalue)
  {
    root = E(root).first;
  }
  if (E(root).kind == ExprKind::Object)
  {
    if (m_registerDecls.contains(E(root).decl))
    {
      return Fault(CompileFault::NotAnLvalue, _place);
    }
    D(E(root).decl).isAddressTaken = true;
  }
  return MakeUnary(ExprKind::AddressOf, T().PointerTo(operand.type), _operand, _place);
}

Result<ExprId> ParserState::BuildMember(ExprId _base, bool _isArrow, const Token& _name, const Place& _place)
{
  ExprId base = _base;
  if (_isArrow)
  {
    const Result<ExprId> value = Value(_base);
    if (!value)
    {
      return value;
    }
    const TypeId pointer = E(*value).type;
    if (!T().IsPointer(pointer) || !T().IsRecord(T().Get(pointer).target))
    {
      return Fault(CompileFault::BadMember, _place);
    }
    const Result<ExprId> dereference = BuildDereference(*value, _place);
    if (!dereference)
    {
      return dereference;
    }
    base = *dereference;
  }
  const TypeId recordType = E(base).type;
  if (!T().IsRecord(recordType))
  {
    return Fault(CompileFault::BadMember, _place);
  }
  const Record& record = T().RecordOf(recordType);
  if (!record.isComplete)
  {
    return Fault(CompileFault::IncompleteType, _place);
  }
  // The member, found through any anonymous members it is in: each step of the path is one Member node.
  std::vector<Member> path;
  if (!FindMemberPath(record.members, _name.text, path))
  {
    return Fault(CompileFault::BadMember, _name.place);
  }
  std::uint8_t qualifiers = T().Get(recordType).qualifiers;
  for (const Member& member : path)
  {
    Expr expr;
    expr.kind = ExprKind::Member;
    expr.type = T().Qualified(member.type, qualifiers);
    expr.isLvalue = E(base).isLvalue;
    expr.first = base;
    expr.value = member.offsetBytes;
    expr.bitOffset = static_cast<std::uint8_t>(member.bitOffset);
    expr.bitWidth = static_cast<std::uint8_t>(member.isBitField ? member.bitWidth : 0);
    expr.place = _place;
    base = NewExpr(expr);
    qualifiers = T().Get(E(base).type).qualifiers;
  }
  return base;
}

bool ParserState::FindMemberPath(const std::vector<Member>& _members, std::string_view _name, std::vector<Member>& _path) const
{
  // A record nests no deeper than the parser does, so this recursion is bounded by NESTING_DEPTH_MAX.
  for (const Member& member : _members)
  {
    if (!member.name.empty() && member.name == _name)
    {
      _path.push_back(member);
      return true;
    }
    if (member.name.empty() && T().IsRecord(member.type))
    {
      _path.push_back(member);
      if (FindMemberPath(T().RecordOf(member.type).members, _name, _path))
      {
        return true;
      }
      _path.pop_back();
    }
  }
  return false;
}

Result<ExprId> ParserState::BuildCall(ExprId _callee, const std::vector<ExprId>& _arguments, const Place& _place)
{
  const Result<ExprId> callee = Value(_callee);
  if (!callee)
  {
    return callee;
  }
  const TypeId pointer = E(*callee).type;
  if (!T().IsPointer(pointer) || T().KindOf(T().Get(pointer).target) != TypeKind::Function)
  {
    return Fault(CompileFault::BadCall, _place);
  }
  const TypeId function = T().Get(pointer).target;
  const Signature signature = T().SignatureOf(function);
  const bool countFits =
    signature.isVariadic ? _arguments.size() >= signature.parameters.size() : _arguments.size() == signature.parameters.size();
  if (!countFits)
  {
    return Fault(CompileFault::BadCall, _place);
  }
  std::vector<ExprId> converted;
  converted.reserve(_arguments.size());
  for (std::size_t index = signature.parameters.size(); index < _arguments.size(); ++index)
  {
    // A further argument has the default argument promotions (C23 6.5.3.3): an integer narrower than int becomes an
    // int, a float a double, and an array or a function has already become a pointer.
    const TypeId type = E(_arguments[index]).type;
    if (T().IsVoid(type) || !(T().IsScalar(type) || T().IsRecord(type)))
    {
      return Fault(CompileFault::IncompatibleTypes, E(_arguments[index]).place);
    }
  }
  for (std::size_t index = 0; index < _arguments.size(); ++index)
  {
    if (index >= signature.parameters.size())
    {
      const TypeId type = E(_arguments[index]).type;
      if (T().IsInteger(type))
      {
        converted.push_back(ConvertTo(_arguments[index], T().Promoted(type)));
      }
      else if (T().KindOf(type) == TypeKind::Float)
      {
        converted.push_back(ConvertTo(_arguments[index], T().Basic(TypeKind::Double)));
      }
      else
      {
        converted.push_back(_arguments[index]);
      }
      continue;
    }
    const Result<ExprId> argument = ConvertAssign(_arguments[index], signature.parameters[index], E(_arguments[index]).place);
    if (!argument)
    {
      return argument;
    }
    converted.push_back(*argument);
  }
  Expr expr;
  expr.kind = ExprKind::Call;
  expr.type = T().Unqualified(T().Get(function).target);
  expr.first = *callee;
  expr.place = _place;
  expr.argumentFirst = static_cast<std::uint32_t>(m_program.arguments.size());
  expr.argumentCount = static_cast<std::uint32_t>(converted.size());
  m_program.arguments.insert(m_program.arguments.end(), converted.begin(), converted.end());
  return NewExpr(expr);
}

Result<ExprId> ParserState::BuildIncrement(ExprKind _kind, ExprId _operand, const Place& _place)
{
  if (const Result<void> modifiable = CheckModifiable(_operand, _place); !modifiable)
  {
    return Failure(modifiable.error());
  }
  const TypeId type = T().Unqualified(E(_operand).type);
  if (T().IsPointer(type))
  {
    if (const Result<void> complete = CheckPointeeComplete(type, _place); !complete)
    {
      return Failure(complete.error());
    }
  }
  else if (!T().IsArithmetic(type))
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  return MakeUnary(_kind, type, _operand, _place);
}

Result<ExprId> ParserState::BuildComparison(Operator _operator, ExprId _left, ExprId _right, const Place& _place)
{
  const TypeId leftType = E(_left).type;
  const TypeId rightType = E(_right).type;
  const bool isEquality = _operator == Operator::Equal || _operator == Operator::NotEqual;
  TypeId operand = NO_TYPE;
  if (T().IsArithmetic(leftType) && T().IsArithmetic(rightType))
  {
    operand = T().CommonArithmetic(leftType, rightType);
    WarnSignedComparison(_left, _right, _place);
  }
  else
  {
    const bool leftIsPointer = T().IsPointer(leftType);
    const bool rightIsPointer = T().IsPointer(rightType);
    const bool leftIsNull = IsNullPointerConstant(_left);
    const bool rightIsNull = IsNullPointerConstant(_right);
    if (leftIsPointer && rightIsPointer)
    {
      const TypeId leftTarget = T().Get(leftType).target;
      const TypeId rightTarget = T().Get(rightType).target;
      const bool leftIsFunction = T().KindOf(leftTarget) == TypeKind::Function;
      const bool rightIsFunction = T().KindOf(rightTarget) == TypeKind::Function;
      if (leftIsFunction || rightIsFunction)
      {
        if (!isEquality || !ArePointeesCompatible(leftType, rightType))
        {
          return Fault(CompileFault::IncompatibleTypes, _place);
        }
        operand = leftType;
      }
      else if (T().IsVoid(leftTarget) || T().IsVoid(rightTarget))
      {
        operand = T().IsVoid(leftTarget) ? leftType : rightType;
      }
      else if (ArePointeesCompatible(leftType, rightType))
      {
        operand = leftType;
      }
      else
      {
        return Fault(CompileFault::IncompatibleTypes, _place);
      }
    }
    else if (isEquality && leftIsPointer && rightIsNull)
    {
      operand = leftType;
    }
    else if (isEquality && rightIsPointer && leftIsNull)
    {
      operand = rightType;
    }
    else if (isEquality && leftIsNull && rightIsNull)
    {
      operand = T().PointerTo(T().Basic(TypeKind::Void));
    }
    else
    {
      return Fault(CompileFault::IncompatibleTypes, _place);
    }
  }
  Expr expr;
  expr.kind = ExprKind::Binary;
  expr.op = _operator;
  expr.type = T().Basic(TypeKind::Int);
  expr.first = ConvertTo(_left, operand);
  expr.second = ConvertTo(_right, operand);
  expr.place = _place;
  return NewExpr(expr);
}

Result<ExprId> ParserState::BuildBinary(Punctuator _operator, ExprId _rawLeft, ExprId _rawRight, const Place& _place)
{
  const Result<ExprId> leftValue = Value(_rawLeft);
  if (!leftValue)
  {
    return leftValue;
  }
  const Result<ExprId> rightValue = Value(_rawRight);
  if (!rightValue)
  {
    return rightValue;
  }
  const ExprId left = *leftValue;
  const ExprId right = *rightValue;
  const TypeId leftType = E(left).type;
  const TypeId rightType = E(right).type;
  const bool leftIsInteger = T().IsInteger(leftType);
  const bool rightIsInteger = T().IsInteger(rightType);
  const bool bothArithmetic = T().IsArithmetic(leftType) && T().IsArithmetic(rightType);
  const Failure incompatible = Fault(CompileFault::IncompatibleTypes, _place);
  const Operator op = OperatorOf(_operator);

  auto arithmetic = [&]() -> Result<ExprId>
  {
    const TypeId common = T().CommonArithmetic(leftType, rightType);
    Expr expr;
    expr.kind = ExprKind::Binary;
    expr.op = op;
    expr.type = common;
    expr.first = ConvertTo(left, common);
    expr.second = ConvertTo(right, common);
    expr.place = _place;
    return NewExpr(expr);
  };

  switch (_operator)
  {
  case Punctuator::AmpersandAmpersand:
  case Punctuator::BarBar:
  {
    if (!T().IsScalar(leftType) || !T().IsScalar(rightType))
    {
      return incompatible;
    }
    Expr expr;
    expr.kind = _operator == Punctuator::AmpersandAmpersand ? ExprKind::LogicalAnd : ExprKind::LogicalOr;
    expr.type = T().Basic(TypeKind::Int);
    expr.first = left;
    expr.second = right;
    expr.place = _place;
    return NewExpr(expr);
  }
  case Punctuator::EqualEqual:
  case Punctuator::ExclamationEqual:
  case Punctuator::Less:
  case Punctuator::Greater:
  case Punctuator::LessEqual:
  case Punctuator::GreaterEqual:
    return BuildComparison(op, left, right, _place);
  case Punctuator::LessLess:
  case Punctuator::GreaterGreater:
  {
    if (!leftIsInteger || !rightIsInteger)
    {
      return incompatible;
    }
    const TypeId promoted = T().Promoted(leftType);
    Expr expr;
    expr.kind = ExprKind::Binary;
    expr.op = op;
    expr.type = promoted;
    expr.first = ConvertTo(left, promoted);
    expr.second = ConvertTo(right, promoted);
    expr.place = _place;
    return NewExpr(expr);
  }
  case Punctuator::Plus:
    if (bothArithmetic)
    {
      return arithmetic();
    }
    if (T().IsPointer(leftType) && rightIsInteger)
    {
      return BuildPointerAdd(left, right, false, _place);
    }
    if (leftIsInteger && T().IsPointer(rightType))
    {
      return BuildPointerAdd(right, left, false, _place);
    }
    return incompatible;
  case Punctuator::Minus:
    if (bothArithmetic)
    {
      return arithmetic();
    }
    if (T().IsPointer(leftType) && rightIsInteger)
    {
      return BuildPointerAdd(left, right, true, _place);
    }
    if (T().IsPointer(leftType) && T().IsPointer(rightType))
    {
      if (const Result<void> complete = CheckPointeeComplete(leftType, _place); !complete)
      {
        return Failure(complete.error());
      }
      if (!ArePointeesCompatible(leftType, rightType))
      {
        return incompatible;
      }
      Expr expr;
      expr.kind = ExprKind::PointerDifference;
      expr.type = T().Basic(TypeKind::Long);
      expr.first = left;
      expr.second = right;
      expr.place = _place;
      return NewExpr(expr);
    }
    return incompatible;
  case Punctuator::Star:
  case Punctuator::Slash:
    if (!bothArithmetic)
    {
      return incompatible;
    }
    return arithmetic();
  default:
    // `%`, `&`, `|` and `^` take integers only.
    if (!leftIsInteger || !rightIsInteger)
    {
      return incompatible;
    }
    return arithmetic();
  }
}

Result<ExprId> ParserState::BuildAssignment(Punctuator _operator, ExprId _left, ExprId _right, const Place& _place)
{
  if (const Result<void> modifiable = CheckModifiable(_left, _place); !modifiable)
  {
    return Failure(modifiable.error());
  }
  const Result<ExprId> rightValue = Value(_right);
  if (!rightValue)
  {
    return rightValue;
  }
  const TypeId leftType = T().Unqualified(E(_left).type);
  const TypeId rightType = E(*rightValue).type;
  Expr expr;
  expr.type = leftType;
  expr.first = _left;
  expr.place = _place;
  if (_operator == Punctuator::Equal)
  {
    const Result<ExprId> converted = ConvertAssign(*rightValue, leftType, _place);
    if (!converted)
    {
      return converted;
    }
    expr.kind = ExprKind::Assign;
    expr.second = *converted;
    return NewExpr(expr);
  }
  const Operator op = OperatorOf(_operator);
  expr.kind = ExprKind::CompoundAssign;
  expr.op = op;
  if (T().IsPointer(leftType) && (op == Operator::Add || op == Operator::Subtract) && T().IsInteger(rightType))
  {
    if (const Result<void> complete = CheckPointeeComplete(leftType, _place); !complete)
    {
      return Failure(complete.error());
    }
    expr.operationType = leftType;
    expr.second = ConvertTo(*rightValue, T().Basic(TypeKind::Long));
    return NewExpr(expr);
  }
  const bool takesFloating = op == Operator::Add || op == Operator::Subtract || op == Operator::Multiply || op == Operator::Divide;
  const bool fits =
    takesFloating ? T().IsArithmetic(leftType) && T().IsArithmetic(rightType) : T().IsInteger(leftType) && T().IsInteger(rightType);
  if (!fits)
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  const TypeId leftOperand = BitFieldPromoted(_left);
  expr.operationType =
    (op == Operator::ShiftLeft || op == Operator::ShiftRight) ? T().Promoted(leftOperand) : T().CommonArithmetic(leftOperand, rightType);
  expr.second = ConvertTo(*rightValue, expr.operationType);
  return NewExpr(expr);
}

Result<ExprId> ParserState::BuildConditional(ExprId _condition, ExprId _second, ExprId _third, const Place& _place)
{
  const Result<ExprId> condition = Value(_condition);
  const Result<ExprId> second = condition ? Value(_second) : condition;
  const Result<ExprId> third = second ? Value(_third) : second;
  if (!third)
  {
    return third;
  }
  if (!T().IsScalar(E(*condition).type))
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  const TypeId secondType = E(*second).type;
  const TypeId thirdType = E(*third).type;
  TypeId type = NO_TYPE;
  if (T().IsArithmetic(secondType) && T().IsArithmetic(thirdType))
  {
    type = T().CommonArithmetic(secondType, thirdType);
  }
  else if (T().IsRecord(secondType) && T().IsRecord(thirdType))
  {
    if (!T().AreCompatible(T().Unqualified(secondType), T().Unqualified(thirdType)))
    {
      return Fault(CompileFault::IncompatibleTypes, _place);
    }
    type = T().Unqualified(secondType);
  }
  else if (T().IsVoid(secondType) && T().IsVoid(thirdType))
  {
    type = T().Basic(TypeKind::Void);
  }
  else
  {
    const bool secondIsPointer = T().IsPointer(secondType);
    const bool thirdIsPointer = T().IsPointer(thirdType);
    if (secondIsPointer && thirdIsPointer)
    {
      const TypeId secondTarget = T().Get(secondType).target;
      const TypeId thirdTarget = T().Get(thirdType).target;
      const std::uint8_t qualifiers = EffectiveQualifiers(secondTarget) | EffectiveQualifiers(thirdTarget);
      if (T().KindOf(secondTarget) == TypeKind::Function || T().KindOf(thirdTarget) == TypeKind::Function)
      {
        if (!ArePointeesCompatible(secondType, thirdType))
        {
          return Fault(CompileFault::IncompatibleTypes, _place);
        }
        type = secondType;
      }
      else if (T().IsVoid(secondTarget) || T().IsVoid(thirdTarget))
      {
        type = T().PointerTo(T().Qualified(T().Basic(TypeKind::Void), qualifiers));
      }
      else if (ArePointeesCompatible(secondType, thirdType))
      {
        type = T().PointerTo(T().Qualified(StripQualifiers(secondTarget), qualifiers));
      }
      else
      {
        return Fault(CompileFault::IncompatibleTypes, _place);
      }
    }
    else if ((secondIsPointer && IsNullPointerConstant(*third)) ||
             (T().KindOf(secondType) == TypeKind::Nullptr && T().KindOf(thirdType) == TypeKind::Nullptr))
    {
      type = secondType; // a nullptr_t is no pointer, so the two cases are apart from the one below
    }
    else if (thirdIsPointer && IsNullPointerConstant(*second))
    {
      type = thirdType;
    }
    else
    {
      return Fault(CompileFault::IncompatibleTypes, _place);
    }
  }
  Expr expr;
  expr.kind = ExprKind::Conditional;
  expr.type = type;
  expr.first = *condition;
  expr.second = ConvertTo(*second, type);
  expr.third = ConvertTo(*third, type);
  expr.place = _place;
  return NewExpr(expr);
}

// ---- the grammar -----------------------------------------------------------------------------------------------------

Result<ExprId> ParserState::ParseExpression()
{
  // This function and the four below it are on the stack once for each level of nesting, so each holds its recursion
  // and nothing else: what an operator builds is in the function named for it (ADR-012, the nesting ceiling).
  const Result<ExprId> first = ParseAssignment();
  if (!first || !IsPunct(Punctuator::Comma))
  {
    return first;
  }
  return ParseCommaOperators(*first);
}

Result<ExprId> ParserState::ParseCommaOperators(ExprId _first)
{
  Result<ExprId> first = _first;
  while (IsPunct(Punctuator::Comma))
  {
    const Place place = Take().place;
    const Result<ExprId> left = Value(*first);
    if (!left)
    {
      return left;
    }
    const Result<ExprId> rightRaw = ParseAssignment();
    if (!rightRaw)
    {
      return rightRaw;
    }
    const Result<ExprId> right = Value(*rightRaw);
    if (!right)
    {
      return right;
    }
    Expr expr;
    expr.kind = ExprKind::Comma;
    expr.type = E(*right).type;
    expr.first = *left;
    expr.second = *right;
    expr.place = place;
    first = NewExpr(expr);
    if (const Result<void> height = CheckHeight(place); !height)
    {
      return Failure(height.error());
    }
  }
  return first;
}

Result<ExprId> ParserState::ParseAssignment()
{
  const Result<ExprId> left = ParseConditional();
  if (!left || Peek().kind != TokenKind::Punctuator || !IsAssignmentPunctuator(Peek().punctuator))
  {
    return left;
  }
  return ParseAssignmentOperator(*left);
}

Result<ExprId> ParserState::ParseAssignmentOperator(ExprId _left)
{
  const Token& token = Peek();
  const Punctuator punctuator = token.punctuator;
  const Place place = Take().place;
  if (const Result<void> nesting = EnterNesting(place); !nesting)
  {
    return Failure(nesting.error());
  }
  const DepthScope scope(m_depth);
  const Result<ExprId> right = ParseAssignment();
  if (!right)
  {
    return right;
  }
  const Result<ExprId> built = BuildAssignment(punctuator, _left, *right, place);
  if (!built)
  {
    return built;
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return Failure(height.error());
  }
  return built;
}

Result<ExprId> ParserState::ParseConditional()
{
  const Result<ExprId> condition = ParseBinary(1);
  if (!condition || !IsPunct(Punctuator::Question))
  {
    return condition;
  }
  return ParseConditionalOperator(*condition);
}

Result<ExprId> ParserState::ParseConditionalOperator(ExprId _condition)
{
  const Place place = Take().place;
  const Result<ExprId> second = ParseExpression();
  if (!second)
  {
    return second;
  }
  if (const Result<Place> colon = Expect(Punctuator::Colon); !colon)
  {
    return Failure(colon.error());
  }
  if (const Result<void> nesting = EnterNesting(place); !nesting)
  {
    return Failure(nesting.error());
  }
  const DepthScope scope(m_depth);
  const Result<ExprId> third = ParseConditional();
  if (!third)
  {
    return third;
  }
  const Result<ExprId> built = BuildConditional(_condition, *second, *third, place);
  if (!built)
  {
    return built;
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return Failure(height.error());
  }
  return built;
}

Result<ExprId> ParserState::ParseBinary(int _minimumPrecedence)
{
  // _minimumPrecedence is at least 1, and an operator that is not binary has precedence 0.
  Result<ExprId> left = ParseCast();
  while (left && PrecedenceOf(Peek()) >= _minimumPrecedence)
  {
    left = ParseBinaryOperator(*left);
  }
  return left;
}

Result<ExprId> ParserState::ParseBinaryOperator(ExprId _left)
{
  const int precedence = PrecedenceOf(Peek());
  const Punctuator punctuator = Peek().punctuator;
  const Place place = Take().place;
  const Result<ExprId> right = ParseBinary(precedence + 1);
  if (!right)
  {
    return right;
  }
  const Result<ExprId> built = BuildBinary(punctuator, _left, *right, place);
  if (!built)
  {
    return built;
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return Failure(height.error());
  }
  return built;
}

Result<ExprId> ParserState::ParseCast()
{
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return Failure(nesting.error());
  }
  const DepthScope scope(m_depth);
  if (IsPunct(Punctuator::LeftParenthesis) && StartsTypeName(1))
  {
    return ParseCastOperator();
  }
  return ParseUnary();
}

Result<ExprId> ParserState::ParseCastOperator()
{
  const Place open = Take().place;
  const std::size_t pendingBase = m_pendingSizes.size();
  const Result<TypeId> type = ParseTypeName();
  if (!type)
  {
    return Failure(type.error());
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (IsPunct(Punctuator::LeftBrace))
  {
    // A compound literal is a postfix expression, and what follows it applies to it.
    Result<ExprId> literal = ParseCompoundLiteral(*type, open);
    while (literal && IsPostfixStart(Peek()))
    {
      literal = ParsePostfixOperator(*literal);
    }
    return literal;
  }
  const Result<ExprId> operand = ParseCast();
  if (!operand)
  {
    return operand;
  }
  const Result<ExprId> cast = BuildCast(*type, *operand, open);
  // The counts of the type's variable length arrays are saved where the cast is reached, before its operand is read.
  return cast ? Result<ExprId>(WithSizes(pendingBase, *cast)) : cast;
}

Result<ExprId> ParserState::ParseUnary()
{
  // This frame is on the stack once for each level of nesting, so it holds the recursion and nothing else: what an
  // operator builds is BuildUnaryOperator's (ADR-012, the nesting ceiling).
  const Token& token = Peek();
  if (token.kind == TokenKind::Identifier)
  {
    if (token.text == "sizeof")
    {
      return ParseSizeof();
    }
    if (token.text == "alignof" || token.text == "_Alignof")
    {
      return ParseAlignof();
    }
    if (token.text == "__nc_va_arg")
    {
      return ParseVaArg();
    }
    return ParsePostfix();
  }
  if (token.kind != TokenKind::Punctuator || !IsUnaryPunctuator(token.punctuator))
  {
    return ParsePostfix();
  }
  const Punctuator punctuator = token.punctuator;
  const Place place = Take().place;
  if (punctuator == Punctuator::PlusPlus || punctuator == Punctuator::MinusMinus)
  {
    if (const Result<void> nesting = EnterNesting(place); !nesting)
    {
      return Failure(nesting.error());
    }
    const DepthScope scope(m_depth);
    const Result<ExprId> operand = ParseUnary();
    if (!operand)
    {
      return operand;
    }
    return BuildIncrement(punctuator == Punctuator::PlusPlus ? ExprKind::PreIncrement : ExprKind::PreDecrement, *operand, place);
  }
  const Result<ExprId> operand = ParseCast();
  if (!operand)
  {
    return operand;
  }
  return BuildUnaryOperator(punctuator, *operand, place);
}

Result<ExprId> ParserState::BuildUnaryOperator(Punctuator _punctuator, ExprId _operand, const Place& _place)
{
  if (_punctuator == Punctuator::Ampersand)
  {
    return BuildAddressOf(_operand, _place);
  }
  if (_punctuator == Punctuator::Star)
  {
    return BuildDereference(_operand, _place);
  }
  const Result<ExprId> value = Value(_operand);
  if (!value)
  {
    return value;
  }
  const TypeId type = E(*value).type;
  if (_punctuator == Punctuator::Exclamation)
  {
    if (!T().IsScalar(type))
    {
      return Fault(CompileFault::IncompatibleTypes, _place);
    }
    return MakeUnary(ExprKind::LogicalNot, T().Basic(TypeKind::Int), *value, _place);
  }
  // `+` and `-` take any arithmetic type, `~` an integer only.
  const bool fits = _punctuator == Punctuator::Tilde ? T().IsInteger(type) : T().IsArithmetic(type);
  if (!fits)
  {
    return Fault(CompileFault::IncompatibleTypes, _place);
  }
  const TypeId promoted = T().Promoted(type);
  const ExprId converted = ConvertTo(*value, promoted);
  if (_punctuator == Punctuator::Plus)
  {
    return converted;
  }
  return MakeUnary(_punctuator == Punctuator::Minus ? ExprKind::Negate : ExprKind::BitNot, promoted, converted, _place);
}

Result<ExprId> ParserState::ParseVaArg()
{
  // `__nc_va_arg(list, type)`, which stdarg.h's `va_arg` becomes. The list is a modifiable lvalue of pointer type: the
  // value of `__nc_va_start()`, or a copy of it, moved on by each read.
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ExprId> list = ParseAssignment();
  if (!list)
  {
    return list;
  }
  if (const Result<void> modifiable = CheckModifiable(*list, E(*list).place); !modifiable)
  {
    return Failure(modifiable.error());
  }
  if (!T().IsPointer(E(*list).type))
  {
    return Fault(CompileFault::IncompatibleTypes, E(*list).place);
  }
  if (const Result<Place> comma = Expect(Punctuator::Comma); !comma)
  {
    return Failure(comma.error());
  }
  const std::size_t pendingBase = m_pendingSizes.size();
  const Result<TypeId> type = ParseTypeName();
  if (!type)
  {
    return Failure(type.error());
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  const TypeId unqualified = T().Unqualified(*type);
  if (!(T().IsScalar(unqualified) || T().IsRecord(unqualified)) || !T().IsComplete(unqualified))
  {
    return Fault(CompileFault::IncompatibleTypes, place);
  }
  // A float is never among the further arguments: it was passed as a double, which is the type to read (C23 7.16.1.1).
  if (T().KindOf(unqualified) == TypeKind::Float)
  {
    return Fault(CompileFault::IncompatibleTypes, place);
  }
  Expr expr;
  expr.kind = ExprKind::VaArg;
  expr.type = unqualified;
  expr.first = *list;
  expr.place = place;
  return WithSizes(pendingBase, NewExpr(expr));
}

Result<ExprId> ParserState::ParseSizeof()
{
  const Place place = Take().place;
  const std::size_t pendingBase = m_pendingSizes.size();
  ExprId operandExpr = NO_NODE; // the operand of `sizeof expr`, which a variable length array type makes it evaluate
  TypeId type = NO_TYPE;
  if (IsPunct(Punctuator::LeftParenthesis) && StartsTypeName(1))
  {
    Take();
    const Result<TypeId> named = ParseTypeName();
    if (!named)
    {
      return Failure(named.error());
    }
    if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
    {
      return Failure(close.error());
    }
    type = *named;
    if (IsPunct(Punctuator::LeftBrace))
    {
      // `sizeof (T){...}` is the size of a compound literal, which may complete an array's count or be followed by a
      // postfix operator.
      Result<ExprId> literal = ParseCompoundLiteral(*named, place);
      while (literal && IsPostfixStart(Peek()))
      {
        literal = ParsePostfixOperator(*literal);
      }
      if (!literal)
      {
        return literal;
      }
      type = E(*literal).type;
    }
  }
  else
  {
    if (const Result<void> nesting = EnterNesting(place); !nesting)
    {
      return Failure(nesting.error());
    }
    const DepthScope scope(m_depth);
    const Result<ExprId> operand = ParseUnary();
    if (!operand)
    {
      return operand;
    }
    if (IsDesignator(*operand))
    {
      return Fault(CompileFault::IncompatibleTypes, place);
    }
    if (IsBitField(*operand))
    {
      return Fault(CompileFault::BadBitField, place);
    }
    type = E(*operand).type;
    operandExpr = *operand;
  }
  if (T().KindOf(type) == TypeKind::Function)
  {
    return Fault(CompileFault::IncompatibleTypes, place);
  }
  if (!T().IsComplete(type))
  {
    return Fault(CompileFault::IncompleteType, place);
  }
  if (!T().IsVariableLength(type))
  {
    // A constant: what a type name holds of counts is not evaluated (C23 6.5.4.4).
    static_cast<void>(TakeSizes(pendingBase));
    return MakeInteger(T().SizeOf(type), T().Basic(TypeKind::UnsignedLong), place);
  }
  // A variable length array type: its size is the counts its hidden locals hold, and an operand is evaluated first, as
  // `sizeof *p++` moves `p`. An lvalue asked for as a value is only its address, which is all there is to evaluate.
  Expr size;
  size.kind = ExprKind::VariableSize;
  size.type = T().Basic(TypeKind::UnsignedLong);
  size.operationType = type;
  size.place = place;
  ExprId result = NewExpr(size);
  if (operandExpr != NO_NODE)
  {
    Expr comma;
    comma.kind = ExprKind::Comma;
    comma.type = size.type;
    comma.first = operandExpr;
    comma.second = result;
    comma.place = place;
    result = NewExpr(comma);
  }
  return WithSizes(pendingBase, result);
}

Result<ExprId> ParserState::ParseAlignof()
{
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  if (!StartsTypeName())
  {
    return FaultHere(CompileFault::ExpectedToken);
  }
  const std::size_t pendingBase = m_pendingSizes.size();
  const Result<TypeId> type = ParseTypeName();
  if (!type)
  {
    return Failure(type.error());
  }
  static_cast<void>(TakeSizes(pendingBase)); // its operand is not evaluated
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (T().KindOf(*type) == TypeKind::Function)
  {
    return Fault(CompileFault::IncompatibleTypes, place);
  }
  if (!T().IsComplete(*type))
  {
    return Fault(CompileFault::IncompleteType, place);
  }
  return MakeInteger(T().AlignOf(*type), T().Basic(TypeKind::UnsignedLong), place);
}

Result<ExprId> ParserState::ParseImport()
{
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Place typePlace = Peek().place;
  const Result<TypeId> type = ParseTypeName();
  if (!type)
  {
    return Failure(type.error());
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (!T().IsRecord(*type) || !T().RecordOf(*type).interfaceMarker.isInterface)
  {
    return Fault(CompileFault::BadInterface, typePlace);
  }
  Expr expr;
  expr.kind = ExprKind::ImportHandle;
  expr.type = T().PointerTo(T().Unqualified(*type));
  expr.operationType = T().Unqualified(*type);
  expr.place = place;
  return NewExpr(expr);
}

Result<ExprId> ParserState::ParseAttempt(PCode::CallAttempt _attempt)
{
  // `__nc_retry ( call )` and `__nc_look_up ( call )`, which Nc.h's `NC_RETRY` and `NC_LOOK_UP` become (ADR-047, ADR-116). It
  // is the call itself, marked, so its value and its type are the call's. Only a write across a splittable link can be
  // left with an outcome to resolve, so of anything else either could only ever be answered "nothing to retry".
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ExprId> call = ParseAssignment();
  if (!call)
  {
    return call;
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  // One call is made one way: a lookup of a retry would be neither.
  Expr& marked = m_program.expressions[*call];
  if (!IsSplittableWrite(*call) || (marked.attempt != PCode::CallAttempt::First && marked.attempt != _attempt))
  {
    return Fault(CompileFault::BadRetry, place);
  }
  marked.attempt = _attempt;
  return call;
}

bool ParserState::IsSplittableWrite(ExprId _expr) const noexcept
{
  if (E(_expr).kind != ExprKind::Call || E(E(_expr).first).kind != ExprKind::FunctionAddress)
  {
    return false;
  }
  const Decl& operation = D(E(E(_expr).first).decl);
  if (!operation.operation.isOperation || operation.operation.kind != PCode::OperationKind::Write)
  {
    return false;
  }
  const std::vector<TypeId>& parameters = T().SignatureOf(operation.type).parameters;
  if (parameters.empty() || !T().IsPointer(T().Unqualified(parameters.front())))
  {
    return false;
  }
  const TypeId handle = T().Get(T().Unqualified(parameters.front())).target;
  return T().IsRecord(handle) && T().RecordOf(handle).interfaceMarker.linkKind == PCode::LinkKind::Splittable;
}

Result<ExprId> ParserState::ParseGeneric()
{
  // `_Generic ( expression , type : expression , ... )` (C23 6.5.2.1). The controlling expression is never evaluated;
  // its type, as a value without qualifiers, chooses the association whose type is compatible, or `default`. The
  // chosen expression is the result as it was written, an lvalue if it is one; the others are parsed and dropped.
  const Place place = Take().place;
  if (const Result<Place> open = Expect(Punctuator::LeftParenthesis); !open)
  {
    return Failure(open.error());
  }
  const Result<ExprId> controlling = ParseAssignment();
  if (!controlling)
  {
    return Failure(controlling.error());
  }
  const Result<ExprId> value = Value(*controlling);
  if (!value)
  {
    return Failure(value.error());
  }
  TypeId controllingType = T().Unqualified(E(*value).type);
  if (T().Get(controllingType).kind == TypeKind::Function)
  {
    controllingType = T().PointerTo(controllingType);
  }
  std::vector<TypeId> seen;
  ExprId chosen = NO_NODE;
  ExprId fallback = NO_NODE;
  bool hasDefault = false;
  if (!IsPunct(Punctuator::Comma))
  {
    return FaultHere(CompileFault::UnexpectedToken); // at least one association
  }
  while (IsPunct(Punctuator::Comma))
  {
    Take();
    const Place associationPlace = Peek().place;
    TypeId type = NO_TYPE;
    if (IsWord("default"))
    {
      if (hasDefault)
      {
        return Fault(CompileFault::DuplicateCase, associationPlace);
      }
      hasDefault = true;
      Take();
    }
    else
    {
      const Result<TypeId> named = ParseTypeName();
      if (!named)
      {
        return Failure(named.error());
      }
      type = *named;
      if (T().IsVariablyModified(type))
      {
        return Fault(CompileFault::BadArraySize, associationPlace);
      }
      if (!T().IsComplete(type) || T().Get(type).kind == TypeKind::Function)
      {
        return Fault(CompileFault::IncompatibleTypes, associationPlace);
      }
      for (const TypeId other : seen)
      {
        if (T().AreCompatible(other, type))
        {
          return Fault(CompileFault::DuplicateCase, associationPlace);
        }
      }
      seen.push_back(type);
    }
    if (const Result<Place> colon = Expect(Punctuator::Colon); !colon)
    {
      return Failure(colon.error());
    }
    const Result<ExprId> result = ParseAssignment();
    if (!result)
    {
      return Failure(result.error());
    }
    if (type == NO_TYPE)
    {
      fallback = *result;
    }
    else if (T().AreCompatible(type, controllingType))
    {
      chosen = *result;
    }
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  if (chosen == NO_NODE)
  {
    chosen = fallback;
  }
  if (chosen == NO_NODE)
  {
    return Fault(CompileFault::IncompatibleTypes, place);
  }
  return chosen;
}

Result<ExprId> ParserState::ParsePostfix()
{
  // On the stack once for each level of nesting, so it holds the recursion and nothing else (ADR-012).
  Result<ExprId> current = ParsePrimary();
  while (current && IsPostfixStart(Peek()))
  {
    current = ParsePostfixOperator(*current);
  }
  return current;
}

Result<ExprId> ParserState::ParsePostfixOperator(ExprId _operand)
{
  const Token& token = Peek();
  const Place place = token.place;
  Result<ExprId> built = Fault(CompileFault::UnexpectedToken, place);
  switch (token.punctuator)
  {
  case Punctuator::LeftBracket:
    built = ParseSubscript(_operand, place);
    break;
  case Punctuator::LeftParenthesis:
    built = ParseCallArguments(_operand, place);
    break;
  case Punctuator::Dot:
  case Punctuator::Arrow:
  {
    const bool isArrow = token.punctuator == Punctuator::Arrow;
    Take();
    if (!IsName())
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    const Token name = Take();
    built = BuildMember(_operand, isArrow, name, place);
    break;
  }
  case Punctuator::PlusPlus:
  case Punctuator::MinusMinus:
  {
    const ExprKind kind = token.punctuator == Punctuator::PlusPlus ? ExprKind::PostIncrement : ExprKind::PostDecrement;
    Take();
    built = BuildIncrement(kind, _operand, place);
    break;
  }
  default:
    break;
  }
  if (!built)
  {
    return built;
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return Failure(height.error());
  }
  return built;
}

Result<ExprId> ParserState::ParseSubscript(ExprId _base, const Place& _place)
{
  Take();
  const Result<ExprId> indexRaw = ParseExpression();
  if (!indexRaw)
  {
    return indexRaw;
  }
  if (const Result<Place> close = Expect(Punctuator::RightBracket); !close)
  {
    return Failure(close.error());
  }
  const Result<ExprId> base = Value(_base);
  if (!base)
  {
    return base;
  }
  const Result<ExprId> index = Value(*indexRaw);
  if (!index)
  {
    return index;
  }
  Result<ExprId> sum = Fault(CompileFault::IncompatibleTypes, _place);
  if (T().IsPointer(E(*base).type) && T().IsInteger(E(*index).type))
  {
    sum = BuildPointerAdd(*base, *index, false, _place);
  }
  else if (T().IsInteger(E(*base).type) && T().IsPointer(E(*index).type))
  {
    sum = BuildPointerAdd(*index, *base, false, _place);
  }
  if (!sum)
  {
    return sum;
  }
  return BuildDereference(*sum, _place);
}

Result<ExprId> ParserState::ParseCallArguments(ExprId _callee, const Place& _place)
{
  Take();
  std::vector<ExprId> arguments;
  if (!IsPunct(Punctuator::RightParenthesis))
  {
    while (true)
    {
      const Result<ExprId> raw = ParseAssignment();
      if (!raw)
      {
        return raw;
      }
      const Result<ExprId> argument = Value(*raw);
      if (!argument)
      {
        return argument;
      }
      arguments.push_back(*argument);
      if (!IsPunct(Punctuator::Comma))
      {
        break;
      }
      Take();
    }
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  return BuildCall(_callee, arguments, _place);
}

Result<ExprId> ParserState::ParseIdentifier()
{
  const Token token = Take();
  if (!m_inferredName.empty() && token.text == m_inferredName)
  {
    return Fault(CompileFault::BadInitializer, token.place); // C23 6.7.10: not in its own initializer
  }
  const DeclId id = LookupName(token.text);
  if (id == NO_NODE)
  {
    return Fault(IsPoisoned(token.text) ? CompileFault::FollowsAnError : CompileFault::UndeclaredName, token.place);
  }
  const Decl decl = D(id);
  Expr expr;
  expr.place = token.place;
  switch (decl.kind)
  {
  case DeclKind::Object:
    D(id).isUsed = true;
    expr.kind = ExprKind::Object;
    expr.type = decl.type;
    expr.isLvalue = true;
    expr.decl = id;
    return NewExpr(expr);
  case DeclKind::Function:
  {
    if (decl.isBuiltIn && !IsPunct(Punctuator::LeftParenthesis))
    {
      return Fault(CompileFault::BadBuiltIn, token.place);
    }
    expr.kind = ExprKind::FunctionAddress;
    expr.type = T().PointerTo(decl.type);
    expr.decl = id;
    const ExprId made = NewExpr(expr);
    SetDesignator(made, true);
    return made;
  }
  case DeclKind::EnumConstant:
    return MakeInteger(static_cast<std::uint64_t>(decl.value), decl.type, token.place);
  case DeclKind::Typedef:
    break;
  }
  return Fault(CompileFault::UnexpectedToken, token.place);
}

Result<std::uint32_t> ParserState::ReadStrings(Place& _place)
{
  _place = Peek().place;
  // Adjacent literals join, and take the prefix of any that has one; two different prefixes do not join (C23 6.4.5).
  const Result<TextEncoding> encoding = StringEncodingAhead();
  if (!encoding)
  {
    return Failure(encoding.error());
  }
  std::string bytes;
  while (Peek().kind == TokenKind::String)
  {
    const Token token = Take();
    if (const auto appended = AppendStringLiteral(token.text, *encoding, bytes); !appended)
    {
      return Fault(appended.error(), token.place);
    }
  }
  const std::uint32_t unitBytes = UnitBytesOf(*encoding);
  bytes.append(unitBytes, '\0');
  StringLiteral literal;
  literal.type = T().ArrayOf(T().Basic(UnitKindOf(*encoding)), bytes.size() / unitBytes);
  literal.bytes = std::move(bytes);
  literal.place = _place;
  m_program.strings.push_back(std::move(literal));
  return static_cast<std::uint32_t>(m_program.strings.size() - 1);
}

Result<TextEncoding> ParserState::StringEncodingAhead() const
{
  TextEncoding encoding = TextEncoding::Plain;
  for (std::size_t ahead = 0; Peek(ahead).kind == TokenKind::String; ++ahead)
  {
    const TextEncoding next = EncodingOf(Peek(ahead).text);
    if (next == TextEncoding::Plain || next == encoding)
    {
      continue;
    }
    if (encoding != TextEncoding::Plain)
    {
      return Fault(CompileFault::StringsDoNotJoin, Peek(ahead).place);
    }
    encoding = next;
  }
  return encoding;
}

Result<ExprId> ParserState::ParseStringLiteral()
{
  Place place;
  const Result<std::uint32_t> index = ReadStrings(place);
  if (!index)
  {
    return Failure(index.error());
  }
  Expr expr;
  expr.kind = ExprKind::String;
  expr.type = m_program.strings[*index].type;
  expr.isLvalue = true;
  expr.value = *index;
  expr.place = place;
  return NewExpr(expr);
}

Result<ExprId> ParserState::ParsePrimary()
{
  // On the stack once for each level of parentheses, so it holds the recursion and nothing else (ADR-012).
  if (!IsPunct(Punctuator::LeftParenthesis))
  {
    return ParseLeaf();
  }
  Take();
  const Result<ExprId> inner = ParseExpression();
  if (!inner)
  {
    return inner;
  }
  if (const Result<Place> close = Expect(Punctuator::RightParenthesis); !close)
  {
    return Failure(close.error());
  }
  return inner;
}

Result<ExprId> ParserState::ParseLeaf()
{
  const Token& token = Peek();
  const Place place = token.place;
  switch (token.kind)
  {
  case TokenKind::Number:
  {
    if (IsFloatingLiteral(token.text))
    {
      const auto floating = ReadFloatingLiteral(token.text);
      if (!floating)
      {
        return Fault(floating.error(), place);
      }
      Take();
      return MakeFloating(floating->bits, T().Basic(floating->kind), place);
    }
    const auto literal = ReadIntegerLiteral(token.text);
    if (!literal)
    {
      return Fault(literal.error(), place);
    }
    Take();
    if (literal->bitWidth != 0)
    {
      return MakeInteger(literal->value, T().BitIntOf(literal->bitWidth, literal->kind == TypeKind::UnsignedBitInt), place);
    }
    return MakeInteger(literal->value, T().Basic(literal->kind), place);
  }
  case TokenKind::Character:
  {
    const auto literal = ReadCharacterLiteral(token.text);
    if (!literal)
    {
      return Fault(literal.error(), place);
    }
    Take();
    return MakeInteger(literal->value, T().Basic(literal->kind), place);
  }
  case TokenKind::String:
    return ParseStringLiteral();
  case TokenKind::Punctuator:
    return Fault(CompileFault::UnexpectedToken, place);
  case TokenKind::Identifier:
  {
    if (token.text == "true" || token.text == "false")
    {
      Take();
      return MakeInteger(token.text == "true" ? 1 : 0, T().Basic(TypeKind::Bool), place);
    }
    if (token.text == "nullptr")
    {
      Take();
      return MakeInteger(0, T().Basic(TypeKind::Nullptr), place);
    }
    if (token.text == "__nc_import")
    {
      return ParseImport();
    }
    if (token.text == "__nc_retry")
    {
      return ParseAttempt(PCode::CallAttempt::Retry);
    }
    if (token.text == "__nc_look_up")
    {
      return ParseAttempt(PCode::CallAttempt::LookUp);
    }
    if (token.text == "_Generic")
    {
      return ParseGeneric();
    }
    if (IsName())
    {
      return ParseIdentifier();
    }
    return Fault(CompileFault::UnexpectedToken, place);
  }
  case TokenKind::End:
    break;
  }
  return Fault(CompileFault::UnexpectedToken, place);
}

Result<ConstantValue> ParserState::ParseConstantExpression()
{
  const Place place = Peek().place;
  const Result<ExprId> raw = ParseConditional();
  if (!raw)
  {
    return Failure(raw.error());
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
  ConstantValue constant;
  constant.type = E(*value).type;
  constant.place = place;
  if (!T().IsInteger(constant.type))
  {
    return Fault(CompileFault::NotConstant, place);
  }
  switch (EvaluateInteger(m_program, *value, constant.value))
  {
  case ConstantStatus::Constant:
    return constant;
  case ConstantStatus::DividesByZero:
    return Fault(CompileFault::ConstantDividesByZero, place);
  case ConstantStatus::NotConstant:
    break;
  }
  return Fault(CompileFault::NotConstant, place);
}

Result<ExprId> ParserState::ParseCondition()
{
  const Place place = Peek().place;
  const Result<ExprId> raw = ParseExpression();
  if (!raw)
  {
    return raw;
  }
  const Result<ExprId> value = Value(*raw);
  if (!value)
  {
    return value;
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return Failure(height.error());
  }
  if (!T().IsScalar(E(*value).type))
  {
    return Fault(CompileFault::IncompatibleTypes, place);
  }
  return value;
}

} // namespace Neuron::NccCore
