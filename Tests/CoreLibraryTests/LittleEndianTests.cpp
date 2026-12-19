// Tests/CoreLibraryTests/LittleEndianTests.cpp
#include "pch.h"
#include "CoreLibrary/LittleEndian.h"

#include <array>
#include <cstdint>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CoreLibraryTests
{

TEST_CLASS(LittleEndianTests)
{
public:
  TEST_METHOD(LoadsTheLowByteFirst)
  {
    const std::array<std::uint8_t, 8> bytes{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x88};
    Assert::AreEqual<std::uint32_t>(0x0201u, CoreLibrary::LoadLe16(bytes.data()));
    Assert::AreEqual<std::uint32_t>(0x04030201u, CoreLibrary::LoadLe32(bytes.data()));
    Assert::AreEqual<std::uint64_t>(0x8807060504030201u, CoreLibrary::LoadLe64(bytes.data()));
  }

  TEST_METHOD(LoadsAtAnOddAddress)
  {
    const std::array<std::uint8_t, 9> bytes{0xEE, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    Assert::AreEqual<std::uint32_t>(0xFFFFu, CoreLibrary::LoadLe16(bytes.data() + 1));
    Assert::AreEqual<std::uint32_t>(0xFFFFFFFFu, CoreLibrary::LoadLe32(bytes.data() + 1));
    Assert::AreEqual<std::uint64_t>(0xFFFFFFFFFFFFFFFFu, CoreLibrary::LoadLe64(bytes.data() + 1));
  }

  TEST_METHOD(StoresTheLowByteFirst)
  {
    std::array<std::uint8_t, 8> bytes{};
    CoreLibrary::StoreLe16(bytes.data(), 0xA1B2u);
    Assert::IsTrue(bytes == std::array<std::uint8_t, 8>{0xB2, 0xA1, 0, 0, 0, 0, 0, 0});
    CoreLibrary::StoreLe32(bytes.data(), 0xA1B2C3D4u);
    Assert::IsTrue(bytes == std::array<std::uint8_t, 8>{0xD4, 0xC3, 0xB2, 0xA1, 0, 0, 0, 0});
    CoreLibrary::StoreLe64(bytes.data(), 0x0102030405060708u);
    Assert::IsTrue(bytes == std::array<std::uint8_t, 8>{0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01});
  }

  TEST_METHOD(StoreWritesOnlyItsOwnBytes)
  {
    std::array<std::uint8_t, 6> bytes{0x11, 0x11, 0x11, 0x11, 0x11, 0x11};
    CoreLibrary::StoreLe32(bytes.data() + 1, 0u);
    Assert::IsTrue(bytes == std::array<std::uint8_t, 6>{0x11, 0, 0, 0, 0, 0x11});
  }

  TEST_METHOD(WhatIsStoredLoadsBack)
  {
    std::array<std::uint8_t, 8> bytes{};
    CoreLibrary::StoreLe64(bytes.data(), 0x8000000000000001u);
    Assert::AreEqual<std::uint64_t>(0x8000000000000001u, CoreLibrary::LoadLe64(bytes.data()));
  }
};

} // namespace Neuron::CoreLibraryTests
