// Tools/NccCore/TypeTable.h
//
// Every type of a program, as one entry each (Design/Compiler.md, "The parser"). A type is named by its index, and
// equal types are one entry, so whether two types are the same is a comparison of two numbers. Structs, unions and
// enums are the exception C makes: each declaration of one with a body, or each first use of its tag in a scope, is a
// new type, and two of them are the same only if they are one entry.
//
// The sizes and alignments are those of Design/Compiler.md, "What C means here": LP64, `char` signed, a struct's
// members in order, each at the next multiple of its own alignment, the largest alignment 8.
//
// The table holds no ceiling of its own: every entry is made for a token of the source, and the tokens of a
// translation unit are held under TRANSLATION_UNIT_TOKENS_MAX (AGENTS.md R16).
#pragma once

#include "Tools/NccCore/Source.h"

#include "PCode/InterfaceEncoding.h"

#include <cstdint>
#include <map>
#include <string_view>
#include <tuple>
#include <vector>

namespace Neuron::NccCore
{

using TypeId = std::uint32_t;

/// No type: where a type is not known yet, or there is none.
inline constexpr TypeId NO_TYPE = 0xFFFFFFFFu;

/// An array whose number of elements is not given: `int values[]`, before an initializer gives it.
inline constexpr std::uint64_t ARRAY_COUNT_UNKNOWN = 0xFFFFFFFFFFFFFFFFull;

/// An array whose number of elements is a value of the running program, not a constant: a variable length array type
/// (C23 6.7.6.2). Its `index` names the hidden local that holds the count, or is NO_NODE for the `[*]` of a prototype.
inline constexpr std::uint64_t ARRAY_COUNT_VARIABLE = 0xFFFFFFFFFFFFFFFEull;

/// The qualifiers, as bits.
inline constexpr std::uint8_t QUALIFIER_CONST = 1;
inline constexpr std::uint8_t QUALIFIER_VOLATILE = 2;
inline constexpr std::uint8_t QUALIFIER_RESTRICT = 4;

enum class TypeKind : std::uint8_t
{
  Void,
  Bool,
  Char, // plain char: signed, 8 bits, and a type of its own as C has it
  SignedChar,
  UnsignedChar,
  Short,
  UnsignedShort,
  Int,
  UnsignedInt,
  Long,
  UnsignedLong,
  LongLong,
  UnsignedLongLong,
  Float,
  Double,
  LongDouble,
  Nullptr, // the type of `nullptr`
  Enum,
  Pointer,
  Array,
  Function,
  Struct,
  Union,
  BitInt,        // `_BitInt(N)`: signed, with N in `Type::count`
  UnsignedBitInt // `unsigned _BitInt(N)`
};

/// The widest `_BitInt` ncc takes, and what `BITINT_MAXWIDTH` says (C23 5.2.5.3.2): one 64-bit slot.
inline constexpr std::uint32_t BITINT_WIDTH_MAX = 64;

struct Type
{
  TypeKind kind = TypeKind::Void;
  std::uint8_t qualifiers = 0;
  TypeId unqualified = NO_TYPE; // the same type without its qualifiers; itself when it has none
  TypeId target = NO_TYPE;      // Pointer: what it points to. Array: its element. Function: what it returns
  std::uint64_t count = 0;      // Array: how many elements, or ARRAY_COUNT_UNKNOWN. BitInt: its width in bits
  std::uint32_t index = 0;      // Struct and Union: the record's index. Enum: the enum's index. Function: the signature's.
                                // Array of count ARRAY_COUNT_VARIABLE: the hidden local that holds its count, or NO_NODE
};

/// A member of a struct or a union.
struct Member
{
  std::string_view name; // empty for an anonymous struct or union member
  TypeId type = NO_TYPE;
  std::uint64_t offsetBytes = 0; // a bit-field: where the unit of its type that holds it starts
  std::uint64_t alignBytes = 0;  // its `alignas`, when stricter than its type's; zero otherwise
  bool isBitField = false;
  std::uint32_t bitWidth = 0;  // a bit-field's width; zero for one that only pads to the next unit
  std::uint32_t bitOffset = 0; // a bit-field's first bit in its unit, counted from the least significant
};

/// What a struct type says about the interface it is (Design/Components.md, "Writing an interface").
struct InterfaceMarker
{
  bool isInterface = false;
  PCode::LinkKind linkKind = PCode::LinkKind::Fused;
  TypeId statesType = NO_TYPE; // the enum given by `NC_STATES`, or NO_TYPE for one state
  Place place;                 // where the marker was written
};

struct Record
{
  std::string_view tag; // empty for a struct or a union without one
  bool isUnion = false;
  bool isComplete = false;
  bool isNodiscard = false; // `[[nodiscard]]` on the type
  std::vector<Member> members;
  std::uint64_t sizeBytes = 0;
  std::uint32_t alignBytes = 1;
  InterfaceMarker interfaceMarker;
  std::uint32_t unit = 0; // the translation unit it was declared in, by its index in Program::units
  Place place;            // where it was first declared
};

struct EnumConstant
{
  std::string_view name;
  std::int64_t value = 0; // as its type holds it: an unsigned type's value is never negative here
};

struct EnumInfo
{
  std::string_view tag;
  TypeId underlying = NO_TYPE;   // an integer type; NO_TYPE until the enum is complete if it does not state one
  bool statesUnderlying = false; // `enum E : uint32_t`
  bool isComplete = false;
  std::vector<EnumConstant> constants; // in the order they are declared
  std::uint32_t unit = 0;
  Place place;
};

/// A function type's parameters. In C23 `()` is the same as `(void)`, so every function type has a prototype.
struct Signature
{
  std::vector<TypeId> parameters; // each adjusted as C adjusts it: an array to a pointer, a function to a pointer
  bool isVariadic = false;
};

class TypeTable
{
public:
  TypeTable() noexcept;

