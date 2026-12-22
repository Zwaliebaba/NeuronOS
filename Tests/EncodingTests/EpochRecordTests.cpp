// Tests/EncodingTests/EpochRecordTests.cpp
#include "pch.h"
#include "Encoding/EpochKey.h"
#include "Crypto/KeyWrap.h"
#include "Encoding/EpochRecord.h"
#include "Encoding/Keys.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Crypto::HashKind;
using Encoding::EncodingFault;

[[nodiscard]] Encoding::WrappedKey Wrap(std::uint8_t _group, std::uint32_t _algorithm, std::uint8_t _fill, std::size_t _byteCount)
{
  return {.keyGroup = Name(_group), .algorithm = _algorithm, .bytes = std::vector<std::uint8_t>(_byteCount, _fill)};
}

[[nodiscard]] Encoding::EpochRecord SampleEpoch()
{
  return {.head = {.object = Name(0x68),
                   .signer = Signer(),
                   .place = {.number = 8, .previous = Name(0x61)},
                   .position = Position(),
                   .hostingDecisions = {Name(0xB1), Name(0xB2)},
                   .keyCommitment = Name(0xB3)},
          .recovery = Wrap(0xC1, 257, 0xD1, 40),
          .readers = {Wrap(0xC0, 257, 0xD2, 40), Wrap(0xC2, 300, 0xD3, 7)}};
}

[[nodiscard]] Encoding::KeyGrant SampleGrant()
{
  return {.head = {.epoch = Name(0xA2),
                   .signer = Signer(),
                   .place = {.number = 9, .previous = Name(0x61)},
                   .position = Position(),
                   .hostingDecision = Name(0xB1)},
          .reader = Wrap(0xC3, 257, 0xD4, 40)};
}

[[nodiscard]] Crypto::Hash256 ContextOf(const auto& _head)
{
  const auto context = Encoding::WrapContextOf(_head);
  Assert::IsTrue(context.has_value());
  return *context;
}

[[nodiscard]] Encoding::EpochKey TestKey(std::uint8_t _fill)
{
  Encoding::EpochKey key;
  std::ranges::fill(key.Fill(), _fill);
  return key;
}

[[nodiscard]] std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> Seed(std::uint8_t _fill)
{
  std::array<std::uint8_t, Crypto::XWING_SEED_BYTES> seed{};
  seed.fill(_fill);
  return seed;
}

[[nodiscard]] std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> Random()
{
  std::array<std::uint8_t, Crypto::XWING_RANDOM_BYTES> random{};
  random.fill(0x5A);
  return random;
}

[[nodiscard]] Encoding::KeyGroup GroupOf(const Crypto::XWingPrivateKey& _key)
{
  const auto bytes = _key.PublicKey();
  return {.keys = {{.algorithm = Crypto::WRAP_ALGORITHM_XWING, .bytes = std::vector<std::uint8_t>(bytes.begin(), bytes.end())}}};
}

} // namespace

