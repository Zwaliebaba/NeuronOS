// Tests/EncodingTests/PieceAssemblyTests.cpp
#include "pch.h"
#include "CppUnitTest.h"
#include "Encoding/PieceAssembly.h"

#include <cstddef>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Bytes = std::vector<std::uint8_t>;

} // namespace

TEST_CLASS(PieceAssemblyTests)
{
public:
  TEST_METHOD(PiecesInAnyOrderGiveTheMessage)
  {
    Encoding::PieceAssembly assembly(3, 2);
    Assert::IsTrue(assembly.Add(2, Bytes{5}));
    Assert::IsTrue(assembly.Add(0, Bytes{1, 2}));
    Assert::IsFalse(assembly.IsWhole());
    Assert::IsTrue(assembly.TakeMessage().empty());
    Assert::IsTrue(assembly.Add(1, Bytes{3, 4}));
    Assert::IsTrue(assembly.IsWhole());
    Assert::IsTrue(assembly.TakeMessage() == Bytes{1, 2, 3, 4, 5});
  }

  TEST_METHOD(APieceThatComesTwiceChangesNothing)
  {
    Encoding::PieceAssembly assembly(2, 2);
    Assert::IsTrue(assembly.Add(0, Bytes{1, 2}));
    Assert::IsTrue(assembly.Add(0, Bytes{9, 9}));
    Assert::IsFalse(assembly.IsWhole());
    Assert::IsTrue(assembly.Add(1, Bytes{3, 4}));
    Assert::IsTrue(assembly.TakeMessage() == Bytes{1, 2, 3, 4});
  }

  TEST_METHOD(APieceThatDoesNotFitIsRefused)
  {
    Encoding::PieceAssembly assembly(2, 2);
    Assert::IsFalse(assembly.Add(2, Bytes{1}));
    Assert::IsFalse(assembly.Add(0, Bytes{1}));
    Assert::IsFalse(assembly.Add(1, Bytes{}));
    Assert::IsFalse(assembly.Add(1, Bytes{1, 2, 3}));
    Assert::AreEqual(std::size_t{4}, assembly.HeldBytes());
    Assert::AreEqual(std::uint32_t{2}, assembly.PieceCount());
  }
};

} // namespace Neuron::EncodingTests
