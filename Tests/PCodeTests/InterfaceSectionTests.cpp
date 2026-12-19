// Tests/PCodeTests/InterfaceSectionTests.cpp
#include "pch.h"
#include "PCode/InterfaceSection.h"
#include "Tests/PCodeTests/DescriptionBytes.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PCodeTests
{

namespace
{

PCode::InterfaceSectionFault Read(const Bytes& _bytes, std::vector<PCode::InterfaceSectionEntry>& _outEntries)
{
  return PCode::ReadInterfaceSection(_bytes, _outEntries);
}

void ExpectFault(PCode::InterfaceSectionFault _expected, const Bytes& _bytes)
{
  std::vector<PCode::InterfaceSectionEntry> entries;
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(Read(_bytes, entries)));
}

// Two interfaces: one imported whose description is 5 bytes, so 3 bytes fill it up, and one exported of 8 bytes,
// which needs none. The reader does not look inside a description, so these are not ones.
Bytes TwoEntries()
{
  return Join({U32(2), U32(0), U32(1), U32(5), Bytes{1, 2, 3, 4, 5}, Bytes{0, 0, 0}, U32(2), U32(8), Bytes{9, 8, 7, 6, 5, 4, 3, 2}});
}

} // namespace

TEST_CLASS(InterfaceSectionTests)
{
public:
  TEST_METHOD(ASectionSplitsIntoItsEntries)
  {
    const Bytes bytes = TwoEntries();
    std::vector<PCode::InterfaceSectionEntry> entries;
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::InterfaceSectionFault::None), static_cast<std::uint32_t>(Read(bytes, entries)));
    Assert::AreEqual<std::size_t>(2, entries.size());
    Assert::IsTrue(entries[0].role == PCode::InterfaceRole::Imported);
    Assert::AreEqual<std::size_t>(5, entries[0].description.size());
    Assert::AreEqual<std::uint32_t>(1, entries[0].description[0]);
    Assert::AreEqual<std::uint32_t>(5, entries[0].description[4]);
    Assert::IsTrue(entries[1].role == PCode::InterfaceRole::Exported);
    Assert::AreEqual<std::size_t>(8, entries[1].description.size());
    Assert::AreEqual<std::uint32_t>(9, entries[1].description[0]);
  }

  TEST_METHOD(ASectionOfNoInterfacesIsEightBytes)
  {
    std::vector<PCode::InterfaceSectionEntry> entries;
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::InterfaceSectionFault::None),
                     static_cast<std::uint32_t>(Read(Join({U32(0), U32(0)}), entries)));
    Assert::AreEqual<std::size_t>(0, entries.size());
  }

  TEST_METHOD(EveryWayOfCuttingItShortIsTruncated)
  {
    const Bytes bytes = TwoEntries();
    for (std::size_t length = 0; length < bytes.size(); ++length)
    {
      const std::span<const std::uint8_t> prefix(bytes.data(), length);
      std::vector<PCode::InterfaceSectionEntry> entries;
      Assert::AreEqual(static_cast<std::uint32_t>(PCode::InterfaceSectionFault::Truncated),
                       static_cast<std::uint32_t>(PCode::ReadInterfaceSection(prefix, entries)));
    }
  }

  TEST_METHOD(ACountAboveTheCeilingIsRefusedBeforeAnEntryIsRead)
  {
    // The ceiling is 65,536. The count is refused for what it says, whether or not the entries are there.
    ExpectFault(PCode::InterfaceSectionFault::TooManyEntries, Join({U32(65537), U32(0)}));
    ExpectFault(PCode::InterfaceSectionFault::TooManyEntries, Join({U32(0xFFFFFFFFu), U32(0)}));
    ExpectFault(PCode::InterfaceSectionFault::TooManyEntries, Join({U32(65537), U32(0), Bytes(std::size_t{65537} * 8, 0)}));
    // What must be zero is looked at first.
    ExpectFault(PCode::InterfaceSectionFault::ZeroNotZero, Join({U32(65537), U32(1)}));

    // Exactly at the ceiling, every entry is read: 65,536 entries of no description, each of role 1.
    Bytes atCeiling = Join({U32(65536), U32(0)});
    for (std::uint32_t index = 0; index < 65536; ++index)
    {
      const Bytes entry = Join({U32(1), U32(0)});
      atCeiling.insert(atCeiling.end(), entry.begin(), entry.end());
    }
    std::vector<PCode::InterfaceSectionEntry> entries;
    Assert::AreEqual(static_cast<std::uint32_t>(PCode::InterfaceSectionFault::None), static_cast<std::uint32_t>(Read(atCeiling, entries)));
    Assert::AreEqual(std::size_t{65536}, entries.size());
  }

  TEST_METHOD(ACountLargerThanTheSectionIsTruncated)
  {
    ExpectFault(PCode::InterfaceSectionFault::Truncated, Join({U32(1), U32(0)}));
    ExpectFault(PCode::InterfaceSectionFault::Truncated, Join({U32(65536), U32(0)}));
    // Two entries stated, and room for one and seven bytes more.
    ExpectFault(PCode::InterfaceSectionFault::Truncated, Join({U32(2), U32(0), U32(1), U32(0), Bytes(7, 0)}));
    ExpectFault(PCode::InterfaceSectionFault::Truncated, Join({U32(1), U32(0), U32(1), U32(0xFFFFFFFFu), Bytes{1, 2, 3, 4}}));
  }

  TEST_METHOD(TheFieldAfterTheCountIsZero)
  {
    ExpectFault(PCode::InterfaceSectionFault::ZeroNotZero, Join({U32(0), U32(1)}));
  }

  TEST_METHOD(ARoleIsImportedExportedOrNamed)
  {
    for (std::uint32_t role = 1; role <= 3; ++role)
    {
      ExpectFault(PCode::InterfaceSectionFault::None, Join({U32(1), U32(0), U32(role), U32(0)}));
    }
    ExpectFault(PCode::InterfaceSectionFault::BadRole, Join({U32(1), U32(0), U32(0), U32(0)}));
    ExpectFault(PCode::InterfaceSectionFault::BadRole, Join({U32(1), U32(0), U32(4), U32(0)}));
    ExpectFault(PCode::InterfaceSectionFault::BadRole, Join({U32(1), U32(0), U32(0x101), U32(0)}));
  }

  TEST_METHOD(TheBytesThatFillUpToEightAreZero)
  {
    for (std::size_t dirty = 0; dirty < 3; ++dirty)
    {
      Bytes padding{0, 0, 0};
      padding[dirty] = 1;
      ExpectFault(PCode::InterfaceSectionFault::PaddingNotZero, Join({U32(1), U32(0), U32(1), U32(5), Bytes{1, 2, 3, 4, 5}, padding}));
    }
  }

  TEST_METHOD(BytesAfterTheLastEntryAreRefused)
  {
    ExpectFault(PCode::InterfaceSectionFault::TrailingBytes, Join({TwoEntries(), U8(0)}));
    ExpectFault(PCode::InterfaceSectionFault::TrailingBytes, Join({U32(0), U32(0), Bytes(8, 0)}));
  }
};

} // namespace Neuron::PCodeTests