  /// The type of a kind that needs nothing more: Void to Nullptr.
  [[nodiscard]] TypeId Basic(TypeKind _kind) const noexcept;

  [[nodiscard]] TypeId Qualified(TypeId _type, std::uint8_t _qualifiers) noexcept; // adds to what it has
  [[nodiscard]] TypeId PointerTo(TypeId _target) noexcept;
  [[nodiscard]] TypeId ArrayOf(TypeId _element, std::uint64_t _count) noexcept;
  /// A variable length array type, new each time: two `int[n]` written at different places may have different counts,
  /// so no two are one type. `_countDecl` is the hidden local that holds the count, or NO_NODE for `[*]`.
  [[nodiscard]] TypeId VariableArrayOf(TypeId _element, std::uint32_t _countDecl) noexcept;
  /// The array type `_array` with `_element` in place of its element, of the same count (or the same hidden count).
  [[nodiscard]] TypeId ArrayWithElement(TypeId _array, TypeId _element) noexcept;
  /// `_BitInt(_width)` or `unsigned _BitInt(_width)`, for a width from 1 to BITINT_WIDTH_MAX that the caller has checked.
  [[nodiscard]] TypeId BitIntOf(std::uint32_t _width, bool _isUnsigned) noexcept;
  [[nodiscard]] TypeId FunctionOf(TypeId _returns, std::vector<TypeId> _parameters, bool _isVariadic) noexcept;

  /// A new struct or union, incomplete until it is completed, and a new enum.
  [[nodiscard]] TypeId NewRecord(bool _isUnion, std::string_view _tag, std::uint32_t _unit, Place _place) noexcept;
  [[nodiscard]] TypeId NewEnum(std::string_view _tag, std::uint32_t _unit, Place _place) noexcept;

