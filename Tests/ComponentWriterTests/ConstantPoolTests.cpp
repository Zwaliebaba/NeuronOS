// Tests/ComponentWriterTests/ConstantPoolTests.cpp
//
// The constants section as a front builds it: equal numbers asked for share an entry, an entry added as it is stays
// where it was put, and a full pool takes no more.
#include "pch.h"
#include "Tools/ComponentWriter/ConstantPool.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ComponentWriterTests
{

namespace
{

using ComponentWriter::ConstantPool;

[[nodiscard]] std::uint32_t IndexIn(ConstantPool& _pool, std::uint64_t _value)
{
  std::uint32_t index = std::numeric_limits<std::uint32_t>::max();
  Assert::IsTrue(_pool.IndexOf(_value, index), L"the pool must have room");
  return index;
}

[[nodiscard]] std::vector<std::uint64_t> Copy(std::span<const std::uint64_t> _entries)
{
  return std::vector<std::uint64_t>(_entries.begin(), _entries.end());
}

} // namespace

TEST_CLASS(ConstantPoolTests)
{
public:
  TEST_METHOD(EqualNumbersShareOneEntry)
  {
    ConstantPool pool(16);
    Assert::IsTrue(pool.Entries().empty());
    Assert::AreEqual(std::uint32_t{0}, IndexIn(pool, 0x1122334455667788u));
    Assert::AreEqual(std::uint32_t{1}, IndexIn(pool, 0));
    Assert::AreEqual(std::uint32_t{0}, IndexIn(pool, 0x1122334455667788u));
    Assert::AreEqual(std::uint32_t{2}, IndexIn(pool, 0xFFFFFFFFFFFFFFFFu));
    Assert::AreEqual(std::uint32_t{1}, IndexIn(pool, 0));
    Assert::IsTrue(Copy(pool.Entries()) == std::vector<std::uint64_t>{0x1122334455667788u, 0, 0xFFFFFFFFFFFFFFFFu});
  }

  TEST_METHOD(AnEntryAddedAsItIsStaysWhereItWasPut)
  {
    // The same number twice, as a constants section written by hand may have it.
    ConstantPool pool(16);
    Assert::IsTrue(pool.Add(7));
    Assert::IsTrue(pool.Add(9));
    Assert::IsTrue(pool.Add(7));
    Assert::IsTrue(Copy(pool.Entries()) == std::vector<std::uint64_t>{7, 9, 7});
    // A number asked for is found at the first entry that holds it, and a new one goes after them all.
    Assert::AreEqual(std::uint32_t{0}, IndexIn(pool, 7));
    Assert::AreEqual(std::uint32_t{1}, IndexIn(pool, 9));
    Assert::AreEqual(std::uint32_t{3}, IndexIn(pool, 8));
    Assert::AreEqual(std::size_t{4}, pool.Entries().size());
  }

  TEST_METHOD(AFullPoolTakesNoMore)
  {
    ConstantPool pool(2);
    Assert::AreEqual(std::uint32_t{0}, IndexIn(pool, 5));
    Assert::IsTrue(pool.Add(6));
    std::uint32_t index = 77;
    Assert::IsFalse(pool.IndexOf(8, index));
    Assert::AreEqual(std::uint32_t{77}, index, L"nothing is written for a number that got no place");
    Assert::IsFalse(pool.Add(8));
    Assert::IsFalse(pool.Add(5));
    Assert::AreEqual(std::size_t{2}, pool.Entries().size());
    // What is there is still found.
    Assert::AreEqual(std::uint32_t{0}, IndexIn(pool, 5));
    Assert::AreEqual(std::uint32_t{1}, IndexIn(pool, 6));

    ConstantPool none(0);
    Assert::IsFalse(none.Add(1));
    Assert::IsFalse(none.IndexOf(1, index));
    Assert::IsTrue(none.Entries().empty());
  }
};

} // namespace Neuron::ComponentWriterTests
