// Tools/NccCore/ParserInitializers.cpp
//
// Initializers (C23 6.7.10): brace lists with elision, strings for arrays of char, and the constants an object with
// static storage needs (6.6). What comes out is the pieces of Program.h, in the order they are written.
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>
#include <bit>
#include <cmath>

namespace Neuron::NccCore
{

namespace
{

/// Whether the value `_bits` of the arithmetic type `_from` is exactly a value of the arithmetic type `_to`, as C23
/// 6.7.1 asks of a constexpr object's initializer. A floating number that is not a number is one of every floating type.
bool ConvertsExactly(const TypeTable& _types, std::uint64_t _bits, TypeId _from, TypeId _to) noexcept
{
  const bool fromIsFloating = _types.IsFloating(_types.Unqualified(_from));
  const bool toIsFloating = _types.IsFloating(_types.Unqualified(_to));
  const bool fromIsSingle = _types.KindOf(_types.Unqualified(_from)) == TypeKind::Float;
  const bool toIsSingle = _types.KindOf(_types.Unqualified(_to)) == TypeKind::Float;
  const auto valueOf = [](std::uint64_t _value, bool _isSingle) noexcept
  { return _isSingle ? static_cast<double>(std::bit_cast<float>(static_cast<std::uint32_t>(_value))) : std::bit_cast<double>(_value); };
  if (fromIsFloating && toIsFloating)
  {
    const double source = valueOf(_bits, fromIsSingle);
    const double converted = valueOf(ConvertConstant(_types, _bits, _from, _to), toIsSingle);
    return source == converted || (std::isnan(source) && std::isnan(converted));
  }
  if (fromIsFloating)
  {
    // To an integer: a whole number inside the type's range. Every bound below is a power of two, which a double holds.
    const double source = valueOf(_bits, fromIsSingle);
    if (!std::isfinite(source) || std::trunc(source) != source)
    {
      return false;
    }
    if (_types.KindOf(_types.Unqualified(_to)) == TypeKind::Bool)
    {
      return source == 0 || source == 1;
    }
    const auto bits = static_cast<int>(_types.SizeOf(_to) * 8);
    const double limit = std::ldexp(1.0, _types.IsSigned(_to) ? bits - 1 : bits);
    const double lowest = _types.IsSigned(_to) ? -limit : 0.0;
    return source >= lowest && source < limit;
  }
  // An integer to a floating number: its magnitude without its trailing zero bits fits the significand.
  const bool isNegative = _types.IsSigned(_from) && static_cast<std::int64_t>(_bits) < 0;
  std::uint64_t magnitude = isNegative ? std::uint64_t{0} - _bits : _bits;
  if (magnitude == 0)
  {
    return true;
  }
  magnitude >>= static_cast<unsigned int>(std::countr_zero(magnitude));
  return std::bit_width(magnitude) <= (toIsSingle ? 24 : 53);
}

} // namespace

bool ParserState::IsStringArray(TypeId _type, TypeKind _unit) const noexcept
{
  // A plain or UTF-8 literal initializes an array of any character type, and a prefixed one an array of its unit's type
  // (C23 6.7.10).
  const Type& type = T().Get(_type);
  if (type.kind != TypeKind::Array)
  {
    return false;
  }
  const TypeKind element = T().KindOf(type.target);
  if (_unit == TypeKind::Char || _unit == TypeKind::UnsignedChar)
  {
    return element == TypeKind::Char || element == TypeKind::SignedChar || element == TypeKind::UnsignedChar;
  }
  return element == _unit;
}

bool ParserState::StringInitializes(TypeId _type) const
{
  if (Peek().kind != TokenKind::String)
  {
    return false;
  }
  const Result<TextEncoding> encoding = StringEncodingAhead();
  return IsStringArray(_type, encoding ? UnitKindOf(*encoding) : TypeKind::Char); // a bad join is refused as it is read
}

bool ParserState::IsAggregate(TypeId _type) const noexcept
{
  const TypeKind kind = T().KindOf(_type);
  return kind == TypeKind::Array || kind == TypeKind::Struct || kind == TypeKind::Union;
}

std::uint64_t ParserState::SubobjectCount(TypeId _type) const noexcept
{
  const Type& type = T().Get(_type);
  if (type.kind == TypeKind::Array)
  {
    return type.count;
  }
  // A union's members are all counted, though an initializer is for one of them: Advance ends a union after one.
  return T().RecordOf(_type).members.size();
}

TypeId ParserState::SubobjectType(TypeId _type, std::uint64_t _index) const noexcept
{
  const Type& type = T().Get(_type);
  if (type.kind == TypeKind::Array)
  {
    return type.target;
  }
  return T().RecordOf(_type).members[_index].type;
}

std::uint64_t ParserState::NextSubobject(TypeId _aggregate, std::uint64_t _index) const noexcept
{
  // An unnamed bit-field is no subobject an initializer is for (C23 6.7.10), so the list goes past it.
  if (!T().IsRecord(_aggregate))
  {
    return _index;
  }
  const std::vector<Member>& members = T().RecordOf(_aggregate).members;
  while (_index < members.size() && members[_index].isBitField && members[_index].name.empty())
  {
    ++_index;
  }
  return _index;
}

std::uint64_t ParserState::SubobjectOffset(TypeId _type, std::uint64_t _index) const noexcept
{
  const Type& type = T().Get(_type);
  if (type.kind == TypeKind::Array)
  {
    return _index * T().SizeOf(type.target);
  }
  return T().RecordOf(_type).members[_index].offsetBytes;
}

// ---- constants for static storage ------------------------------------------------------------------------------------

bool ParserState::IsStaticLvalue(ExprId _lvalue) const noexcept
{
  const Expr& expr = E(_lvalue);
  switch (expr.kind)
  {
  case ExprKind::Object:
    return D(expr.decl).hasStaticStorage;
  case ExprKind::String:
    return true;
  case ExprKind::Member:
    return IsStaticLvalue(expr.first);
  case ExprKind::Dereference:
    return IsAddressConstant(expr.first);
  default:
    return false;
  }
}

bool ParserState::IsAddressConstant(ExprId _value) const noexcept
{
  const Expr& expr = E(_value);
  std::uint64_t ignored = 0;
  switch (expr.kind)
  {
  case ExprKind::Integer:
    return T().IsPointer(expr.type) || T().KindOf(expr.type) == TypeKind::Nullptr;
  case ExprKind::FunctionAddress:
    return true;
  case ExprKind::AddressOf:
  case ExprKind::ArrayToPointer:
    return IsStaticLvalue(expr.first);
  case ExprKind::PointerAdd:
    return !T().IsVariableLength(T().Get(T().Unqualified(E(expr.first).type)).target) && IsAddressConstant(expr.first) &&
           EvaluateInteger(m_program, expr.second, ignored) == ConstantStatus::Constant;
  case ExprKind::Convert:
  {
    const TypeId source = E(expr.first).type;
    const bool targetIsPointer = T().IsPointer(expr.type) || T().KindOf(expr.type) == TypeKind::Nullptr;
    const bool targetIsWide = T().IsInteger(expr.type) && T().SizeOf(expr.type) == 8;
    if (T().IsPointer(source) || T().KindOf(source) == TypeKind::Nullptr)
    {
      return (targetIsPointer || targetIsWide) && IsAddressConstant(expr.first);
    }
    return T().IsInteger(source) && targetIsPointer && EvaluateInteger(m_program, expr.first, ignored) == ConstantStatus::Constant;
  }
  default:
    return false;
  }
}

Result<void> ParserState::CheckStaticPiece(ExprId _value, TypeId _type, const Place& _place) const noexcept
{
  if (T().IsArithmetic(_type))
  {
    // An arithmetic constant expression (C23 6.6), in which floating numbers may be anywhere.
    std::uint64_t value = 0;
    switch (EvaluateArithmetic(m_program, _value, value))
    {
    case ConstantStatus::Constant:
      return {};
    case ConstantStatus::DividesByZero:
      return Fault(CompileFault::ConstantDividesByZero, _place);
    case ConstantStatus::NotConstant:
      break;
    }
    if (T().SizeOf(_type) == 8 && IsAddressConstant(_value))
    {
      return {};
    }
    return Fault(CompileFault::NotConstant, _place);
  }
  if ((T().IsPointer(_type) || T().KindOf(_type) == TypeKind::Nullptr) && IsAddressConstant(_value))
  {
    return {};
  }
  return Fault(CompileFault::NotConstant, _place);
}

// ---- reading ---------------------------------------------------------------------------------------------------------

Result<void> ParserState::InitScalar(TypeId _type, std::uint64_t _offset, InitState& _state, ExprId _raw)
{
  const Place place = E(_raw).place;
  const Result<ExprId> value = Value(_raw);
  if (!value)
  {
    return Failure(value.error());
  }
  const TypeId target = T().Unqualified(_type);
  const Result<ExprId> converted = ConvertAssign(*value, target, place);
  if (!converted)
  {
    return Failure(converted.error());
  }
  if (const Result<void> height = CheckHeight(place); !height)
  {
    return height;
  }
  if (_state.isStatic)
  {
    if (const Result<void> constant = CheckStaticPiece(*converted, target, place); !constant)
    {
      return constant;
    }
  }
  InitPiece piece;
  piece.kind = PieceKind::Value;
  piece.offsetBytes = _offset;
  piece.type = target;
  piece.value = *converted;
  piece.bitOffset = _state.bitOffset;
  piece.bitWidth = _state.bitWidth;
  _state.bitOffset = 0;
  _state.bitWidth = 0;
  _state.pieces.push_back(piece);
  return {};
}

Result<void> ParserState::InitStringLiteral(TypeId _type, std::uint64_t _offset, InitState& _state, std::uint32_t _stringIndex,
                                            const Place& _place, std::uint64_t& _count)
{
  // Counted in code units, which take one, two or four bytes; the zero that ends the literal is one of them.
  const StringLiteral& literal = m_program.strings[_stringIndex];
  const std::uint64_t unitBytes = T().SizeOf(T().Get(literal.type).target);
  const std::uint64_t length = literal.bytes.size() / unitBytes - 1;
  const std::uint64_t arrayCount = T().Get(_type).count;
  std::uint64_t copied = 0;
  if (arrayCount == ARRAY_COUNT_UNKNOWN)
  {
    copied = length + 1;
    _count = length + 1;
  }
  else
  {
    if (length > arrayCount)
    {
      return Fault(CompileFault::BadInitializer, _place);
    }
    copied = std::min(length + 1, arrayCount);
    _count = arrayCount;
  }
  InitPiece piece;
  piece.kind = PieceKind::Bytes;
  piece.offsetBytes = _offset;
  piece.type = _type;
  piece.stringIndex = _stringIndex;
  piece.byteCount = copied * unitBytes;
  _state.pieces.push_back(piece);
  return {};
}

Result<void> ParserState::InitStringTokens(TypeId _type, std::uint64_t _offset, InitState& _state, std::uint64_t& _count)
{
  Place place;
  const Result<std::uint32_t> index = ReadStrings(place);
  if (!index)
  {
    return Failure(index.error());
  }
  return InitStringLiteral(_type, _offset, _state, *index, place, _count);
}

Result<void> ParserState::InitFromPending(TypeId _type, std::uint64_t _offset, InitState& _state, ExprId _pending)
{
  if (T().IsScalar(_type))
  {
    return InitScalar(_type, _offset, _state, _pending);
  }
  const Expr pending = E(_pending);
  if (pending.kind == ExprKind::String && pending.isLvalue && IsStringArray(_type, T().KindOf(T().Get(pending.type).target)))
  {
    std::uint64_t count = 0;
    return InitStringLiteral(_type, _offset, _state, static_cast<std::uint32_t>(pending.value), pending.place, count);
  }
  if (T().IsRecord(_type))
  {
    const Result<ExprId> value = Value(_pending);
    if (!value)
    {
      return Failure(value.error());
    }
    if (T().IsRecord(E(*value).type) && T().AreCompatible(T().Unqualified(E(*value).type), T().Unqualified(_type)))
    {
      if (_state.isStatic)
      {
        return Fault(CompileFault::NotConstant, pending.place);
      }
      InitPiece piece;
      piece.kind = PieceKind::Value;
      piece.offsetBytes = _offset;
      piece.type = T().Unqualified(_type);
      piece.value = *value;
      _state.pieces.push_back(piece);
      return {};
    }
  }
  return InitElided(_type, _offset, _state, _pending);
}

Result<void> ParserState::InitElided(TypeId _type, std::uint64_t _offset, InitState& _state, ExprId _pending)
{
  const std::uint64_t count = SubobjectCount(_type);
  const std::uint64_t first = T().IsComplete(_type) ? NextSubobject(_type, 0) : 0;
  if (count == 0 || !T().IsComplete(_type) || first >= count)
  {
    return Fault(CompileFault::BadInitializer, E(_pending).place);
  }
  NoteBitField(_type, first, _state);
  if (const Result<void> item = InitFromPending(SubobjectType(_type, first), _offset + SubobjectOffset(_type, first), _state, _pending);
      !item)
  {
    return item;
  }
  const bool isUnion = T().KindOf(_type) == TypeKind::Union;
  for (std::uint64_t index = NextSubobject(_type, first + 1); !isUnion && index < count; index = NextSubobject(_type, index + 1))
  {
    // A designator always starts again from the closest brace pair, so it ends an elided list.
    if (!IsPunct(Punctuator::Comma) || IsPunct(Punctuator::RightBrace, 1) || Peek(1).kind == TokenKind::End ||
        IsPunct(Punctuator::Dot, 1) || IsPunct(Punctuator::LeftBracket, 1))
    {
      break;
    }
    Take();
    NoteBitField(_type, index, _state);
    if (const Result<void> item = InitItem(SubobjectType(_type, index), _offset + SubobjectOffset(_type, index), _state); !item)
    {
      return item;
    }
  }
  return {};
}

Result<void> ParserState::InitItem(TypeId _type, std::uint64_t _offset, InitState& _state)
{
  if (IsPunct(Punctuator::Dot) || IsPunct(Punctuator::LeftBracket))
  {
    return FaultHere(CompileFault::BadInitializer); // a designator where no brace-enclosed list begins one
  }
  const bool startsAfresh = IsPunct(Punctuator::LeftBrace) || StringInitializes(_type);
  if (_state.hasDesignator && startsAfresh && IsAggregate(_type))
  {
    // A brace-enclosed list or a string initializes the whole subobject, and a designator may have written part of it
    // already (C23 6.7.10): what this one does not name is zero again.
    InitPiece zero;
    zero.kind = PieceKind::Zero;
    zero.offsetBytes = _offset;
    zero.type = _type;
    zero.byteCount = T().SizeOf(_type);
    _state.pieces.push_back(zero);
  }
  if (IsPunct(Punctuator::LeftBrace))
  {
    std::uint64_t consumed = 0;
    return InitBraced(_type, _offset, _state, consumed);
  }
  if (T().IsScalar(_type))
  {
    const Result<ExprId> raw = ParseAssignment();
    if (!raw)
    {
      return Failure(raw.error());
    }
    return InitScalar(_type, _offset, _state, *raw);
  }
  if (StringInitializes(_type))
  {
    std::uint64_t count = 0;
    return InitStringTokens(_type, _offset, _state, count);
  }
  const Result<ExprId> raw = ParseAssignment();
  if (!raw)
  {
    return Failure(raw.error());
  }
  return InitFromPending(_type, _offset, _state, *raw);
}

Result<void> ParserState::InitBraced(TypeId _type, std::uint64_t _offset, InitState& _state, std::uint64_t& _consumed)
{
  if (const Result<void> nesting = EnterNesting(Peek().place); !nesting)
  {
    return nesting;
  }
  const DepthScope scope(m_depth);
  Take(); // `{`
  _consumed = 0;
  if (T().IsScalar(_type))
  {
    if (IsPunct(Punctuator::RightBrace))
    {
      Take();
      return {};
    }
    if (IsPunct(Punctuator::LeftBrace) || IsPunct(Punctuator::Dot) || IsPunct(Punctuator::LeftBracket))
    {
      return FaultHere(CompileFault::BadInitializer);
    }
    const Result<ExprId> raw = ParseAssignment();
    if (!raw)
    {
      return Failure(raw.error());
    }
    if (const Result<void> piece = InitScalar(_type, _offset, _state, *raw); !piece)
    {
      return piece;
    }
    if (IsPunct(Punctuator::Comma))
    {
      Take();
    }
    if (!IsPunct(Punctuator::RightBrace))
    {
      return FaultHere(Peek().kind == TokenKind::End ? CompileFault::ExpectedToken : CompileFault::BadInitializer);
    }
    Take();
    _consumed = 1;
    return {};
  }
  if (!IsAggregate(_type))
  {
    return FaultHere(CompileFault::BadInitializer);
  }
  if (StringInitializes(_type))
  {
    std::uint64_t count = 0;
    if (const Result<void> piece = InitStringTokens(_type, _offset, _state, count); !piece)
    {
      return piece;
    }
    _consumed = count;
    if (IsPunct(Punctuator::Comma))
    {
      Take();
    }
    if (!IsPunct(Punctuator::RightBrace))
    {
      return FaultHere(Peek().kind == TokenKind::End ? CompileFault::ExpectedToken : CompileFault::BadInitializer);
    }
    Take();
    return {};
  }
  // Each item initializes the subobject the innermost level stands at. Without a designator that is the one after the
  // last, climbing out of a level a designator went down into once it is used up; with one, it is the one it names.
  std::vector<InitLevel> levels{InitLevel{_type, _offset, NextSubobject(_type, 0), false}};
  std::uint64_t highest = 0;
  while (!IsPunct(Punctuator::RightBrace))
  {
    if (Peek().kind == TokenKind::End)
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    if (IsPunct(Punctuator::Dot) || IsPunct(Punctuator::LeftBracket))
    {
      levels.resize(1);
      _state.hasDesignator = true;
      if (const Result<void> designation = ParseDesignation(levels); !designation)
      {
        return designation;
      }
    }
    else
    {
      while (levels.size() > 1 && IsExhausted(levels.back()))
      {
        levels.pop_back();
        Advance(levels.back());
      }
      if (IsExhausted(levels.back()))
      {
        return FaultHere(CompileFault::BadInitializer);
      }
    }
    highest = std::max(highest, levels.front().index + 1);
    const InitLevel level = levels.back();
    const TypeId subobject = SubobjectType(level.type, level.index);
    NoteBitField(level.type, level.index, _state);
    if (const Result<void> item = InitItem(subobject, level.offsetBytes + SubobjectOffset(level.type, level.index), _state); !item)
    {
      return item;
    }
    Advance(levels.back());
    if (!IsPunct(Punctuator::Comma))
    {
      break;
    }
    Take();
  }
  if (const Result<Place> close = Expect(Punctuator::RightBrace); !close)
  {
    return Failure(close.error());
  }
  _consumed = highest;
  return {};
}

void ParserState::NoteBitField(TypeId _aggregate, std::uint64_t _index, InitState& _state) const noexcept
{
  // A bit-field is a scalar, so the initializer about to be read for it ends in InitScalar, which takes this.
  _state.bitOffset = 0;
  _state.bitWidth = 0;
  if (T().IsRecord(_aggregate))
  {
    const Member& member = T().RecordOf(_aggregate).members[_index];
    if (member.isBitField)
    {
      _state.bitOffset = static_cast<std::uint8_t>(member.bitOffset);
      _state.bitWidth = static_cast<std::uint8_t>(member.bitWidth);
    }
  }
}

bool ParserState::IsExhausted(const InitLevel& _level) const noexcept
{
  const std::uint64_t count = SubobjectCount(_level.type);
  return _level.isDone || (count != ARRAY_COUNT_UNKNOWN && _level.index >= count);
}

void ParserState::Advance(InitLevel& _level) const noexcept
{
  // A union holds one member at a time, so an initializer for any of them finishes it.
  if (T().KindOf(_level.type) == TypeKind::Union)
  {
    _level.isDone = true;
    return;
  }
  _level.index = NextSubobject(_level.type, _level.index + 1);
}

bool ParserState::FindMemberIndexPath(TypeId _record, std::string_view _name, std::vector<std::uint64_t>& _path) const
{
  // As FindMemberPath, by position: a member of an anonymous member is reached through it.
  const std::vector<Member>& members = T().RecordOf(_record).members;
  for (std::uint64_t index = 0; index < members.size(); ++index)
  {
    const Member& member = members[index];
    if (!member.name.empty() && member.name == _name)
    {
      _path.push_back(index);
      return true;
    }
    if (member.name.empty() && T().IsRecord(member.type))
    {
      _path.push_back(index);
      if (FindMemberIndexPath(member.type, _name, _path))
      {
        return true;
      }
      _path.pop_back();
    }
  }
  return false;
}

Result<void> ParserState::ParseDesignation(std::vector<InitLevel>& _levels)
{
  // `[constant]` and `.member`, as many as the types allow, then `=` (C23 6.7.10). The levels start at the list's own
  // object, and each designator after the first goes one level down into the subobject the one before it named.
  for (;;)
  {
    InitLevel& level = _levels.back();
    if (IsPunct(Punctuator::LeftBracket))
    {
      const Place place = Take().place;
      const Type& type = T().Get(level.type);
      if (type.kind != TypeKind::Array)
      {
        return Fault(CompileFault::BadInitializer, place);
      }
      const Result<ConstantValue> constant = ParseConstantExpression();
      if (!constant)
      {
        return Failure(constant.error());
      }
      const bool isNegative = T().IsSigned(constant->type) && static_cast<std::int64_t>(constant->value) < 0;
      const std::uint64_t ceiling = type.count != ARRAY_COUNT_UNKNOWN ? type.count : OBJECT_SIZE_MAX_BYTES / T().SizeOf(type.target);
      if (isNegative || constant->value >= ceiling)
      {
        return Fault(CompileFault::OutOfRange, constant->place);
      }
      if (const Result<Place> close = Expect(Punctuator::RightBracket); !close)
      {
        return Failure(close.error());
      }
      _levels.back().index = constant->value;
      _levels.back().isDone = false;
    }
    else
    {
      const Place place = Take().place; // `.`
      if (Peek().kind != TokenKind::Identifier)
      {
        return FaultHere(CompileFault::ExpectedToken);
      }
      const Token name = Take();
      if (!T().IsRecord(level.type))
      {
        return Fault(CompileFault::BadInitializer, place);
      }
      std::vector<std::uint64_t> path;
      if (!FindMemberIndexPath(level.type, name.text, path))
      {
        return Fault(CompileFault::BadMember, name.place);
      }
      for (std::size_t step = 0; step < path.size(); ++step)
      {
        if (step != 0)
        {
          const InitLevel outer = _levels.back();
          _levels.push_back(
            InitLevel{SubobjectType(outer.type, outer.index), outer.offsetBytes + SubobjectOffset(outer.type, outer.index), 0, false});
        }
        _levels.back().index = path[step];
        _levels.back().isDone = false;
      }
    }
    if (!IsPunct(Punctuator::Dot) && !IsPunct(Punctuator::LeftBracket))
    {
      break;
    }
    const InitLevel outer = _levels.back();
    const TypeId inner = SubobjectType(outer.type, outer.index);
    if (!IsAggregate(inner))
    {
      return FaultHere(CompileFault::BadInitializer);
    }
    _levels.push_back(InitLevel{inner, outer.offsetBytes + SubobjectOffset(outer.type, outer.index), NextSubobject(inner, 0), false});
  }
  if (const Result<Place> equal = Expect(Punctuator::Equal); !equal)
  {
    return Failure(equal.error());
  }
  return {};
}

Result<void> ParserState::ParseInitializer(DeclId _decl, bool _isCompoundLiteral, ExprId _parsed, Place _equalsPlace)
{
  const bool isParsed = _parsed != NO_NODE;
  // `=`, which a compound literal has none of, and an inferred type's caller has taken.
  const Place equalsPlace = isParsed ? _equalsPlace : (_isCompoundLiteral ? Peek().place : Take().place);
  const Decl decl = D(_decl);
  TypeId type = decl.type;
  const Place startPlace = isParsed ? E(_parsed).place : Peek().place;
  InitState state;
  state.isStatic = decl.hasStaticStorage;
  const bool isBraced = !isParsed && IsPunct(Punctuator::LeftBrace);
  const Type typeInfo = T().Get(type);
  const bool isUnknownArray = typeInfo.kind == TypeKind::Array && typeInfo.count == ARRAY_COUNT_UNKNOWN;
  if (!isUnknownArray && IsAggregate(type) && !T().IsComplete(type))
  {
    return Fault(CompileFault::IncompleteType, decl.place);
  }
  std::uint64_t arrayCount = 0;
  if (isBraced)
  {
    if (const Result<void> braced = InitBraced(type, 0, state, arrayCount); !braced)
    {
      return braced;
    }
  }
  else if (typeInfo.kind == TypeKind::Array)
  {
    if (!StringInitializes(type))
    {
      return FaultHere(CompileFault::BadInitializer);
    }
    if (const Result<void> text = InitStringTokens(type, 0, state, arrayCount); !text)
    {
      return text;
    }
  }
  else if (T().IsRecord(type))
  {
    const Result<ExprId> raw = isParsed ? Result<ExprId>(_parsed) : ParseAssignment();
    if (!raw)
    {
      return Failure(raw.error());
    }
    const Place place = E(*raw).place;
    const Result<ExprId> value = Value(*raw);
    if (!value)
    {
      return Failure(value.error());
    }
    if (!T().IsRecord(E(*value).type) || !T().AreCompatible(T().Unqualified(E(*value).type), T().Unqualified(type)))
    {
      return Fault(CompileFault::BadInitializer, place);
    }
    if (state.isStatic)
    {
      return Fault(CompileFault::NotConstant, place);
    }
    InitPiece piece;
    piece.kind = PieceKind::Value;
    piece.type = T().Unqualified(type);
    piece.value = *value;
    state.pieces.push_back(piece);
  }
  else
  {
    const Result<ExprId> raw = isParsed ? Result<ExprId>(_parsed) : ParseAssignment();
    if (!raw)
    {
      return Failure(raw.error());
    }
    if (const Result<void> scalar = InitScalar(type, 0, state, *raw); !scalar)
    {
      return scalar;
    }
  }
  if (isUnknownArray)
  {
    if (arrayCount == 0)
    {
      return Fault(CompileFault::BadArraySize, startPlace);
    }
    type = T().ArrayOf(typeInfo.target, arrayCount);
    if (const Result<void> size = CheckObjectSize(type, startPlace); !size)
    {
      return size;
    }
    D(_decl).type = type;
  }
  if (!T().IsComplete(type))
  {
    return Fault(CompileFault::IncompleteType, decl.place);
  }
  if (decl.isConstexpr)
  {
    if (state.pieces.size() != 1 || state.pieces[0].kind != PieceKind::Value)
    {
      return Fault(CompileFault::BadInitializer, startPlace);
    }
    InitPiece& piece = state.pieces[0];
    if (T().IsFloating(piece.type) || (T().IsInteger(piece.type) && E(piece.value).kind == ExprKind::Convert && !IsCast(piece.value) &&
                                       T().IsFloating(E(E(piece.value).first).type)))
    {
      // C23 6.7.1: a floating value, or one converted to or from a floating type without a cast, must be exactly what
      // it was.
      const Expr& written = E(piece.value);
      std::uint64_t value = 0;
      if (written.kind == ExprKind::Convert && !IsCast(piece.value) && T().IsArithmetic(E(written.first).type))
      {
        std::uint64_t source = 0;
        if (EvaluateArithmetic(m_program, written.first, source) == ConstantStatus::Constant &&
            !ConvertsExactly(T(), source, E(written.first).type, piece.type))
        {
          return Fault(CompileFault::OutOfRange, startPlace);
        }
      }
      switch (EvaluateArithmetic(m_program, piece.value, value))
      {
      case ConstantStatus::Constant:
        piece.value =
          T().IsFloating(piece.type) ? MakeFloating(value, piece.type, equalsPlace) : MakeInteger(value, piece.type, equalsPlace);
        break;
      case ConstantStatus::DividesByZero:
        return Fault(CompileFault::ConstantDividesByZero, startPlace);
      case ConstantStatus::NotConstant:
        return Fault(CompileFault::NotConstant, startPlace);
      }
    }
    else if (T().IsInteger(piece.type))
    {
      std::uint64_t value = 0;
      // C23 6.7.1: the value of a constexpr object's initializer must be one its type holds.
      const Expr& written = E(piece.value);
      if (written.kind == ExprKind::Convert && !IsCast(piece.value) && T().IsInteger(E(written.first).type) &&
          T().KindOf(piece.type) != TypeKind::Bool)
      {
        std::uint64_t source = 0;
        if (EvaluateInteger(m_program, written.first, source) == ConstantStatus::Constant)
        {
          const TypeId sourceType = E(written.first).type;
          const std::uint64_t converted = NormalizeInteger(T(), source, piece.type);
          const bool sourceIsNegative = T().IsSigned(sourceType) && static_cast<std::int64_t>(source) < 0;
          const bool targetIsNegative = T().IsSigned(piece.type) && static_cast<std::int64_t>(converted) < 0;
          if (converted != source || sourceIsNegative != targetIsNegative)
          {
            return Fault(CompileFault::OutOfRange, startPlace);
          }
        }
      }
      switch (EvaluateInteger(m_program, piece.value, value))
      {
      case ConstantStatus::Constant:
        piece.value = MakeInteger(value, piece.type, equalsPlace);
        break;
      case ConstantStatus::DividesByZero:
        return Fault(CompileFault::ConstantDividesByZero, startPlace);
      case ConstantStatus::NotConstant:
        return Fault(CompileFault::NotConstant, startPlace);
      }
    }
    else
    {
      const Expr& expr = E(piece.value);
      const bool isNull = IsNullPointerConstant(piece.value) || (expr.kind == ExprKind::Convert && IsNullPointerConstant(expr.first));
      if (!isNull)
      {
        return Fault(CompileFault::NotConstant, startPlace);
      }
    }
  }
  Initializer initializer;
  initializer.pieceFirst = static_cast<std::uint32_t>(m_program.pieces.size());
  initializer.pieceCount = static_cast<std::uint32_t>(state.pieces.size());
  initializer.isBraced = isBraced;
  m_program.pieces.insert(m_program.pieces.end(), state.pieces.begin(), state.pieces.end());
  D(_decl).initializer = static_cast<std::uint32_t>(m_program.initializers.size());
  m_program.initializers.push_back(initializer);
  return {};
}

Result<ExprId> ParserState::ParseCompoundLiteral(TypeId _type, const Place& _open)
{
  // `(T){...}` is an unnamed object (C23 6.5.3.6): with static storage outside a function, and in one, a local that
  // the expression initializes each time it is evaluated. It is always in the frame, since it is an lvalue.
  const Type type = T().Get(_type);
  if (type.kind == TypeKind::Function || T().IsVoid(_type))
  {
    return Fault(CompileFault::BadInitializer, _open);
  }
  if (T().IsVariablyModified(_type))
  {
    return Fault(CompileFault::BadArraySize, _open); // C23 6.5.3.6: a compound literal is not of variably modified type
  }
  if (!(type.kind == TypeKind::Array && type.count == ARRAY_COUNT_UNKNOWN) && !T().IsComplete(_type))
  {
    return Fault(CompileFault::IncompleteType, _open);
  }
  if (const Result<void> size = CheckObjectSize(_type, _open); !size)
  {
    return Failure(size.error());
  }
  const bool isStatic = !m_function.isActive;
  const DeclId id = NewDecl(DeclKind::Object, "", _type, _open);
  if (isStatic)
  {
    D(id).hasStaticStorage = true;
    D(id).isDefined = true;
    D(id).definitionPlace = _open;
    ListInUnit(id);
  }
  else
  {
    D(id).isAddressTaken = true;
    m_program.locals.push_back(id);
  }
  if (const Result<void> initializer = ParseInitializer(id, true); !initializer)
  {
    return Failure(initializer.error());
  }
  Expr expr;
  expr.kind = isStatic ? ExprKind::Object : ExprKind::CompoundLiteral;
  expr.type = D(id).type;
  expr.isLvalue = true;
  expr.decl = id;
  expr.place = _open;
  return NewExpr(expr);
}

} // namespace Neuron::NccCore
