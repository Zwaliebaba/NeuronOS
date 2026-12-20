// Tests/NccCoreTests/TypeTableTests.cpp
#include "pch.h"
#include "Tests/NccCoreTests/ParseText.h"

#include "Tools/NccCore/TypeTable.h"

#include <iterator>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

Place NowHere() noexcept
{
  return Place{0, 1, 1};
}

} // namespace

TEST_CLASS(TypeTableTests)
{
public:
  TEST_METHOD(BasicSizesAreLp64)
  {
    const TypeTable types;
    Assert::AreEqual<std::uint64_t>(1, types.SizeOf(types.Basic(TypeKind::Bool)));
    Assert::AreEqual<std::uint64_t>(1, types.SizeOf(types.Basic(TypeKind::Char)));
    Assert::AreEqual<std::uint64_t>(1, types.SizeOf(types.Basic(TypeKind::SignedChar)));
    Assert::AreEqual<std::uint64_t>(1, types.SizeOf(types.Basic(TypeKind::UnsignedChar)));
    Assert::AreEqual<std::uint64_t>(2, types.SizeOf(types.Basic(TypeKind::Short)));
    Assert::AreEqual<std::uint64_t>(2, types.SizeOf(types.Basic(TypeKind::UnsignedShort)));
    Assert::AreEqual<std::uint64_t>(4, types.SizeOf(types.Basic(TypeKind::Int)));
    Assert::AreEqual<std::uint64_t>(4, types.SizeOf(types.Basic(TypeKind::UnsignedInt)));
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(types.Basic(TypeKind::Long)));
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(types.Basic(TypeKind::UnsignedLong)));
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(types.Basic(TypeKind::LongLong)));
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(types.Basic(TypeKind::UnsignedLongLong)));
  }

  TEST_METHOD(AlignmentEqualsSizeForBasicTypes)
  {
    const TypeTable types;
    Assert::AreEqual<std::uint32_t>(1, types.AlignOf(types.Basic(TypeKind::Char)));
    Assert::AreEqual<std::uint32_t>(2, types.AlignOf(types.Basic(TypeKind::Short)));
    Assert::AreEqual<std::uint32_t>(4, types.AlignOf(types.Basic(TypeKind::Int)));
    Assert::AreEqual<std::uint32_t>(8, types.AlignOf(types.Basic(TypeKind::Long)));
  }

  TEST_METHOD(PointersAreEightBytes)
  {
    TypeTable types;
    const TypeId pointer = types.PointerTo(types.Basic(TypeKind::Char));
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(pointer));
    Assert::AreEqual<std::uint32_t>(8, types.AlignOf(pointer));
    Assert::IsTrue(types.IsPointer(pointer));
    Assert::IsTrue(types.IsScalar(pointer));
  }

  TEST_METHOD(EqualTypesAreOneEntry)
  {
    TypeTable types;
    const TypeId first = types.PointerTo(types.Basic(TypeKind::Int));
    const TypeId second = types.PointerTo(types.Basic(TypeKind::Int));
    Assert::AreEqual<std::uint32_t>(first, second);
    Assert::AreEqual<std::uint32_t>(types.ArrayOf(first, 3), types.ArrayOf(second, 3));
    Assert::AreNotEqual<std::uint32_t>(types.ArrayOf(first, 3), types.ArrayOf(second, 4));
  }

  TEST_METHOD(ArraySizeIsCountTimesElement)
  {
    TypeTable types;
    const TypeId array = types.ArrayOf(types.Basic(TypeKind::Int), 10);
    Assert::AreEqual<std::uint64_t>(40, types.SizeOf(array));
    Assert::AreEqual<std::uint32_t>(4, types.AlignOf(array));
    Assert::IsTrue(types.IsComplete(array));
  }

  TEST_METHOD(ArrayOfUnknownCountIsIncomplete)
  {
    TypeTable types;
    const TypeId array = types.ArrayOf(types.Basic(TypeKind::Int), ARRAY_COUNT_UNKNOWN);
    Assert::IsFalse(types.IsComplete(array));
  }

  TEST_METHOD(VoidIsIncomplete)
  {
    const TypeTable types;
    Assert::IsFalse(types.IsComplete(types.Basic(TypeKind::Void)));
    Assert::IsTrue(types.IsVoid(types.Basic(TypeKind::Void)));
  }

  TEST_METHOD(QualifiedTypeSharesUnqualified)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId constant = types.Qualified(integer, QUALIFIER_CONST);
    Assert::AreNotEqual<std::uint32_t>(integer, constant);
    Assert::AreEqual<std::uint32_t>(integer, types.Unqualified(constant));
    Assert::AreEqual<std::uint32_t>(constant, types.Qualified(constant, QUALIFIER_CONST));
    Assert::AreEqual<std::uint64_t>(4, types.SizeOf(constant));
    Assert::IsTrue(types.KindOf(constant) == TypeKind::Int);
  }

  TEST_METHOD(QualifiersAccumulate)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId both = types.Qualified(types.Qualified(integer, QUALIFIER_CONST), QUALIFIER_VOLATILE);
    Assert::AreEqual<std::uint32_t>(both, types.Qualified(integer, QUALIFIER_CONST | QUALIFIER_VOLATILE));
    Assert::AreEqual<int>(3, types.Get(both).qualifiers);
  }

  TEST_METHOD(QualifyingAnArrayQualifiesItsElement)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId array = types.Qualified(types.ArrayOf(integer, 2), QUALIFIER_CONST);
    Assert::IsTrue(types.KindOf(array) == TypeKind::Array);
    Assert::AreEqual<std::uint32_t>(types.Qualified(integer, QUALIFIER_CONST), types.Get(array).target);
  }

  TEST_METHOD(StructMembersGetOffsets)
  {
    TypeTable types;
    const TypeId record = types.NewRecord(false, "S", 0, NowHere());
    Assert::IsFalse(types.IsComplete(record));
    std::vector<Member> members;
    members.push_back(Member{"a", types.Basic(TypeKind::Char), 0});
    members.push_back(Member{"b", types.Basic(TypeKind::Int), 0});
    members.push_back(Member{"c", types.Basic(TypeKind::Long), 0});
    members.push_back(Member{"d", types.Basic(TypeKind::Short), 0});
    Assert::IsTrue(types.CompleteRecord(record, std::move(members)));
    const Record& info = types.RecordOf(record);
    Assert::AreEqual<std::uint64_t>(0, info.members[0].offsetBytes);
    Assert::AreEqual<std::uint64_t>(4, info.members[1].offsetBytes);
    Assert::AreEqual<std::uint64_t>(8, info.members[2].offsetBytes);
    Assert::AreEqual<std::uint64_t>(16, info.members[3].offsetBytes);
    Assert::AreEqual<std::uint64_t>(24, info.sizeBytes);
    Assert::AreEqual<std::uint32_t>(8, info.alignBytes);
    Assert::IsTrue(types.IsComplete(record));
  }

  TEST_METHOD(StructSizeRoundsUpToItsAlignment)
  {
    TypeTable types;
    const TypeId record = types.NewRecord(false, "S", 0, NowHere());
    std::vector<Member> members;
    members.push_back(Member{"a", types.Basic(TypeKind::Int), 0});
    members.push_back(Member{"b", types.Basic(TypeKind::Char), 0});
    Assert::IsTrue(types.CompleteRecord(record, std::move(members)));
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(record));
    Assert::AreEqual<std::uint32_t>(4, types.AlignOf(record));
  }

  TEST_METHOD(JournalStampIsSixteenBytes)
  {
    TypeTable types;
    const TypeId record = types.NewRecord(false, "JournalStamp", 0, NowHere());
    std::vector<Member> members;
    members.push_back(Member{"entryNumber", types.Basic(TypeKind::UnsignedLong), 0});
    members.push_back(Member{"sizeBytes", types.Basic(TypeKind::UnsignedInt), 0});
    members.push_back(Member{"writerNumber", types.Basic(TypeKind::UnsignedInt), 0});
    Assert::IsTrue(types.CompleteRecord(record, std::move(members)));
    Assert::AreEqual<std::uint64_t>(16, types.SizeOf(record));
    Assert::AreEqual<std::uint64_t>(8, types.RecordOf(record).members[1].offsetBytes);
    Assert::AreEqual<std::uint64_t>(12, types.RecordOf(record).members[2].offsetBytes);
  }

  TEST_METHOD(NestedStructsAndArraysAreLaidOut)
  {
    TypeTable types;
    const TypeId inner = types.NewRecord(false, "Inner", 0, NowHere());
    std::vector<Member> innerMembers;
    innerMembers.push_back(Member{"x", types.Basic(TypeKind::Char), 0});
    innerMembers.push_back(Member{"y", types.Basic(TypeKind::Short), 0});
    Assert::IsTrue(types.CompleteRecord(inner, std::move(innerMembers)));
    Assert::AreEqual<std::uint64_t>(4, types.SizeOf(inner));

    const TypeId outer = types.NewRecord(false, "Outer", 0, NowHere());
    std::vector<Member> outerMembers;
    outerMembers.push_back(Member{"flag", types.Basic(TypeKind::Char), 0});
    outerMembers.push_back(Member{"pair", types.ArrayOf(inner, 3), 0});
    outerMembers.push_back(Member{"tail", types.Basic(TypeKind::Char), 0});
    Assert::IsTrue(types.CompleteRecord(outer, std::move(outerMembers)));
    Assert::AreEqual<std::uint64_t>(2, types.RecordOf(outer).members[1].offsetBytes);
    Assert::AreEqual<std::uint64_t>(14, types.RecordOf(outer).members[2].offsetBytes);
    Assert::AreEqual<std::uint64_t>(16, types.SizeOf(outer));
    Assert::AreEqual<std::uint32_t>(2, types.AlignOf(outer));
  }

  TEST_METHOD(TwoRecordsWithOneTagAreTwoTypes)
  {
    TypeTable types;
    const TypeId first = types.NewRecord(false, "S", 0, NowHere());
    const TypeId second = types.NewRecord(false, "S", 0, NowHere());
    Assert::AreNotEqual<std::uint32_t>(first, second);
    Assert::IsFalse(types.AreCompatible(first, second));
    Assert::IsTrue(types.AreCompatible(first, first));
  }

  TEST_METHOD(RecordOverflowIsRefused)
  {
    TypeTable types;
    const TypeId record = types.NewRecord(false, "Big", 0, NowHere());
    const TypeId big = types.ArrayOf(types.Basic(TypeKind::Long), 0x2000000000000000ull);
    std::vector<Member> members;
    members.push_back(Member{"a", big, 0});
    members.push_back(Member{"b", big, 0});
    Assert::IsFalse(types.CompleteRecord(record, std::move(members)));
  }

  TEST_METHOD(IntegerClassification)
  {
    const TypeTable types;
    Assert::IsTrue(types.IsInteger(types.Basic(TypeKind::Bool)));
    Assert::IsTrue(types.IsInteger(types.Basic(TypeKind::Char)));
    Assert::IsTrue(types.IsInteger(types.Basic(TypeKind::UnsignedLong)));
    Assert::IsFalse(types.IsInteger(types.Basic(TypeKind::Void)));
    Assert::IsTrue(types.IsSigned(types.Basic(TypeKind::Char)));
    Assert::IsTrue(types.IsSigned(types.Basic(TypeKind::Int)));
    Assert::IsFalse(types.IsSigned(types.Basic(TypeKind::UnsignedChar)));
    Assert::IsFalse(types.IsSigned(types.Basic(TypeKind::Bool)));
    Assert::IsTrue(types.IsArithmetic(types.Basic(TypeKind::Short)));
    Assert::IsFalse(types.IsArithmetic(types.Basic(TypeKind::Nullptr)));
    Assert::IsTrue(types.IsScalar(types.Basic(TypeKind::Nullptr)));
  }

  TEST_METHOD(PromotionWidensSmallTypes)
  {
    const TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    Assert::AreEqual<std::uint32_t>(integer, types.Promoted(types.Basic(TypeKind::Bool)));
    Assert::AreEqual<std::uint32_t>(integer, types.Promoted(types.Basic(TypeKind::Char)));
    Assert::AreEqual<std::uint32_t>(integer, types.Promoted(types.Basic(TypeKind::UnsignedChar)));
    Assert::AreEqual<std::uint32_t>(integer, types.Promoted(types.Basic(TypeKind::Short)));
    Assert::AreEqual<std::uint32_t>(integer, types.Promoted(types.Basic(TypeKind::UnsignedShort)));
    Assert::AreEqual<std::uint32_t>(types.Basic(TypeKind::UnsignedInt), types.Promoted(types.Basic(TypeKind::UnsignedInt)));
    Assert::AreEqual<std::uint32_t>(types.Basic(TypeKind::Long), types.Promoted(types.Basic(TypeKind::Long)));
  }

  TEST_METHOD(CommonArithmeticFollowsRankAndSign)
  {
    const TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId unsignedInteger = types.Basic(TypeKind::UnsignedInt);
    const TypeId longInteger = types.Basic(TypeKind::Long);
    const TypeId unsignedLong = types.Basic(TypeKind::UnsignedLong);
    Assert::AreEqual<std::uint32_t>(integer, types.CommonArithmetic(integer, types.Basic(TypeKind::Char)));
    Assert::AreEqual<std::uint32_t>(unsignedInteger, types.CommonArithmetic(integer, unsignedInteger));
    Assert::AreEqual<std::uint32_t>(longInteger, types.CommonArithmetic(integer, longInteger));
    Assert::AreEqual<std::uint32_t>(longInteger, types.CommonArithmetic(unsignedInteger, longInteger));
    Assert::AreEqual<std::uint32_t>(unsignedLong, types.CommonArithmetic(longInteger, unsignedLong));
    Assert::AreEqual<std::uint32_t>(unsignedLong, types.CommonArithmetic(unsignedLong, integer));
  }

  TEST_METHOD(BitPreciseTypesAreOneEntryPerWidthAndSign)
  {
    TypeTable types;
    const TypeId seven = types.BitIntOf(7, false);
    Assert::AreEqual<std::uint32_t>(seven, types.BitIntOf(7, false));
    Assert::AreNotEqual<std::uint32_t>(seven, types.BitIntOf(8, false));
    Assert::AreNotEqual<std::uint32_t>(seven, types.BitIntOf(7, true));
    Assert::IsTrue(types.IsInteger(seven));
    Assert::IsTrue(types.IsBitInt(seven));
    Assert::IsFalse(types.IsBitInt(types.Basic(TypeKind::Int)));
    Assert::IsTrue(types.IsSigned(seven));
    Assert::IsFalse(types.IsSigned(types.BitIntOf(7, true)));
    Assert::AreEqual<std::uint32_t>(7, types.BitWidthOf(seven));
    Assert::AreEqual<std::uint32_t>(32, types.BitWidthOf(types.Basic(TypeKind::Int)));
    Assert::AreEqual<std::uint32_t>(seven, types.Promoted(seven));
    Assert::AreEqual<std::uint32_t>(types.Qualified(seven, QUALIFIER_CONST), types.Qualified(seven, QUALIFIER_CONST));
    Assert::AreEqual<std::uint32_t>(7, types.BitWidthOf(types.Qualified(seven, QUALIFIER_CONST)));
    Assert::IsFalse(types.AreCompatible(seven, types.BitIntOf(8, false)));
    Assert::IsFalse(types.AreCompatible(seven, types.Basic(TypeKind::SignedChar)));
    Assert::IsTrue(types.AreCompatible(seven, types.BitIntOf(7, false)));
  }

  TEST_METHOD(BitPreciseSizesAreOneTwoFourOrEightBytes)
  {
    TypeTable types;
    const std::uint32_t widths[] = {1, 2, 8, 9, 16, 17, 32, 33, 64};
    const std::uint64_t sizes[] = {1, 1, 1, 2, 2, 4, 4, 8, 8};
    for (std::size_t index = 0; index < std::size(widths); ++index)
    {
      Assert::AreEqual<std::uint64_t>(sizes[index], types.SizeOf(types.BitIntOf(widths[index], true)));
      Assert::AreEqual<std::uint32_t>(static_cast<std::uint32_t>(sizes[index]), types.AlignOf(types.BitIntOf(widths[index], true)));
    }
  }

  TEST_METHOD(CommonArithmeticOfBitPreciseTypesRanksByWidth)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId unsignedInteger = types.Basic(TypeKind::UnsignedInt);
    const TypeId signed7 = types.BitIntOf(7, false);
    const TypeId signed9 = types.BitIntOf(9, false);
    const TypeId unsigned8 = types.BitIntOf(8, true);
    const TypeId unsigned9 = types.BitIntOf(9, true);
    Assert::AreEqual<std::uint32_t>(integer, types.CommonArithmetic(signed7, integer));
    Assert::AreEqual<std::uint32_t>(signed9, types.CommonArithmetic(signed9, signed7));
    Assert::AreEqual<std::uint32_t>(signed9, types.CommonArithmetic(unsigned8, signed9));
    Assert::AreEqual<std::uint32_t>(unsigned9, types.CommonArithmetic(signed9, unsigned9));
    Assert::AreEqual<std::uint32_t>(types.BitIntOf(40, false), types.CommonArithmetic(types.BitIntOf(40, false), unsignedInteger));
    Assert::AreEqual<std::uint32_t>(unsignedInteger, types.CommonArithmetic(types.BitIntOf(32, true), integer));
    Assert::AreEqual<std::uint32_t>(integer, types.CommonArithmetic(types.BitIntOf(31, true), integer));
    Assert::AreEqual<std::uint32_t>(types.Basic(TypeKind::UnsignedLong),
                                    types.CommonArithmetic(types.BitIntOf(64, true), types.Basic(TypeKind::Long)));
    Assert::AreEqual<std::uint32_t>(types.Basic(TypeKind::UnsignedLong),
                                    types.CommonArithmetic(types.BitIntOf(64, false), types.Basic(TypeKind::UnsignedLong)));
    Assert::AreEqual<std::uint32_t>(types.Basic(TypeKind::Double), types.CommonArithmetic(signed7, types.Basic(TypeKind::Double)));
  }

  TEST_METHOD(FunctionTypesAreSharedBySignature)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId first = types.FunctionOf(integer, {integer, integer}, false);
    const TypeId second = types.FunctionOf(integer, {integer, integer}, false);
    const TypeId third = types.FunctionOf(integer, {integer}, false);
    const TypeId fourth = types.FunctionOf(integer, {integer, integer}, true);
    Assert::AreEqual<std::uint32_t>(first, second);
    Assert::AreNotEqual<std::uint32_t>(first, third);
    Assert::AreNotEqual<std::uint32_t>(first, fourth);
    Assert::AreEqual<std::size_t>(2, types.SignatureOf(first).parameters.size());
    Assert::IsTrue(types.SignatureOf(fourth).isVariadic);
  }

  TEST_METHOD(CompatibilityIgnoresUnknownArrayCount)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    Assert::IsTrue(types.AreCompatible(types.ArrayOf(integer, 3), types.ArrayOf(integer, ARRAY_COUNT_UNKNOWN)));
    Assert::IsFalse(types.AreCompatible(types.ArrayOf(integer, 3), types.ArrayOf(integer, 4)));
  }

  TEST_METHOD(CompatibilityLooksThroughPointers)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId constant = types.Qualified(integer, QUALIFIER_CONST);
    Assert::IsTrue(types.AreCompatible(types.PointerTo(integer), types.PointerTo(integer)));
    Assert::IsFalse(types.AreCompatible(types.PointerTo(integer), types.PointerTo(constant)));
    Assert::IsFalse(types.AreCompatible(types.PointerTo(integer), types.PointerTo(types.Basic(TypeKind::Long))));
  }

  TEST_METHOD(EnumIsCompatibleWithItsUnderlyingType)
  {
    TypeTable types;
    const TypeId enumeration = types.NewEnum("E", 0, NowHere());
    types.EnumOf(enumeration).underlying = types.Basic(TypeKind::UnsignedInt);
    types.EnumOf(enumeration).isComplete = true;
    Assert::IsTrue(types.AreCompatible(enumeration, types.Basic(TypeKind::UnsignedInt)));
    Assert::IsFalse(types.AreCompatible(enumeration, types.Basic(TypeKind::Int)));
    Assert::IsTrue(types.IsInteger(enumeration));
    Assert::IsFalse(types.IsSigned(enumeration));
    Assert::AreEqual<std::uint64_t>(4, types.SizeOf(enumeration));
  }

  TEST_METHOD(FunctionCompatibilityComparesParameters)
  {
    TypeTable types;
    const TypeId integer = types.Basic(TypeKind::Int);
    const TypeId longInteger = types.Basic(TypeKind::Long);
    Assert::IsTrue(types.AreCompatible(types.FunctionOf(integer, {integer}, false), types.FunctionOf(integer, {integer}, false)));
    Assert::IsFalse(types.AreCompatible(types.FunctionOf(integer, {integer}, false), types.FunctionOf(integer, {longInteger}, false)));
    Assert::IsFalse(types.AreCompatible(types.FunctionOf(integer, {integer}, false), types.FunctionOf(longInteger, {integer}, false)));
  }
};

} // namespace Neuron::NccCoreTests
