// Tests/EncodingTests/DatagramTests.cpp
//
// The datagrams of ADR-052 against the bytes of a second writer, and each rule broken once.
#include "pch.h"
#include "Encoding/Datagram.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Bytes = std::vector<std::uint8_t>;
using Encoding::EncodingFault;

constexpr Encoding::ConnectionId STARTER_ID = 0x0102030405060708;
constexpr Encoding::ConnectionId ANSWERER_ID = 0x1112131415161718;

constexpr std::string_view EVERY_DATAGRAM[] = {
  SAMPLE_KNOCK, SAMPLE_COOKIE, SAMPLE_HELLO_FIRST_PIECE, SAMPLE_HELLO_LAST_PIECE, SAMPLE_REPLY_PIECE, SAMPLE_FINISH_PIECE, SAMPLE_SEALED,
  SAMPLE_SEEK,  SAMPLE_HERE};

[[nodiscard]] Encoding::Cookie SampleCookie()
{
  Encoding::Cookie cookie{};
  cookie.fill(0xB1);
  return cookie;
}

void RequireBytes(std::string_view _sample, const Encoding::Datagram& _datagram)
{
  const auto written = Encoding::WriteDatagram(_datagram);
  Assert::IsTrue(written.has_value() && *written == BytesOf(_sample), L"the datagram is not written as the second writer writes it");
  const auto read = Encoding::ReadDatagram(*written);
  Assert::IsTrue(read.has_value() && read->index() == _datagram.index(), L"the datagram is not read back as its kind");
  Assert::IsTrue(Encoding::WriteDatagram(*read) == written, L"what was read is not written back as the same bytes");
}

} // namespace

