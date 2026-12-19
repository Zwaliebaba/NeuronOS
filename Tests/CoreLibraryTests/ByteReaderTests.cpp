// Tests/CoreLibraryTests/ByteReaderTests.cpp
#include "pch.h"
#include "CoreLibrary/ByteReader.h"

#include <array>
#include <cstdint>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CoreLibraryTests
{

TEST_CLASS(ByteReaderTests)
{
public:
  TEST_METHOD(ReadsEachWidthInOrder)
  {
    const std::array<std::uint8_t, 15> bytes{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F};
    CoreLibrary::ByteReader reader(bytes);
    std::uint8_t u8 = 0;
    std::uint16_t u16 = 0;
    std::uint32_t u32 = 0;
    std::uint64_t u64 = 0;
    Assert::IsTrue(reader.ReadU8(u8));
    Assert::IsTrue(reader.ReadU16(u16));
    Assert::IsTrue(reader.ReadU32(u32));
    Assert::IsTrue(reader.ReadU64(u64));
    Assert::AreEqual<std::uint32_t>(0x01u, u8);
    Assert::AreEqual<std::uint32_t>(0x0302u, u16);
    Assert::AreEqual<std::uint32_t>(0x07060504u, u32);
    Assert::AreEqual<std::uint64_t>(0x0F0E0D0C0B0A0908u, u64);
    Assert::AreEqual<std::size_t>(15u, reader.PositionBytes());
    Assert::AreEqual<std::size_t>(0u, reader.RemainingBytes());
  }

  TEST_METHOD(AReadPastTheEndFailsAndMovesNothing)
  {
    const std::array<std::uint8_t, 7> bytes{1, 2, 3, 4, 5, 6, 7};
    CoreLibrary::ByteReader reader(bytes);
    std::uint64_t u64 = 0x1111u;
    Assert::IsFalse(reader.ReadU64(u64));
    Assert::AreEqual<std::uint64_t>(0x1111u, u64);
    Assert::AreEqual<std::size_t>(0u, reader.PositionBytes());

    std::uint32_t u32 = 0;
    Assert::IsTrue(reader.ReadU32(u32));
    Assert::IsFalse(reader.ReadU32(u32));
    Assert::AreEqual<std::uint32_t>(0x04030201u, u32);
    std::uint16_t u16 = 0;
    Assert::IsTrue(reader.ReadU16(u16));
    Assert::IsFalse(reader.ReadU16(u16));
    std::uint8_t u8 = 0;
    Assert::IsTrue(reader.ReadU8(u8));
    Assert::IsFalse(reader.ReadU8(u8));
    Assert::AreEqual<std::uint32_t>(7u, u8);
    Assert::AreEqual<std::size_t>(7u, reader.PositionBytes());
  }

  TEST_METHOD(AnEmptyReaderReadsNothing)
  {
    CoreLibrary::ByteReader reader(std::span<const std::uint8_t>{});
    std::uint8_t u8 = 0;
    Assert::IsFalse(reader.ReadU8(u8));
    std::span<const std::uint8_t> none;
    Assert::IsTrue(reader.ReadBytes(0, none));
    Assert::IsTrue(none.empty());
    Assert::IsTrue(reader.SkipZeroPadding(8));
  }

  TEST_METHOD(ReadBytesGivesAViewOfTheSameBytes)
  {
    const std::array<std::uint8_t, 6> bytes{9, 8, 7, 6, 5, 4};
    CoreLibrary::ByteReader reader(bytes);
    std::span<const std::uint8_t> view;
    Assert::IsTrue(reader.ReadBytes(2, view));
    Assert::IsTrue(view.data() == bytes.data());
    Assert::AreEqual<std::size_t>(2u, view.size());
    Assert::IsFalse(reader.ReadBytes(5, view));
    Assert::AreEqual<std::size_t>(2u, view.size());
    Assert::IsTrue(reader.ReadBytes(4, view));
    Assert::IsTrue(view.data() == bytes.data() + 2);
    Assert::AreEqual<std::size_t>(0u, reader.RemainingBytes());
  }

  TEST_METHOD(ReadBytesRefusesACountLargerThanAnyBuffer)
  {
    const std::array<std::uint8_t, 4> bytes{1, 2, 3, 4};
    CoreLibrary::ByteReader reader(bytes);
    std::uint8_t u8 = 0;
    Assert::IsTrue(reader.ReadU8(u8));
    std::span<const std::uint8_t> view;
    Assert::IsFalse(reader.ReadBytes(static_cast<std::size_t>(-1), view));
    Assert::AreEqual<std::size_t>(1u, reader.PositionBytes());
  }

  TEST_METHOD(SkipZeroPaddingStopsAtTheMultiple)
  {
    const std::array<std::uint8_t, 16> bytes{7, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0};
    CoreLibrary::ByteReader reader(bytes);
    Assert::IsTrue(reader.SkipZeroPadding(8));
    Assert::AreEqual<std::size_t>(0u, reader.PositionBytes());
    std::uint8_t u8 = 0;
    Assert::IsTrue(reader.ReadU8(u8));
    Assert::IsTrue(reader.SkipZeroPadding(8));
    Assert::AreEqual<std::size_t>(8u, reader.PositionBytes());
    Assert::IsTrue(reader.ReadU8(u8));
    Assert::AreEqual<std::uint32_t>(5u, u8);
  }

  TEST_METHOD(SkipZeroPaddingRefusesANonZeroByteAShortBufferAndZero)
  {
    const std::array<std::uint8_t, 8> dirty{1, 0, 0, 0, 0, 0, 0, 2};
    CoreLibrary::ByteReader dirtyReader(dirty);
    std::uint8_t u8 = 0;
    Assert::IsTrue(dirtyReader.ReadU8(u8));
    Assert::IsFalse(dirtyReader.SkipZeroPadding(8));
    Assert::AreEqual<std::size_t>(1u, dirtyReader.PositionBytes());
    Assert::IsFalse(dirtyReader.SkipZeroPadding(0));

    const std::array<std::uint8_t, 5> shortBytes{1, 0, 0, 0, 0};
    CoreLibrary::ByteReader shortReader(shortBytes);
    Assert::IsTrue(shortReader.ReadU8(u8));
    Assert::IsFalse(shortReader.SkipZeroPadding(8));
    Assert::AreEqual<std::size_t>(1u, shortReader.PositionBytes());
  }
};

} // namespace Neuron::CoreLibraryTests
