// Tools/NccCore/TypeTable.cpp
#include "pch.h"
#include "Tools/NccCore/TypeTable.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Neuron::NccCore
{

namespace
{

/// The kind that stands in the table's key for a qualified type, which no TypeKind is.
constexpr std::uint8_t QUALIFIED_KEY = 0xFF;

constexpr std::uint64_t SIZE_MAX_BYTES = std::numeric_limits<std::uint64_t>::max();

constexpr auto QUALIFIER_MASK = static_cast<std::uint8_t>(0u | QUALIFIER_CONST | QUALIFIER_VOLATILE | QUALIFIER_RESTRICT);

/// The multiple of `_alignment` that is at least `_value`, or false when it does not fit 64 bits.
bool AlignUp(std::uint64_t _value, std::uint64_t _alignment, std::uint64_t& _out) noexcept
{
  const std::uint64_t remainder = _value % _alignment;
  if (remainder == 0)
  {
    _out = _value;
    return true;
  }
  const std::uint64_t padding = _alignment - remainder;
  if (_value > SIZE_MAX_BYTES - padding)
  {
    return false;
  }
  _out = _value + padding;
  return true;
}

std::uint64_t SaturatingMultiply(std::uint64_t _left, std::uint64_t _right) noexcept
{
  if (_left == 0 || _right == 0)
  {
    return 0;
  }
  if (_left > SIZE_MAX_BYTES / _right)
  {
    return SIZE_MAX_BYTES;
  }
  return _left * _right;
}

bool IsBitIntKind(TypeKind _kind) noexcept
{
  return _kind == TypeKind::BitInt || _kind == TypeKind::UnsignedBitInt;
}

/// The rank of an integer kind that integer promotion leaves: int, long, long long.
int RankOf(TypeKind _kind) noexcept
{
  switch (_kind)
  {
  case TypeKind::Long:
  case TypeKind::UnsignedLong:
    return 2;
  case TypeKind::LongLong:
  case TypeKind::UnsignedLongLong:
    return 3;
  default:
    return 1;
  }
}

bool IsUnsignedKind(TypeKind _kind) noexcept
{
  return _kind == TypeKind::UnsignedInt || _kind == TypeKind::UnsignedLong || _kind == TypeKind::UnsignedLongLong ||
         _kind == TypeKind::UnsignedBitInt;
}

/// The bytes a `_BitInt` of this width takes, and the alignment it has: 1, 2, 4 or 8 (ADR-023).
std::uint64_t BitIntBytes(std::uint64_t _width) noexcept
{
  return _width <= 8 ? 1 : (_width <= 16 ? 2 : (_width <= 32 ? 4 : 8));
}

TypeKind UnsignedOf(TypeKind _kind) noexcept
{
  switch (_kind)
  {
  case TypeKind::Long:
    return TypeKind::UnsignedLong;
  case TypeKind::LongLong:
    return TypeKind::UnsignedLongLong;
  default:
    return TypeKind::UnsignedInt;
  }
}

/// Whether the first integer type ranks below the second (C23 6.3.1.1): by width, a `_BitInt` below a standard type of
/// its width, and the standard types in the order int, long, long long. `_count` is a `_BitInt`'s width.
bool RankPrecedes(TypeKind _lower, std::uint64_t _lowerCount, TypeKind _higher, std::uint64_t _higherCount) noexcept
{
  const auto widthOf = [](TypeKind _kind, std::uint64_t _count) noexcept -> std::uint64_t
  {
    if (IsBitIntKind(_kind))
    {
      return _count;
    }
    return RankOf(_kind) == 1 ? 32 : 64;
  };
  const std::uint64_t lowerWidth = widthOf(_lower, _lowerCount);
  const std::uint64_t higherWidth = widthOf(_higher, _higherCount);
  if (lowerWidth != higherWidth)
  {
    return lowerWidth < higherWidth;
  }
  if (IsBitIntKind(_lower) != IsBitIntKind(_higher))
  {
    return IsBitIntKind(_lower);
  }
  return RankOf(_lower) < RankOf(_higher);
}

} // namespace

TypeTable::TypeTable() noexcept
{
  for (std::uint32_t kind = 0; kind <= static_cast<std::uint32_t>(TypeKind::Nullptr); ++kind)
  {
    Type type;
    type.kind = static_cast<TypeKind>(kind);
    type.unqualified = kind;
    m_types.push_back(type);
  }
}

TypeId TypeTable::Basic(TypeKind _kind) const noexcept
{
  return static_cast<TypeId>(_kind);
}

TypeId TypeTable::Qualified(TypeId _type, std::uint8_t _qualifiers) noexcept
{
  const Type source = m_types[_type];
  const std::uint8_t added = _qualifiers & QUALIFIER_MASK;
  if (source.kind == TypeKind::Array)
  {
    return ArrayWithElement(_type, Qualified(source.target, added));
  }
  const std::uint8_t combined = source.qualifiers | added;
  if (combined == source.qualifiers)
  {
    return _type;
  }
  const auto key = std::make_tuple(QUALIFIED_KEY, combined, source.unqualified, std::uint64_t{0});
  const auto found = m_derived.find(key);
  if (found != m_derived.end())
  {
    return found->second;
  }
  Type type = m_types[source.unqualified];
  type.qualifiers = combined;
  type.unqualified = source.unqualified;
  const TypeId id = static_cast<TypeId>(m_types.size());
  m_types.push_back(type);
  m_derived.emplace(key, id);
  return id;
}

TypeId TypeTable::PointerTo(TypeId _target) noexcept
{
  const auto key = std::make_tuple(static_cast<std::uint8_t>(TypeKind::Pointer), std::uint8_t{0}, _target, std::uint64_t{0});
  const auto found = m_derived.find(key);
  if (found != m_derived.end())
  {
    return found->second;
  }
  Type type;
  type.kind = TypeKind::Pointer;
  type.target = _target;
  const TypeId id = static_cast<TypeId>(m_types.size());
  type.unqualified = id;
  m_types.push_back(type);
  m_derived.emplace(key, id);
  return id;
}

TypeId TypeTable::ArrayOf(TypeId _element, std::uint64_t _count) noexcept
{
  const auto key = std::make_tuple(static_cast<std::uint8_t>(TypeKind::Array), std::uint8_t{0}, _element, _count);
  const auto found = m_derived.find(key);
  if (found != m_derived.end())
  {
    return found->second;
  }
  Type type;
  type.kind = TypeKind::Array;
  type.target = _element;
  type.count = _count;
  const TypeId id = static_cast<TypeId>(m_types.size());
  type.unqualified = id;
  m_types.push_back(type);
  m_derived.emplace(key, id);
  return id;
}

TypeId TypeTable::VariableArrayOf(TypeId _element, std::uint32_t _countDecl) noexcept
{
  Type type;
  type.kind = TypeKind::Array;
  type.target = _element;
  type.count = ARRAY_COUNT_VARIABLE;
  type.index = _countDecl;
  const TypeId id = static_cast<TypeId>(m_types.size());
  type.unqualified = id;
  m_types.push_back(type);
  return id;
}

TypeId TypeTable::ArrayWithElement(TypeId _array, TypeId _element) noexcept
{
  const Type source = m_types[_array];
  return source.count == ARRAY_COUNT_VARIABLE ? VariableArrayOf(_element, source.index) : ArrayOf(_element, source.count);
}

TypeId TypeTable::BitIntOf(std::uint32_t _width, bool _isUnsigned) noexcept
{
  const TypeKind kind = _isUnsigned ? TypeKind::UnsignedBitInt : TypeKind::BitInt;
  const auto key = std::make_tuple(static_cast<std::uint8_t>(kind), std::uint8_t{0}, NO_TYPE, std::uint64_t{_width});
  const auto found = m_derived.find(key);
  if (found != m_derived.end())
  {
    return found->second;
  }
  Type type;
  type.kind = kind;
  type.count = _width;
  const TypeId id = static_cast<TypeId>(m_types.size());
  type.unqualified = id;
  m_types.push_back(type);
  m_derived.emplace(key, id);
  return id;
}

TypeId TypeTable::FunctionOf(TypeId _returns, std::vector<TypeId> _parameters, bool _isVariadic) noexcept
{
  auto key = std::make_tuple(_returns, std::move(_parameters), _isVariadic);
  const auto found = m_functions.find(key);
  if (found != m_functions.end())
  {
    return found->second;
  }
  Signature signature;
  signature.parameters = std::get<1>(key);
  signature.isVariadic = _isVariadic;
  Type type;
  type.kind = TypeKind::Function;
  type.target = _returns;
  type.index = static_cast<std::uint32_t>(m_signatures.size());
  const TypeId id = static_cast<TypeId>(m_types.size());
  type.unqualified = id;
  m_signatures.push_back(std::move(signature));
  m_types.push_back(type);
  m_functions.emplace(std::move(key), id);
  return id;
}

TypeId TypeTable::NewRecord(bool _isUnion, std::string_view _tag, std::uint32_t _unit, Place _place) noexcept
{
  Record record;
  record.tag = _tag;
  record.isUnion = _isUnion;
  record.unit = _unit;
  record.place = _place;
  Type type;
  type.kind = _isUnion ? TypeKind::Union : TypeKind::Struct;
  type.index = static_cast<std::uint32_t>(m_records.size());
  const TypeId id = static_cast<TypeId>(m_types.size());
  type.unqualified = id;
  m_records.push_back(std::move(record));
  m_types.push_back(type);
  return id;
}

TypeId TypeTable::NewEnum(std::string_view _tag, std::uint32_t _unit, Place _place) noexcept
{
  EnumInfo info;
  info.tag = _tag;
  info.unit = _unit;
  info.place = _place;
  Type type;
  type.kind = TypeKind::Enum;
  type.index = static_cast<std::uint32_t>(m_enums.size());
  const TypeId id = static_cast<TypeId>(m_types.size());
  type.unqualified = id;
  m_enums.push_back(std::move(info));
  m_types.push_back(type);
  return id;
}

bool TypeTable::CompleteRecord(TypeId _record, std::vector<Member> _members) noexcept
{
  const bool isUnion = m_types[_record].kind == TypeKind::Union;
  std::uint64_t offset = 0;
  std::uint64_t largest = 0;
  std::uint64_t alignment = 1;
  std::uint64_t bitPosition = 0; // where the next bit-field may start, in bits; `offset` is what it rounds up to
  for (Member& member : _members)
  {
    if (member.isBitField)
    {
      // As the System V ABI for x86-64 lays them out, which is what the reference compiler does (ADR-018): a bit-field
      // goes in the next bits that are free unless it would cross a boundary of its type's unit, in which case it
      // starts the next unit. One of width zero only ends the unit. An unnamed one does not align the record.
      const std::uint64_t unitBits = std::uint64_t{8} * SizeOf(member.type);
      if (!member.name.empty())
      {
        alignment = std::max<std::uint64_t>(alignment, AlignOf(member.type));
      }
      if (isUnion)
      {
        member.offsetBytes = 0;
        member.bitOffset = 0;
        largest = std::max(largest, (std::uint64_t{member.bitWidth} + 7) / 8);
        continue;
      }
      std::uint64_t start = bitPosition;
      if (member.bitWidth == 0 || start / unitBits != (start + member.bitWidth - 1) / unitBits)
      {
        start = (start + unitBits - 1) / unitBits * unitBits;
      }
      if (start / 8 > SIZE_MAX_BYTES - unitBits / 8)
      {
        return false;
      }
      member.offsetBytes = start / unitBits * (unitBits / 8);
      member.bitOffset = static_cast<std::uint32_t>(start % unitBits);
      bitPosition = start + member.bitWidth;
      offset = (bitPosition + 7) / 8;
      continue;
    }
    const std::uint64_t memberSize = SizeOf(member.type);
    const std::uint64_t memberAlign = std::max<std::uint64_t>(AlignOf(member.type), member.alignBytes);
    alignment = std::max(alignment, memberAlign);
    if (isUnion)
    {
      member.offsetBytes = 0;
      largest = std::max(largest, memberSize);
      continue;
    }
    std::uint64_t aligned = 0;
    if (!AlignUp(offset, memberAlign, aligned) || aligned > SIZE_MAX_BYTES - memberSize)
    {
      return false;
    }
    member.offsetBytes = aligned;
    offset = aligned + memberSize;
    bitPosition = offset * 8;
  }
  std::uint64_t total = 0;
  if (!AlignUp(isUnion ? largest : offset, alignment, total))
  {
    return false;
  }
  Record& record = m_records[m_types[_record].index];
  record.members = std::move(_members);
  record.sizeBytes = total;
  record.alignBytes = static_cast<std::uint32_t>(alignment);
  record.isComplete = true;
  return true;
}

const Type& TypeTable::Get(TypeId _type) const noexcept
{
  return m_types[_type];
}

Record& TypeTable::RecordOf(TypeId _type) noexcept
{
  return m_records[m_types[_type].index];
}

const Record& TypeTable::RecordOf(TypeId _type) const noexcept
{
  return m_records[m_types[_type].index];
}

EnumInfo& TypeTable::EnumOf(TypeId _type) noexcept
{
  return m_enums[m_types[_type].index];
}

const EnumInfo& TypeTable::EnumOf(TypeId _type) const noexcept
{
  return m_enums[m_types[_type].index];
}

const Signature& TypeTable::SignatureOf(TypeId _type) const noexcept
{
  return m_signatures[m_types[_type].index];
}

std::size_t TypeTable::Count() const noexcept
{
  return m_types.size();
}

TypeId TypeTable::Unqualified(TypeId _type) const noexcept
{
  return m_types[_type].unqualified;
}

TypeKind TypeTable::KindOf(TypeId _type) const noexcept
{
  return m_types[_type].kind;
}

bool TypeTable::IsComplete(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  switch (type.kind)
  {
  case TypeKind::Void:
  case TypeKind::Function:
    return false;
  case TypeKind::Array:
    return type.count != ARRAY_COUNT_UNKNOWN && IsComplete(type.target);
  case TypeKind::Struct:
  case TypeKind::Union:
    return m_records[type.index].isComplete;
  case TypeKind::Enum:
    return m_enums[type.index].isComplete;
  default:
    return true;
  }
}

bool TypeTable::IsVariableLength(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  return type.kind == TypeKind::Array && (type.count == ARRAY_COUNT_VARIABLE || IsVariableLength(type.target));
}

bool TypeTable::IsVariablyModified(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  switch (type.kind)
  {
  case TypeKind::Array:
    return type.count == ARRAY_COUNT_VARIABLE || IsVariablyModified(type.target);
  case TypeKind::Pointer:
  case TypeKind::Function: // by what it returns: its parameters are not part of what it is derived from
    return IsVariablyModified(type.target);
  default:
    return false;
  }
}

std::uint64_t TypeTable::SizeOf(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  switch (type.kind)
  {
  case TypeKind::Void:
  case TypeKind::Function:
    return 0;
  case TypeKind::Bool:
  case TypeKind::Char:
  case TypeKind::SignedChar:
  case TypeKind::UnsignedChar:
    return 1;
  case TypeKind::Short:
  case TypeKind::UnsignedShort:
    return 2;
  case TypeKind::Int:
  case TypeKind::UnsignedInt:
  case TypeKind::Float:
    return 4;
  case TypeKind::Long:
  case TypeKind::UnsignedLong:
  case TypeKind::LongLong:
  case TypeKind::UnsignedLongLong:
  case TypeKind::Double:
  case TypeKind::LongDouble:
  case TypeKind::Nullptr:
  case TypeKind::Pointer:
    return 8;
  case TypeKind::Enum:
  {
    const EnumInfo& info = m_enums[type.index];
    return info.underlying == NO_TYPE ? 0 : SizeOf(info.underlying);
  }
  case TypeKind::Array:
    if (type.count == ARRAY_COUNT_UNKNOWN || type.count == ARRAY_COUNT_VARIABLE)
    {
      return 0;
    }
    return SaturatingMultiply(SizeOf(type.target), type.count);
  case TypeKind::Struct:
  case TypeKind::Union:
    return m_records[type.index].sizeBytes;
  case TypeKind::BitInt:
  case TypeKind::UnsignedBitInt:
    return BitIntBytes(type.count);
  }
  return 0;
}

std::uint32_t TypeTable::AlignOf(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  switch (type.kind)
  {
  case TypeKind::Void:
  case TypeKind::Function:
    return 1;
  case TypeKind::Enum:
  {
    const EnumInfo& info = m_enums[type.index];
    return info.underlying == NO_TYPE ? 1 : AlignOf(info.underlying);
  }
  case TypeKind::Array:
    return AlignOf(type.target);
  case TypeKind::Struct:
  case TypeKind::Union:
    return m_records[type.index].alignBytes;
  default:
    return static_cast<std::uint32_t>(SizeOf(_type));
  }
}

std::uint32_t TypeTable::BitWidthOf(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  if (IsBitIntKind(type.kind))
  {
    return static_cast<std::uint32_t>(type.count);
  }
  return static_cast<std::uint32_t>(SizeOf(_type) * 8);
}

bool TypeTable::IsBitInt(TypeId _type) const noexcept
{
  return IsBitIntKind(m_types[_type].kind);
}

bool TypeTable::IsInteger(TypeId _type) const noexcept
{
  const TypeKind kind = m_types[_type].kind;
  return (kind >= TypeKind::Bool && kind <= TypeKind::UnsignedLongLong) || kind == TypeKind::Enum || IsBitIntKind(kind);
}

bool TypeTable::IsSigned(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  switch (type.kind)
  {
  case TypeKind::Char:
  case TypeKind::SignedChar:
  case TypeKind::Short:
  case TypeKind::Int:
  case TypeKind::Long:
  case TypeKind::LongLong:
  case TypeKind::BitInt:
    return true;
  case TypeKind::Enum:
  {
    const EnumInfo& info = m_enums[type.index];
    return info.underlying != NO_TYPE && IsSigned(info.underlying);
  }
  default:
    return false;
  }
}

bool TypeTable::IsFloating(TypeId _type) const noexcept
{
  const TypeKind kind = m_types[_type].kind;
  return kind == TypeKind::Float || kind == TypeKind::Double || kind == TypeKind::LongDouble;
}

bool TypeTable::IsArithmetic(TypeId _type) const noexcept
{
  return IsInteger(_type) || IsFloating(_type);
}

bool TypeTable::IsScalar(TypeId _type) const noexcept
{
  const TypeKind kind = m_types[_type].kind;
  return IsArithmetic(_type) || kind == TypeKind::Pointer || kind == TypeKind::Nullptr;
}

bool TypeTable::IsPointer(TypeId _type) const noexcept
{
  return m_types[_type].kind == TypeKind::Pointer;
}

bool TypeTable::IsRecord(TypeId _type) const noexcept
{
  const TypeKind kind = m_types[_type].kind;
  return kind == TypeKind::Struct || kind == TypeKind::Union;
}

bool TypeTable::IsVoid(TypeId _type) const noexcept
{
  return m_types[_type].kind == TypeKind::Void;
}

TypeId TypeTable::Promoted(TypeId _type) const noexcept
{
  const Type& type = m_types[_type];
  switch (type.kind)
  {
  case TypeKind::Bool:
  case TypeKind::Char:
  case TypeKind::SignedChar:
  case TypeKind::UnsignedChar:
  case TypeKind::Short:
  case TypeKind::UnsignedShort:
    return Basic(TypeKind::Int);
  case TypeKind::Enum:
  {
    const EnumInfo& info = m_enums[type.index];
    return info.underlying == NO_TYPE ? Basic(TypeKind::Int) : Promoted(info.underlying);
  }
  case TypeKind::Int:
  case TypeKind::UnsignedInt:
  case TypeKind::Long:
  case TypeKind::UnsignedLong:
  case TypeKind::LongLong:
  case TypeKind::UnsignedLongLong:
  case TypeKind::Float:
  case TypeKind::Double:
  case TypeKind::LongDouble:
    return Basic(type.kind);
  default:
    return type.unqualified;
  }
}

TypeId TypeTable::CommonArithmetic(TypeId _left, TypeId _right) const noexcept
{
  const TypeId left = Promoted(_left);
  const TypeId right = Promoted(_right);
  const TypeKind leftKind = m_types[left].kind;
  const TypeKind rightKind = m_types[right].kind;
  if (leftKind == TypeKind::LongDouble || rightKind == TypeKind::LongDouble)
  {
    return Basic(TypeKind::LongDouble);
  }
  if (leftKind == TypeKind::Double || rightKind == TypeKind::Double)
  {
    return Basic(TypeKind::Double);
  }
  if (leftKind == TypeKind::Float || rightKind == TypeKind::Float)
  {
    return Basic(TypeKind::Float);
  }
  if (left == right)
  {
    return left;
  }
  const bool leftUnsigned = IsUnsignedKind(leftKind);
  const bool rightUnsigned = IsUnsignedKind(rightKind);
  if (leftUnsigned == rightUnsigned)
  {
    return RankPrecedes(rightKind, m_types[right].count, leftKind, m_types[left].count) ? left : right;
  }
  const TypeId unsignedType = leftUnsigned ? left : right;
  const TypeId signedType = leftUnsigned ? right : left;
  const TypeKind unsignedKind = m_types[unsignedType].kind;
  const TypeKind signedKind = m_types[signedType].kind;
  if (!RankPrecedes(unsignedKind, m_types[unsignedType].count, signedKind, m_types[signedType].count))
  {
    return unsignedType;
  }
  if (BitWidthOf(signedType) > BitWidthOf(unsignedType))
  {
    return signedType;
  }
  // The signed type has the lower rank and cannot hold the unsigned one's values, so the two are of one width and the
  // signed one is a standard type: a `_BitInt` ranks below a standard type of its width, and above any of less.
  return Basic(UnsignedOf(signedKind));
}

bool TypeTable::AreCompatible(TypeId _left, TypeId _right) const noexcept
{
  if (_left == _right)
  {
    return true;
  }
  const Type& left = m_types[_left];
  const Type& right = m_types[_right];
  if (left.qualifiers != right.qualifiers)
  {
    return false;
  }
  if (left.unqualified == right.unqualified)
  {
    return true;
  }
  // An enum is compatible with its underlying type, and with nothing else but itself.
  if (left.kind == TypeKind::Enum && right.kind != TypeKind::Enum)
  {
    const EnumInfo& info = m_enums[left.index];
    return info.underlying != NO_TYPE && m_types[info.underlying].unqualified == right.unqualified;
  }
  if (right.kind == TypeKind::Enum && left.kind != TypeKind::Enum)
  {
    const EnumInfo& info = m_enums[right.index];
    return info.underlying != NO_TYPE && m_types[info.underlying].unqualified == left.unqualified;
  }
  if (left.kind != right.kind)
  {
    return false;
  }
  switch (left.kind)
  {
  case TypeKind::Pointer:
    return AreCompatible(left.target, right.target);
  case TypeKind::Array:
    // A variable length array is compatible with any array of a compatible element: whether the counts agree is the
    // program's to get right, as C leaves it (C23 6.7.7.3).
    return AreCompatible(left.target, right.target) &&
           (left.count == right.count || left.count == ARRAY_COUNT_UNKNOWN || right.count == ARRAY_COUNT_UNKNOWN ||
            left.count == ARRAY_COUNT_VARIABLE || right.count == ARRAY_COUNT_VARIABLE);
  case TypeKind::Function:
  {
    if (!AreCompatible(left.target, right.target))
    {
      return false;
    }
    const Signature& leftSignature = m_signatures[left.index];
    const Signature& rightSignature = m_signatures[right.index];
    if (leftSignature.isVariadic != rightSignature.isVariadic || leftSignature.parameters.size() != rightSignature.parameters.size())
    {
      return false;
    }
    for (std::size_t index = 0; index < leftSignature.parameters.size(); ++index)
    {
      if (!AreCompatible(m_types[leftSignature.parameters[index]].unqualified, m_types[rightSignature.parameters[index]].unqualified))
      {
        return false;
      }
    }
    return true;
  }
  default:
    return false;
  }
}

} // namespace Neuron::NccCore
