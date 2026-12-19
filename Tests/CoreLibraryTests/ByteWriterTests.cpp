// Tests/CoreLibraryTests/ByteWriterTests.cpp
#include "pch.h"
#include "CoreLibrary/ByteWriter.h"

#include <array>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CoreLibraryTests
{

TEST_CLASS(ByteWriterTests)
{
public:
  TEST_METHOD(WritesEachWidthLowByteFirst)
  {
    CoreLibrary::ByteWriter writer(64);
    writer.WriteU8(0x01);
    writer.WriteU16(0x0302);
    writer.WriteU32(0x07060504u);
    writer.WriteU64(0x0F0E0D0C0B0A0908u);
    const std::vector<std::uint8_t> expected{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    Assert::IsFalse(writer.Failed());
    Assert::AreEqual<std::size_t>(15u, writer.SizeBytes());
    Assert::IsTrue(writer.TakeBytes() == expected);
    Assert::AreEqual<std::size_t>(0u, writer.SizeBytes());
  }

  TEST_METHOD(AWritePastTheCeilingWritesNothingAndTheFailureStays)
  {
    CoreLibrary::ByteWriter writer(5);
    writer.WriteU32(0xAABBCCDDu);
    Assert::IsFalse(writer.Failed());
    writer.WriteU16(0x1122);
    Assert::IsTrue(writer.Failed());
    Assert::AreEqual<std::size_t>(4u, writer.SizeBytes());
    writer.WriteU8(0x33);
    Assert::IsTrue(writer.Failed());
    Assert::AreEqual<std::size_t>(4u, writer.SizeBytes());
  }

  TEST_METHOD(TheCeilingItselfIsAllowed)
  {
    CoreLibrary::ByteWriter writer(8);
    writer.WriteU64(1);
    Assert::IsFalse(writer.Failed());
    writer.WriteZeros(0);
    writer.PadWithZeros(8);
    Assert::IsFalse(writer.Failed());
    Assert::AreEqual<std::size_t>(8u, writer.SizeBytes());
  }

  TEST_METHOD(WriteZerosRefusesACountLargerThanAnyBuffer)
  {
    CoreLibrary::ByteWriter writer(16);
    writer.WriteU8(1);
    writer.WriteZeros(static_cast<std::size_t>(-1));
    Assert::IsTrue(writer.Failed());
    Assert::AreEqual<std::size_t>(1u, writer.SizeBytes());
  }

  TEST_METHOD(PadsWithZerosToTheMultiple)
  {
    CoreLibrary::ByteWriter writer(64);
    writer.PadWithZeros(8);
    Assert::AreEqual<std::size_t>(0u, writer.SizeBytes());
    writer.WriteU8(0xFF);
    writer.PadWithZeros(8);
    writer.WriteBytes(std::array<std::uint8_t, 2>{0xAA, 0xBB});
    writer.PadWithZeros(4);
    const std::vector<std::uint8_t> expected{0xFF, 0, 0, 0, 0, 0, 0, 0, 0xAA, 0xBB, 0, 0};
    Assert::IsFalse(writer.Failed());
    Assert::IsTrue(writer.TakeBytes() == expected);
  }

  TEST_METHOD(PadToZeroFails)
  {
    CoreLibrary::ByteWriter writer(64);
    writer.PadWithZeros(0);
    Assert::IsTrue(writer.Failed());
  }

  TEST_METHOD(PatchOverwritesWhatWasWritten)
  {
    CoreLibrary::ByteWriter writer(64);
    writer.WriteZeros(12);
    writer.PatchU32(0, 0x04030201u);
    writer.PatchU64(4, 0x0C0B0A0908070605u);
    const std::vector<std::uint8_t> expected{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    Assert::IsFalse(writer.Failed());
    Assert::IsTrue(writer.TakeBytes() == expected);
  }

  TEST_METHOD(APatchOutsideWhatWasWrittenFails)
  {
    CoreLibrary::ByteWriter tooFar(64);
    tooFar.WriteZeros(8);
    tooFar.PatchU32(5, 1);
    Assert::IsTrue(tooFar.Failed());

    CoreLibrary::ByteWriter tooShort(64);
    tooShort.WriteZeros(7);
    tooShort.PatchU64(0, 1);
    Assert::IsTrue(tooShort.Failed());

    CoreLibrary::ByteWriter wrapping(64);
    wrapping.WriteZeros(8);
    wrapping.PatchU32(static_cast<std::size_t>(-2), 1);
    Assert::IsTrue(wrapping.Failed());
  }
};

} // namespace Neuron::CoreLibraryTests