TEST_CLASS(EpochRecordTests)
{
public:
  TEST_METHOD(TheRecordOfAnEpoch)
  {
    RequireSample(SAMPLE_EPOCH, SAMPLE_EPOCH_HASH, HashKind::EpochRecord, SampleEpoch(), Encoding::WriteEpochRecord,
                  Encoding::ReadEpochRecord);
  }

  TEST_METHOD(AGrantToOneMoreReader)
  {
    RequireSample(SAMPLE_GRANT, SAMPLE_GRANT_HASH, HashKind::KeyGrant, SampleGrant(), Encoding::WriteKeyGrant, Encoding::ReadKeyGrant);
  }

  TEST_METHOD(WhatAWrapIsBoundTo)
  {
    RequireSameName(SAMPLE_EPOCH_CONTEXT, ContextOf(SampleEpoch().head));
    RequireSameName(SAMPLE_GRANT_CONTEXT, ContextOf(SampleGrant().head));
    Encoding::EpochHead head = SampleEpoch().head;
    head.object = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WrapContextOf(head));
  }

  TEST_METHOD(ReadersAreASetWithoutTheRecoveryKey)
  {
    Encoding::EpochRecord record = SampleEpoch();
    std::ranges::reverse(record.readers);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteEpochRecord(record));

    record = SampleEpoch();
    record.readers[1] = record.readers[0];
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteEpochRecord(record));

    record = SampleEpoch();
    record.readers[1].keyGroup = record.recovery.keyGroup;
    RequireFault(EncodingFault::Contradiction, Encoding::WriteEpochRecord(record));

    record.readers.clear();
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteEpochRecord(record));
  }

  TEST_METHOD(AnEpochLeavesNothingUnsaid)
  {
    Encoding::EpochRecord record = SampleEpoch();
    record.head.keyCommitment = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteEpochRecord(record));

    record = SampleEpoch();
    record.recovery = {};
    RequireFault(EncodingFault::NameMissing, Encoding::WriteEpochRecord(record));

    record = SampleEpoch();
    record.recovery.algorithm = 0;
    RequireFault(EncodingFault::UnknownNumber, Encoding::WriteEpochRecord(record));

    record = SampleEpoch();
    record.recovery.bytes.clear();
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteEpochRecord(record));

    record = SampleEpoch();
    std::ranges::reverse(record.head.hostingDecisions);
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteEpochRecord(record));

    record = SampleEpoch();
    record.head.place = {};
    RequireFault(EncodingFault::BadLink, Encoding::WriteEpochRecord(record));
  }

  TEST_METHOD(TheLargestEpochFits)
  {
    Encoding::EpochRecord record = SampleEpoch();
    const auto names = [](std::size_t _count)
    {
      std::vector<Crypto::Hash256> list(_count, Name(0x01));
      for (std::size_t index = 0; index < _count; ++index)
      {
        list[index][1] = static_cast<std::uint8_t>(index);
      }
      return list;
    };
    record.head.position = names(Encoding::LOG_POSITION_EVENTS_MAX);
    record.head.hostingDecisions = names(Encoding::EPOCH_HOSTING_DECISIONS_MAX);
    record.recovery = Wrap(0xC1, 257, 0xD1, Encoding::WRAPPED_KEY_BYTES_MAX);
    record.readers.clear();
    for (const Crypto::Hash256& group : names(Encoding::EPOCH_READERS_MAX))
    {
      record.readers.push_back({.keyGroup = group, .algorithm = 257, .bytes = record.recovery.bytes});
    }
    Assert::IsTrue(Encoding::WriteEpochRecord(record).has_value());

    Encoding::KeyGrant grant = SampleGrant();
    grant.head.position = record.head.position;
    grant.reader = record.recovery;
    Assert::IsTrue(Encoding::WriteKeyGrant(grant).has_value());

    record.recovery.bytes.push_back(0);
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteEpochRecord(record));
  }

  TEST_METHOD(EveryReaderGetsTheKeyOut)
  {
    const Crypto::XWingPrivateKey device(Seed(1));
    const Crypto::XWingPrivateKey recovery(Seed(2));
    const Encoding::EpochKey key = TestKey(7);
    Encoding::EpochHead head = SampleEpoch().head;
    head.keyCommitment = Crypto::CommitToEpochKey(key);
    const Crypto::Hash256 context = ContextOf(head);
    for (const Crypto::XWingPrivateKey* reader : {&device, &recovery})
    {
      const auto wrap = Require(Encoding::WrapEpochKey(context, GroupOf(*reader), key, Random()));
      Assert::IsTrue(wrap.keyGroup == *Encoding::NameOf(GroupOf(*reader)));
      const auto opened = Require(Encoding::OpenEpochKey(context, head.keyCommitment, *reader, wrap));
      Assert::IsTrue(std::ranges::equal(opened.View(), key.View()));

      const Crypto::XWingPrivateKey& other = reader == &device ? recovery : device;
      Assert::IsFalse(Encoding::OpenEpochKey(context, head.keyCommitment, other, wrap).has_value());
    }
  }

  TEST_METHOD(AWrapOpensOnlyWhereItWasMadeFor)
  {
    const Crypto::XWingPrivateKey reader(Seed(1));
    const Encoding::EpochKey key = TestKey(7);
    const Crypto::Hash256 commitment = Crypto::CommitToEpochKey(key);
    const Encoding::EpochHead head = SampleEpoch().head;
    const auto wrap = Require(Encoding::WrapEpochKey(ContextOf(head), GroupOf(reader), key, Random()));

    Encoding::EpochHead other = head;
    other.object = Name(0x69);
    Assert::IsFalse(Encoding::OpenEpochKey(ContextOf(other), commitment, reader, wrap).has_value());
    other = head;
    other.position.pop_back();
    Assert::IsFalse(Encoding::OpenEpochKey(ContextOf(other), commitment, reader, wrap).has_value());
    Assert::IsFalse(Encoding::OpenEpochKey(ContextOf(SampleGrant().head), commitment, reader, wrap).has_value());
  }

  TEST_METHOD(AnotherKeyThanTheRecordCommitsToIsRefused)
  {
    const Crypto::XWingPrivateKey reader(Seed(1));
    const Crypto::Hash256 context = ContextOf(SampleEpoch().head);
    const auto wrap = Require(Encoding::WrapEpochKey(context, GroupOf(reader), TestKey(8), Random()));
    Assert::IsFalse(Encoding::OpenEpochKey(context, Crypto::CommitToEpochKey(TestKey(7)), reader, wrap).has_value());
  }

  TEST_METHOD(OnlyOneXWingKeyIsWrappedFor)
  {
    const Crypto::XWingPrivateKey reader(Seed(1));
    const Encoding::EpochKey key = TestKey(7);
    const Crypto::Hash256 context = ContextOf(SampleEpoch().head);
    const Encoding::KeyGroup group = GroupOf(reader);

    Encoding::KeyGroup changed = group;
    changed.keys.push_back(Key(258, 1, 32));
    Assert::IsFalse(Encoding::WrapEpochKey(context, changed, key, Random()).has_value());
    changed = group;
    changed.keys[0].algorithm = 256;
    Assert::IsFalse(Encoding::WrapEpochKey(context, changed, key, Random()).has_value());
    changed = group;
    changed.keys[0].bytes.pop_back();
    Assert::IsFalse(Encoding::WrapEpochKey(context, changed, key, Random()).has_value());
    Assert::IsFalse(Encoding::WrapEpochKey(context, {.keys = {}}, key, Random()).has_value());

    const auto wrap = Require(Encoding::WrapEpochKey(context, group, key, Random()));
    Encoding::WrappedKey unknown = wrap;
    unknown.algorithm = 256;
    Assert::IsFalse(Encoding::OpenEpochKey(context, Crypto::CommitToEpochKey(key), reader, unknown).has_value());
    unknown = wrap;
    unknown.bytes.pop_back();
    Assert::IsFalse(Encoding::OpenEpochKey(context, Crypto::CommitToEpochKey(key), reader, unknown).has_value());
  }
};

} // namespace Neuron::EncodingTests