  /// Lays the members out, as Compiler.md has it, and marks the record complete. A member's type must be complete
  /// and not a function, which the caller has checked. False if its size passes what 64 bits hold.
  [[nodiscard]] bool CompleteRecord(TypeId _record, std::vector<Member> _members) noexcept;

  [[nodiscard]] const Type& Get(TypeId _type) const noexcept;
  [[nodiscard]] Record& RecordOf(TypeId _type) noexcept;
  [[nodiscard]] const Record& RecordOf(TypeId _type) const noexcept;
  [[nodiscard]] EnumInfo& EnumOf(TypeId _type) noexcept;
  [[nodiscard]] const EnumInfo& EnumOf(TypeId _type) const noexcept;
  [[nodiscard]] const Signature& SignatureOf(TypeId _type) const noexcept;
  [[nodiscard]] std::size_t Count() const noexcept;

  [[nodiscard]] TypeId Unqualified(TypeId _type) const noexcept;
  [[nodiscard]] TypeKind KindOf(TypeId _type) const noexcept;
  [[nodiscard]] bool IsComplete(TypeId _type) const noexcept;

  /// Whether a type is a variable length array type, or an array of one (C23 6.7.6.2): its size is a value of the running
  /// program, which SizeOf does not give (it returns 0). And whether it is variably modified: that, or a pointer to,
  /// an array of, or a function returning one.
  [[nodiscard]] bool IsVariableLength(TypeId _type) const noexcept;
  [[nodiscard]] bool IsVariablyModified(TypeId _type) const noexcept;

  /// The size and alignment of a complete object type. An enum has its underlying type's. 0 for what has none, and for
  /// a variable length array type, whose size the generator works out as the program runs.
  [[nodiscard]] std::uint64_t SizeOf(TypeId _type) const noexcept;
  [[nodiscard]] std::uint32_t AlignOf(TypeId _type) const noexcept;

  /// The bits a value of an integer type has: a `_BitInt`'s width, and eight for each byte of any other.
  [[nodiscard]] std::uint32_t BitWidthOf(TypeId _type) const noexcept;
  [[nodiscard]] bool IsBitInt(TypeId _type) const noexcept; // `_BitInt(N)` or `unsigned _BitInt(N)`

  [[nodiscard]] bool IsInteger(TypeId _type) const noexcept;  // bool, the char types, the integers, enums, `_BitInt`s
  [[nodiscard]] bool IsSigned(TypeId _type) const noexcept;   // an integer type that is signed; an enum by its underlying
  [[nodiscard]] bool IsFloating(TypeId _type) const noexcept; // float, double, long double
  [[nodiscard]] bool IsArithmetic(TypeId _type) const noexcept;
  [[nodiscard]] bool IsScalar(TypeId _type) const noexcept; // arithmetic, a pointer, or nullptr_t
  [[nodiscard]] bool IsPointer(TypeId _type) const noexcept;
  [[nodiscard]] bool IsRecord(TypeId _type) const noexcept; // a struct or a union
  [[nodiscard]] bool IsVoid(TypeId _type) const noexcept;

  /// The integer promotions; and the usual arithmetic conversions, which give the type two operands are converted to.
  [[nodiscard]] TypeId Promoted(TypeId _type) const noexcept;
  [[nodiscard]] TypeId CommonArithmetic(TypeId _left, TypeId _right) const noexcept;

  /// Whether two types are compatible, as C has it within one translation unit.
  [[nodiscard]] bool AreCompatible(TypeId _left, TypeId _right) const noexcept;

private:
  std::vector<Type> m_types;
  std::vector<Record> m_records;
  std::vector<EnumInfo> m_enums;
  std::vector<Signature> m_signatures;
  std::map<std::tuple<std::uint8_t, std::uint8_t, TypeId, std::uint64_t>, TypeId> m_derived; // kind, qualifiers, target, count
  std::map<std::tuple<TypeId, std::vector<TypeId>, bool>, TypeId> m_functions;
};

} // namespace Neuron::NccCore
