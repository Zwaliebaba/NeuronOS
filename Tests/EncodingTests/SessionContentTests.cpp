// Tests/EncodingTests/SessionContentTests.cpp
//
// What is inside a sealed datagram, against the bytes of a second writer, and each rule broken once.
#include "pch.h"
#include "Encoding/SessionContent.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Bytes = std::vector<std::uint8_t>;
using Encoding::EncodingFault;
using Encoding::SessionContent;

void RequireContent(std::string_view _sample, const SessionContent& _content)
{
  const auto written = Encoding::WriteSessionContent(_content);
  Assert::IsTrue(written.has_value() && *written == BytesOf(_sample), L"the content is not written as the second writer writes it");
  const auto read = Encoding::ReadSessionContent(*written);
  Assert::IsTrue(read.has_value() && *read == _content);
}

[[nodiscard]] SessionContent ArrivedRanges(const std::vector<Encoding::NumberRange>& _ranges)
{
  return {.items = {Encoding::ArrivedDatagrams{.ranges = _ranges}}};
}

[[nodiscard]] SessionContent OnePiece(std::uint32_t _index, std::uint32_t _count, std::size_t _byteCount)
{
  return {.items = {Encoding::MessagePiece{.message = {}, .index = _index, .count = _count, .bytes = Bytes(_byteCount)}}};
}

} // namespace

TEST_CLASS(SessionContentTests)
{
public:
  TEST_METHOD(TheBytesOfEachItem)
  {
    RequireContent(SAMPLE_CONTENT_OF_EACH_ITEM,
                   {.items = {Encoding::ArrivedDatagrams{.ranges = {{.first = 3, .last = 5}, {.first = 9, .last = 9}}}, Encoding::Ping{},
                              Encoding::MessagePiece{
                                .message = {.isAnswer = true, .number = 6}, .index = 1, .count = 2, .bytes = Bytes(9, std::uint8_t{0xB7})},
                              Encoding::Withdrawal{.message = {.isAnswer = false, .number = 7}}}});
  }

  TEST_METHOD(AFullPieceFillsItsDatagram)
  {
    RequireContent(SAMPLE_CONTENT_OF_A_FULL_PIECE,
                   {.items = {Encoding::MessagePiece{.message = {.isAnswer = false, .number = 7},
                                                     .index = 0,
                                                     .count = 2,
                                                     .bytes = Bytes(Encoding::MESSAGE_PIECE_BYTES, std::uint8_t{0xB8})}}});
    Assert::AreEqual(Encoding::SEALED_CONTENT_BYTES_MAX, BytesOf(SAMPLE_CONTENT_OF_A_FULL_PIECE).size());
  }

  TEST_METHOD(TheBytesOfAGreeting)
  {
    const auto written = Encoding::WriteSessionGreeting({.device = Name(0x11)});
    Assert::IsTrue(written.has_value() && *written == BytesOf(SAMPLE_GREETING));
    const auto read = Encoding::ReadSessionGreeting(*written);
    Assert::IsTrue(read.has_value() && read->device == Name(0x11));
    RequireFault(EncodingFault::NameMissing, Encoding::WriteSessionGreeting({}));

    // The real handshake has another version, so a build with the null cipher refuses it and the other way round.
    Bytes real = *written;
    real[0] = 2;
    RequireFault(EncodingFault::UnsupportedVersion, Encoding::ReadSessionGreeting(real));
  }

  TEST_METHOD(RangesAreInOrderAndApart)
  {
    Assert::IsTrue(Encoding::WriteSessionContent(ArrivedRanges({{.first = 0, .last = 0}, {.first = 2, .last = UINT64_MAX}})).has_value());
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteSessionContent(ArrivedRanges({})));
    RequireFault(EncodingFault::NotInOrder, Encoding::WriteSessionContent(ArrivedRanges({{.first = 2, .last = 1}})));
    RequireFault(EncodingFault::NotInOrder,
                 Encoding::WriteSessionContent(ArrivedRanges({{.first = 0, .last = 1}, {.first = 2, .last = 3}})));
    RequireFault(EncodingFault::NotInOrder,
                 Encoding::WriteSessionContent(ArrivedRanges({{.first = 5, .last = 6}, {.first = 1, .last = 2}})));
    std::vector<Encoding::NumberRange> ranges;
    for (std::uint64_t index = 0; index <= Encoding::ARRIVED_RANGES_MAX; ++index)
    {
      ranges.push_back({.first = index * 2, .last = index * 2});
    }
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteSessionContent(ArrivedRanges(ranges)));
  }

  TEST_METHOD(APieceHasAPlaceAndTheSizeItsPlaceAsksFor)
  {
    Assert::IsTrue(Encoding::WriteSessionContent(OnePiece(0, 1, 1)).has_value());
    Assert::IsTrue(Encoding::WriteSessionContent(OnePiece(Encoding::MESSAGE_PIECES_MAX - 1, Encoding::MESSAGE_PIECES_MAX, 1)).has_value());
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteSessionContent(OnePiece(0, 0, 1)));
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteSessionContent(OnePiece(1, 1, 1)));
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteSessionContent(OnePiece(0, Encoding::MESSAGE_PIECES_MAX + 1, 1)));
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteSessionContent(OnePiece(0, 1, 0)));
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteSessionContent(OnePiece(0, 2, 5)));
  }

  TEST_METHOD(ContentHasAnItemAndACeiling)
  {
    RequireFault(EncodingFault::CountOutOfRange, Encoding::WriteSessionContent({}));
    RequireFault(EncodingFault::TooLarge, Encoding::ReadSessionContent(Bytes(Encoding::SEALED_CONTENT_BYTES_MAX + 1)));
    const Bytes unknownItem{1, 0, 0, 0, 5};
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadSessionContent(unknownItem));
  }

  TEST_METHOD(ContentCutShortOrChangedIsRefusedOrHasOneSpelling)
  {
    const Bytes original = BytesOf(SAMPLE_CONTENT_OF_EACH_ITEM);
    for (std::size_t index = 0; index < original.size(); ++index)
    {
      // A copy, so that AddressSanitizer sees a read past the end.
      const Bytes cut(original.begin(), original.begin() + static_cast<std::ptrdiff_t>(index));
      RequireFault(EncodingFault::Truncated, Encoding::ReadSessionContent(cut));
      for (const std::uint8_t flipped : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}})
      {
        Bytes changed = original;
        changed[index] = static_cast<std::uint8_t>(changed[index] ^ flipped);
        const auto read = Encoding::ReadSessionContent(changed);
        Assert::IsTrue(!read || Encoding::WriteSessionContent(*read) == changed);
      }
    }
  }
};

} // namespace Neuron::EncodingTests
