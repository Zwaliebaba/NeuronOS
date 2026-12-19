// LibraryTests/CheckedMathTests.cpp
#include "pch.h"
#include "Library/CheckedMath.h"

#include <cstdint>
#include <limits>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LibraryTests
{

namespace
{
constexpr std::uint64_t MAX_U64 = std::numeric_limits<std::uint64_t>::max();
constexpr std::uint64_t UNTOUCHED = 0x5A5A5A5A5A5A5A5Au;
} // namespace

TEST_CLASS(CheckedMathTests)
{
public:
  TEST_METHOD(AddGivesTheSumWhenItFits)
  {
    std::uint64_t sum = UNTOUCHED;
    Assert::IsTrue(Library::CheckedAdd(MAX_U64 - 1, 1, sum));
    Assert::AreEqual<std::uint64_t>(MAX_U64, sum);
    Assert::IsTrue(Library::CheckedAdd(0, 0, sum));
    Assert::AreEqual<std::uint64_t>(0u, sum);
  }

  TEST_METHOD(AddRefusesASumThatWraps)
  {
    std::uint64_t sum = UNTOUCHED;
    Assert::IsFalse(Library::CheckedAdd(MAX_U64, 1, sum));
    Assert::IsFalse(Library::CheckedAdd(1, MAX_U64, sum));
    Assert::IsFalse(Library::CheckedAdd(MAX_U64, MAX_U64, sum));
    Assert::AreEqual<std::uint64_t>(UNTOUCHED, sum);
  }

  TEST_METHOD(MultiplyGivesTheProductWhenItFits)
  {
    std::uint64_t product = UNTOUCHED;
    Assert::IsTrue(Library::CheckedMultiply(0x100000000u, 0xFFFFFFFFu, product));
    Assert::AreEqual<std::uint64_t>(0xFFFFFFFF00000000u, product);
    Assert::IsTrue(Library::CheckedMultiply(0, MAX_U64, product));
    Assert::AreEqual<std::uint64_t>(0u, product);
    Assert::IsTrue(Library::CheckedMultiply(MAX_U64, 1, product));
    Assert::AreEqual<std::uint64_t>(MAX_U64, product);
  }

  TEST_METHOD(MultiplyRefusesAProductThatWraps)
  {
    std::uint64_t product = UNTOUCHED;
    Assert::IsFalse(Library::CheckedMultiply(0x100000000u, 0x100000000u, product));
    Assert::IsFalse(Library::CheckedMultiply(MAX_U64, 2, product));
    Assert::IsFalse(Library::CheckedMultiply(2, MAX_U64, product));
    Assert::AreEqual<std::uint64_t>(UNTOUCHED, product);
  }

  TEST_METHOD(AlignUpRoundsToTheNextMultiple)
  {
    std::uint64_t aligned = UNTOUCHED;
    Assert::IsTrue(Library::CheckedAlignUp(0, 8, aligned));
    Assert::AreEqual<std::uint64_t>(0u, aligned);
    Assert::IsTrue(Library::CheckedAlignUp(1, 8, aligned));
    Assert::AreEqual<std::uint64_t>(8u, aligned);
    Assert::IsTrue(Library::CheckedAlignUp(8, 8, aligned));
    Assert::AreEqual<std::uint64_t>(8u, aligned);
    Assert::IsTrue(Library::CheckedAlignUp(9, 8, aligned));
    Assert::AreEqual<std::uint64_t>(16u, aligned);
    Assert::IsTrue(Library::CheckedAlignUp(MAX_U64 - 7, 8, aligned));
    Assert::AreEqual<std::uint64_t>(MAX_U64 - 7, aligned);
  }

  TEST_METHOD(AlignUpRefusesZeroAndAResultThatWraps)
  {
    std::uint64_t aligned = UNTOUCHED;
    Assert::IsFalse(Library::CheckedAlignUp(5, 0, aligned));
    Assert::IsFalse(Library::CheckedAlignUp(MAX_U64 - 6, 8, aligned));
    Assert::IsFalse(Library::CheckedAlignUp(MAX_U64, 8, aligned));
    Assert::AreEqual<std::uint64_t>(UNTOUCHED, aligned);
  }
};

} // namespace Neuron::LibraryTests
