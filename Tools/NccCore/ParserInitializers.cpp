// Tools/NccCore/ParserInitializers.cpp
//
// Initializers (C23 6.7.10): brace lists with elision, strings for arrays of char, and the constants an object with
// static storage needs (6.6). What comes out is the pieces of Program.h, in the order they are written.
#include "pch.h"
#include "Tools/NccCore/ParserState.h"

#include <algorithm>

namespace Neuron::NccCore
{

bool ParserState::IsCharacterArray(TypeId _type) const noexcept
{
  const Type& type = T().Get(_type);
  if (type.kind != TypeKind::Array)
  {
    return false;
  }
  const TypeKind element = T().KindOf(type.target);
  return element == TypeKind::Char || element == TypeKind::SignedChar || element == TypeKind::UnsignedChar;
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
  const Record& record = T().RecordOf(_type);
  const std::uint64_t count = record.members.size();
  return record.isUnion ? std::min<std::uint64_t>(count, 1) : count;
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
    return IsAddressConstant(expr.first) && EvaluateInteger(m_program, expr.second, ignored) == ConstantStatus::Constant;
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
  if (T().IsInteger(_type))
  {
    std::uint64_t value = 0;
    switch (EvaluateInteger(m_program, _value, value))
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
  _state.pieces.push_back(piece);
  return {};
}

Result<void> ParserState::InitStringLiteral(TypeId _type, std::uint64_t _offset, InitState& _state, std::uint32_t _stringIndex,
                                            const Place& _place, std::uint64_t& _count)
{
  const std::uint64_t length = m_program.strings[_stringIndex].bytes.size() - 1;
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
  piece.byteCount = copied;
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
  if (IsCharacterArray(_type) && pending.kind == ExprKind::String && pending.isLvalue)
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
  if (count == 0 || !T().IsComplete(_type))
  {
    return Fault(CompileFault::BadInitializer, E(_pending).place);
  }
  if (const Result<void> first = InitFromPending(SubobjectType(_type, 0), _offset + SubobjectOffset(_type, 0), _state, _pending); !first)
  {
    return first;
  }
  for (std::uint64_t index = 1; index < count; ++index)
  {
    if (!IsPunct(Punctuator::Comma) || IsPunct(Punctuator::RightBrace, 1) || Peek(1).kind == TokenKind::End)
    {
      break;
    }
    Take();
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
    return FaultHere(CompileFault::NotSupportedYet); // a designator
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
  if (IsCharacterArray(_type) && Peek().kind == TokenKind::String)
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
    if (IsPunct(Punctuator::LeftBrace))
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
  if (IsCharacterArray(_type) && Peek().kind == TokenKind::String)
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
  const std::uint64_t count = SubobjectCount(_type);
  std::uint64_t index = 0;
  while (!IsPunct(Punctuator::RightBrace))
  {
    if (Peek().kind == TokenKind::End)
    {
      return FaultHere(CompileFault::ExpectedToken);
    }
    if (count != ARRAY_COUNT_UNKNOWN && index >= count)
    {
      return FaultHere(CompileFault::BadInitializer);
    }
    if (const Result<void> item = InitItem(SubobjectType(_type, index), _offset + SubobjectOffset(_type, index), _state); !item)
    {
      return item;
    }
    ++index;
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
  _consumed = index;
  return {};
}

Result<void> ParserState::ParseInitializer(DeclId _decl)
{
  const Place equalsPlace = Take().place; // `=`
  const Decl decl = D(_decl);
  TypeId type = decl.type;
  const Place startPlace = Peek().place;
  InitState state;
  state.isStatic = decl.hasStaticStorage;
  const bool isBraced = IsPunct(Punctuator::LeftBrace);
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
    if (!IsCharacterArray(type) || Peek().kind != TokenKind::String)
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
    const Result<ExprId> raw = ParseAssignment();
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
    const Result<ExprId> raw = ParseAssignment();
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
    if (T().IsInteger(piece.type))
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

} // namespace Neuron::NccCore