TEST_CLASS(DatagramTests)
{
public:
  TEST_METHOD(TheBytesOfEachKind)
  {
    RequireBytes(SAMPLE_KNOCK, Encoding::KnockDatagram{.starterId = STARTER_ID});
    RequireBytes(SAMPLE_COOKIE, Encoding::CookieDatagram{.starterId = STARTER_ID, .cookie = SampleCookie()});
    const Bytes first(Encoding::HELLO_PIECE_BYTES, std::uint8_t{0xB2});
    RequireBytes(
      SAMPLE_HELLO_FIRST_PIECE,
      Encoding::HelloDatagram{.starterId = STARTER_ID, .cookie = SampleCookie(), .place = {.index = 0, .count = 2}, .piece = first});
    const Bytes last(61, std::uint8_t{0xB3});
    RequireBytes(
      SAMPLE_HELLO_LAST_PIECE,
      Encoding::HelloDatagram{.starterId = STARTER_ID, .cookie = SampleCookie(), .place = {.index = 1, .count = 2}, .piece = last});
    const Bytes reply(5, std::uint8_t{0xB4});
    RequireBytes(
      SAMPLE_REPLY_PIECE,
      Encoding::ReplyDatagram{.starterId = STARTER_ID, .answererId = ANSWERER_ID, .place = {.index = 0, .count = 1}, .piece = reply});
    const Bytes finish(Encoding::FINISH_PIECE_BYTES, std::uint8_t{0xB5});
    RequireBytes(SAMPLE_FINISH_PIECE,
                 Encoding::FinishDatagram{.answererId = ANSWERER_ID, .place = {.index = 1, .count = 3}, .piece = finish});
    const Bytes sealed(Crypto::AEAD_TAG_BYTES + 1, std::uint8_t{0xB6});
    RequireBytes(SAMPLE_SEALED,
                 Encoding::SealedDatagram{.receiverId = ANSWERER_ID, .keyPhase = 9, .number = 0x2122232425262728, .sealed = sealed});
    Encoding::PlaceName place{};
    for (std::size_t index = 0; index != place.size(); ++index)
    {
      place[index] = static_cast<std::uint8_t>(0x70 + index);
    }
    RequireBytes(SAMPLE_SEEK, Encoding::SeekDatagram{.askingId = STARTER_ID, .place = place});
    RequireBytes(SAMPLE_HERE, Encoding::HereDatagram{.askingId = STARTER_ID, .place = place});
    // An answer about a place goes to an address that nobody has shown to be real, so it is as long as the question.
    Assert::AreEqual(BytesOf(SAMPLE_SEEK).size(), BytesOf(SAMPLE_HERE).size());
    Assert::AreEqual(Encoding::PLACE_DATAGRAM_BYTES, BytesOf(SAMPLE_HERE).size());
  }

  TEST_METHOD(ASealedHeaderIsWhatTheDatagramBeginsWith)
  {
    const auto header = Encoding::SealedHeader({.receiverId = ANSWERER_ID, .keyPhase = 9, .number = 0x2122232425262728, .sealed = {}});
    const Bytes datagram = BytesOf(SAMPLE_SEALED);
    Assert::IsTrue(std::ranges::equal(header, std::span(datagram).first(header.size())));
  }

  TEST_METHOD(ADatagramCutShortIsRefusedOrIsAShorterOne)
  {
    for (const std::string_view sample : EVERY_DATAGRAM)
    {
      const Bytes bytes = BytesOf(sample);
      for (std::size_t length = 0; length < bytes.size(); ++length)
      {
        // A copy, so that AddressSanitizer sees a read past the end.
        const Bytes cut(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
        const auto read = Encoding::ReadDatagram(cut);
        Assert::IsTrue(!read || Encoding::WriteDatagram(*read) == cut);
      }
      const Bytes head(bytes.begin(), bytes.begin() + Encoding::DATAGRAM_HEAD_BYTES);
      Assert::IsFalse(Encoding::ReadDatagram(head).has_value());
    }
  }

  TEST_METHOD(WhatIsAcceptedHasOneSpelling)
  {
    for (const std::string_view sample : EVERY_DATAGRAM)
    {
      const Bytes original = BytesOf(sample);
      for (std::size_t index = 0; index < original.size(); ++index)
      {
        for (const std::uint8_t flipped : {std::uint8_t{0x01}, std::uint8_t{0x80}, std::uint8_t{0xFF}})
        {
          Bytes changed = original;
          changed[index] = static_cast<std::uint8_t>(changed[index] ^ flipped);
          const auto read = Encoding::ReadDatagram(changed);
          Assert::IsTrue(!read || Encoding::WriteDatagram(*read) == changed);
        }
      }
    }
  }

  TEST_METHOD(AnotherVersionIsUnsupportedWhateverFollows)
  {
    for (const std::string_view sample : EVERY_DATAGRAM)
    {
      Bytes bytes = BytesOf(sample);
      bytes[0] = 2;
      RequireFault(EncodingFault::UnsupportedVersion, Encoding::ReadDatagram(bytes));
    }
  }

  TEST_METHOD(TheRulesOfTheHeader)
  {
    Bytes unknownKind = BytesOf(SAMPLE_COOKIE);
    unknownKind[2] = 9;
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadDatagram(unknownKind));

    Bytes paddedWithSomething = BytesOf(SAMPLE_KNOCK);
    paddedWithSomething.back() = 1;
    RequireFault(EncodingFault::UnknownNumber, Encoding::ReadDatagram(paddedWithSomething));

    Bytes tooLarge = BytesOf(SAMPLE_KNOCK);
    tooLarge.push_back(0);
    RequireFault(EncodingFault::TooLarge, Encoding::ReadDatagram(tooLarge));

    const Bytes one(1);
    RequireFault(EncodingFault::NameMissing, Encoding::WriteDatagram(Encoding::KnockDatagram{}));
    RequireFault(EncodingFault::NameMissing, Encoding::WriteDatagram(Encoding::ReplyDatagram{
                                               .starterId = STARTER_ID, .place = {.index = 0, .count = 1}, .piece = one}));
    const Bytes tagAlone(Crypto::AEAD_TAG_BYTES);
    RequireFault(EncodingFault::SizeOutOfRange,
                 Encoding::WriteDatagram(Encoding::SealedDatagram{.receiverId = ANSWERER_ID, .sealed = tagAlone}));
    const Bytes tooMuch(Crypto::AEAD_TAG_BYTES + Encoding::SEALED_CONTENT_BYTES_MAX + 1);
    RequireFault(EncodingFault::SizeOutOfRange,
                 Encoding::WriteDatagram(Encoding::SealedDatagram{.receiverId = ANSWERER_ID, .sealed = tooMuch}));
  }

  TEST_METHOD(APieceHasAPlaceAndTheSizeItsPlaceAsksFor)
  {
    const auto write = [](std::uint8_t _index, std::uint8_t _count, std::size_t _byteCount)
    {
      const Bytes piece(_byteCount);
      return Encoding::WriteDatagram(
        Encoding::FinishDatagram{.answererId = ANSWERER_ID, .place = {.index = _index, .count = _count}, .piece = piece});
    };
    Assert::IsTrue(write(0, 1, 1).has_value());
    Assert::IsTrue(write(31, 32, Encoding::FINISH_PIECE_BYTES).has_value());
    RequireFault(EncodingFault::CountOutOfRange, write(0, 0, 1));
    RequireFault(EncodingFault::CountOutOfRange, write(1, 1, 1));
    RequireFault(EncodingFault::CountOutOfRange, write(0, 33, Encoding::FINISH_PIECE_BYTES));
    RequireFault(EncodingFault::SizeOutOfRange, write(0, 2, Encoding::FINISH_PIECE_BYTES - 1));
    RequireFault(EncodingFault::SizeOutOfRange, write(1, 2, 0));
    RequireFault(EncodingFault::SizeOutOfRange, write(1, 2, Encoding::FINISH_PIECE_BYTES + 1));
  }

  TEST_METHOD(NoAnswerToAStrangerIsLargerThanWhatItAnswers)
  {
    Assert::IsTrue(BytesOf(SAMPLE_COOKIE).size() <= BytesOf(SAMPLE_KNOCK).size());
    // A hello whose cookie has run out is answered with a new cookie, and the smallest hello has one byte of a message.
    const Bytes one(1);
    const auto smallest = Encoding::WriteDatagram(
      Encoding::HelloDatagram{.starterId = STARTER_ID, .cookie = SampleCookie(), .place = {.index = 0, .count = 1}, .piece = one});
    Assert::IsTrue(smallest.has_value() && BytesOf(SAMPLE_COOKIE).size() <= smallest->size());
  }
};

} // namespace Neuron::EncodingTests
