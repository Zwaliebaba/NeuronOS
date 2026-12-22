// Tests/EncodingTests/SignatureRecordTests.cpp
#include "pch.h"
#include "Encoding/Keys.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;

[[nodiscard]] Encoding::SignatureRecord SampleSignatures()
{
  Encoding::SignatureRecord record{.subject = Name(0x94), .groups = {}};
  record.groups.push_back({.keyGroup = *Encoding::NameOf(RootOne()),
                           .signatures = {{.algorithm = 1, .bytes = std::vector<std::uint8_t>(64, std::uint8_t{0x81})}}});
  record.groups.push_back({.keyGroup = *Encoding::NameOf(Pair()),
                           .signatures = {{.algorithm = 1, .bytes = std::vector<std::uint8_t>(64, std::uint8_t{0x82})},
                                          {.algorithm = 7, .bytes = std::vector<std::uint8_t>(100, std::uint8_t{0x83})}}});
  std::ranges::sort(record.groups, {}, &Encoding::GroupSignature::keyGroup);
  return record;
}

} // namespace

TEST_CLASS(SignatureRecordTests)
{
public:
  TEST_METHOD(TheSignaturesOfTwoGroups)
  {
    RequireSample(SAMPLE_SIGNATURES, SampleSignatures(), Encoding::WriteSignatureRecord, Encoding::ReadSignatureRecord);
  }

  TEST_METHOD(AKeyGroupHasAName)
  {
    RequireSameName(SAMPLE_PAIR_NAME, *Encoding::NameOf(Pair()));
  }

  TEST_METHOD(AKeyGroupIsInOrderAndHasAnyAlgorithmButZero)
  {
    Encoding::KeyGroup group = Pair();
    std::ranges::reverse(group.keys);
    RequireFault(EncodingFault::NotInOrder, Encoding::NameOf(group));
    RequireFault(EncodingFault::NotInOrder, Encoding::NameOf({.keys = {Key(1, 1, 32), Key(1, 2, 32)}}));
    RequireFault(EncodingFault::UnknownNumber, Encoding::NameOf({.keys = {Key(0, 1, 32)}}));
    RequireFault(EncodingFault::CountOutOfRange, Encoding::NameOf({.keys = {}}));
    // An algorithm nobody has given a number yet is for whoever uses the key to refuse.
    Assert::IsTrue(Encoding::NameOf({.keys = {Key(0xFFFFFFFFu, 1, 1)}}).has_value());
  }

  TEST_METHOD(KeysAndSignaturesFitUnderTheirCeilingsAndNoHigher)
  {
    Assert::IsTrue(Encoding::NameOf({.keys = {Key(1, 1, Encoding::PUBLIC_KEY_BYTES_MAX)}}).has_value());
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::NameOf({.keys = {Key(1, 1, Encoding::PUBLIC_KEY_BYTES_MAX + 1)}}));
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::NameOf({.keys = {Key(1, 1, 0)}}));

    // Every group and every signature at its largest fits in a record.
    Encoding::SignatureRecord record{.subject = Name(1), .groups = {}};
    for (std::uint8_t group = 1; group <= Encoding::SIGNING_GROUPS_MAX; ++group)
    {
      Encoding::GroupSignature signatures{.keyGroup = Name(group), .signatures = {}};
      for (std::uint32_t algorithm = 1; algorithm <= Encoding::KEY_GROUP_KEYS_MAX; ++algorithm)
      {
        signatures.signatures.push_back(
          {.algorithm = algorithm, .bytes = std::vector<std::uint8_t>(Encoding::SIGNATURE_BYTES_MAX, std::uint8_t{1})});
      }
      record.groups.push_back(signatures);
    }
    const auto bytes = Encoding::WriteSignatureRecord(record);
    Assert::IsTrue(bytes.has_value());
    const auto read = Encoding::ReadSignatureRecord(*bytes);
    Assert::IsTrue(read.has_value() && *read == record);

    record.groups[0].signatures[0].bytes.push_back(1);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteSignatureRecord(record));
  }

  TEST_METHOD(GroupsAreInOneOrder)
  {
    Encoding::SignatureRecord record = SampleSignatures();
    std::ranges::reverse(record.groups);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteSignatureRecord(record));
    record.groups.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteSignatureRecord(record));
  }
};

} // namespace Neuron::EncodingTests
