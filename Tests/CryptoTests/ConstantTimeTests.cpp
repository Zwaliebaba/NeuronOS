// Tests/CryptoTests/ConstantTimeTests.cpp
//
// These check the answer. That the time does not depend on the contents is a property of how the routine is written,
// and no test here measures it (AGENTS.md R15: review checks for it).
#include "pch.h"
#include "Crypto/ConstantTime.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

TEST_CLASS(ConstantTimeTests)
{
public:
  TEST_METHOD(EqualRunsAreEqual)
  {
    const std::array<std::uint8_t, 32> left{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 0xFF};
    const std::array<std::uint8_t, 32> right = left;
    Assert::IsTrue(Crypto::ConstantTimeEqual(left, right));
    Assert::IsTrue(Crypto::ConstantTimeEqual({}, {}));
  }

  TEST_METHOD(ADifferenceInAnyOneByteIsSeen)
  {
    const std::array<std::uint8_t, 32> left{};
    for (std::size_t index = 0; index < left.size(); ++index)
    {
      std::array<std::uint8_t, 32> right{};
      right[index] = 0x01;
      Assert::IsFalse(Crypto::ConstantTimeEqual(left, right));
      right[index] = 0x80;
      Assert::IsFalse(Crypto::ConstantTimeEqual(left, right));
    }
  }

  TEST_METHOD(DifferencesDoNotCancel)
  {
    const std::array<std::uint8_t, 4> left{0x01, 0x01, 0x00, 0x00};
    const std::array<std::uint8_t, 4> right{0x00, 0x00, 0x01, 0x01};
    Assert::IsFalse(Crypto::ConstantTimeEqual(left, right));
  }

  TEST_METHOD(RunsOfDifferentSizesAreNeverEqual)
  {
    const std::array<std::uint8_t, 4> longer{};
    const std::array<std::uint8_t, 3> shorter{};
    Assert::IsFalse(Crypto::ConstantTimeEqual(longer, shorter));
    Assert::IsFalse(Crypto::ConstantTimeEqual(shorter, longer));
    Assert::IsFalse(Crypto::ConstantTimeEqual(longer, {}));
  }
};

} // namespace Neuron::CryptoTests
