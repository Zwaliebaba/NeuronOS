// Tests/EncodingTests/FallbackKeyTextTests.cpp
//
// How the fallback key stands on paper (ADR-158): that a line reads back as it was written, that one or two wrong signs
// are caught whichever they are, and that a line in another place and a recovery number are told by what they are.
#include "pch.h"
#include "Encoding/FallbackKeyText.h"
#include "Encoding/RecoveryNumbers.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::FALLBACK_LINE_BYTES;
using Encoding::FALLBACK_LINE_COUNT;
using Encoding::FALLBACK_LINE_TEXT_BYTES;
using Encoding::FallbackLineRead;
using Encoding::FallbackLineVerdict;

using LineBytes = std::array<std::uint8_t, FALLBACK_LINE_BYTES>;

constexpr std::string_view SIGNS = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
/// Where the twelve signs are in a written line.
constexpr std::array<std::size_t, 12> PLACES{0, 1, 2, 3, 5, 6, 7, 8, 10, 11, 12, 13};

/// Bytes of a fixture, which are no key of anyone.
[[nodiscard]] LineBytes Bytes(std::uint8_t _seed)
{
  LineBytes bytes{};
  for (std::size_t at = 0; at != bytes.size(); ++at)
  {
    bytes[at] = static_cast<std::uint8_t>(std::size_t{_seed} * 37U + at * 101U + 13U);
  }
  return bytes;
}

[[nodiscard]] std::string Written(const LineBytes& _bytes, std::size_t _line)
{
  std::array<char, FALLBACK_LINE_TEXT_BYTES> text{};
  Encoding::WriteFallbackKeyLine(_bytes, _line, text);
  return {text.begin(), text.end()};
}

[[nodiscard]] FallbackLineVerdict VerdictOf(std::string_view _text, std::size_t _line)
{
  LineBytes bytes{};
  const FallbackLineRead read = Encoding::ReadFallbackKeyLine(_text, _line, bytes);
  if (read.verdict != FallbackLineVerdict::Good)
  {
    Assert::IsTrue(bytes == LineBytes{}, L"bytes of a line that was not read");
  }
  return read.verdict;
}

} // namespace

TEST_CLASS(FallbackKeyTextTests)
{
public:
  TEST_METHOD(ALineReadsBackAsItWasWrittenInEveryPlace)
  {
    for (std::size_t line = 0; line != FALLBACK_LINE_COUNT; ++line)
    {
      for (std::uint8_t seed = 0; seed != 40; ++seed)
      {
        const LineBytes bytes = Bytes(seed);
        const std::string text = Written(bytes, line);
        Assert::AreEqual(FALLBACK_LINE_TEXT_BYTES, text.size());
        Assert::AreEqual(' ', text[4]);
        Assert::AreEqual(' ', text[9]);
        LineBytes back{};
        const FallbackLineRead read = Encoding::ReadFallbackKeyLine(text, line, back);
        Assert::IsTrue(read.verdict == FallbackLineVerdict::Good);
        Assert::AreEqual(line, read.line);
        Assert::IsTrue(back == bytes);
      }
    }
  }

  TEST_METHOD(ALineIsReadAsAPersonTypesIt)
  {
    const LineBytes bytes{0x08, 0x42, 0x10, 0x84, 0x21, 0x08}; // every data sign is a 1
    const std::string text = Written(bytes, 2);
    Assert::AreEqual(std::string("1111 1111 1"), text.substr(0, 11));
    std::string typed = "il1L-IlI1 i" + text.substr(11);
    std::ranges::transform(
      typed, typed.begin(), [](char _sign)
      { return _sign >= 'A' && _sign <= 'Z' && _sign != 'L' && _sign != 'I' ? static_cast<char>(_sign - 'A' + 'a') : _sign; });
    LineBytes back{};
    Assert::IsTrue(Encoding::ReadFallbackKeyLine(typed, 2, back).verdict == FallbackLineVerdict::Good);
    Assert::IsTrue(back == bytes);
    Assert::IsTrue(VerdictOf("  " + text + " ", 2) == FallbackLineVerdict::Good);
  }

  TEST_METHOD(OneWrongSignIsCaughtWhicheverItIs)
  {
    for (std::size_t line = 0; line != FALLBACK_LINE_COUNT; ++line)
    {
      const std::string text = Written(Bytes(static_cast<std::uint8_t>(line + 3)), line);
      for (const std::size_t place : PLACES)
      {
        for (const char sign : SIGNS)
        {
          if (sign == text[place])
          {
            continue;
          }
          std::string wrong = text;
          wrong[place] = sign;
          Assert::IsTrue(VerdictOf(wrong, line) == FallbackLineVerdict::Slip);
        }
      }
    }
  }

  TEST_METHOD(TwoWrongSignsAreCaughtWhicheverTheyAre)
  {
    const std::size_t line = 5;
    const std::string text = Written(Bytes(77), line);
    std::size_t others = 0;
    for (std::size_t first = 0; first != PLACES.size(); ++first)
    {
      for (std::size_t second = first + 1; second != PLACES.size(); ++second)
      {
        for (const char one : SIGNS)
        {
          for (const char other : SIGNS)
          {
            if (one == text[PLACES[first]] || other == text[PLACES[second]])
            {
              continue;
            }
            std::string wrong = text;
            wrong[PLACES[first]] = one;
            wrong[PLACES[second]] = other;
            // Never the line that was asked for. Now and then two wrong signs make it look like another of the eight.
            const FallbackLineVerdict verdict = VerdictOf(wrong, line);
            if (verdict != FallbackLineVerdict::Slip && verdict != FallbackLineVerdict::OtherLine)
            {
              Assert::Fail(L"two wrong signs were taken for the line");
            }
            others += verdict == FallbackLineVerdict::OtherLine ? 1U : 0U;
          }
        }
      }
    }
    // Of 63,426 pairs of wrong signs, fewer than one in a hundred.
    Assert::IsTrue(others < 634);
  }

  TEST_METHOD(TwoSignsThatChangedPlacesAreCaught)
  {
    for (std::uint8_t seed = 0; seed != 30; ++seed)
    {
      const std::size_t line = seed % FALLBACK_LINE_COUNT;
      const std::string text = Written(Bytes(seed), line);
      for (std::size_t first = 0; first != PLACES.size(); ++first)
      {
        for (std::size_t second = first + 1; second != PLACES.size(); ++second)
        {
          std::string swapped = text;
          std::swap(swapped[PLACES[first]], swapped[PLACES[second]]);
          if (swapped != text)
          {
            Assert::IsTrue(VerdictOf(swapped, line) == FallbackLineVerdict::Slip);
          }
        }
      }
    }
  }

  TEST_METHOD(ALineInAnotherPlaceIsToldWithItsPlace)
  {
    for (std::size_t written = 0; written != FALLBACK_LINE_COUNT; ++written)
    {
      const std::string text = Written(Bytes(9), written);
      for (std::size_t asked = 0; asked != FALLBACK_LINE_COUNT; ++asked)
      {
        LineBytes bytes{};
        const FallbackLineRead read = Encoding::ReadFallbackKeyLine(text, asked, bytes);
        Assert::IsTrue(read.verdict == (asked == written ? FallbackLineVerdict::Good : FallbackLineVerdict::OtherLine));
        Assert::AreEqual(written, read.line);
      }
    }
    // The same bytes are written otherwise on every line.
    Assert::AreNotEqual(Written(Bytes(9), 0), Written(Bytes(9), 1));
  }

  TEST_METHOD(ARecoveryNumberIsToldByItsName)
  {
    Crypto::Hash256 name{};
    name.fill(0x5A);
    Assert::IsTrue(VerdictOf(Encoding::WriteNumberText(Encoding::IdentityNumberOf(name)), 0) == FallbackLineVerdict::RecoveryNumber);
    Assert::IsTrue(VerdictOf(Encoding::WriteNumberText(Encoding::NodeNumberOf(name)), 7) == FallbackLineVerdict::RecoveryNumber);
    // And a line is no recovery number.
    const std::string line = Written(Bytes(1), 0);
    Assert::IsFalse(Encoding::ReadIdentityNumberText(line).has_value());
    Assert::IsFalse(Encoding::ReadNodeNumberText(line).has_value());
  }

  TEST_METHOD(WhatIsNoLineIsNone)
  {
    const std::string text = Written(Bytes(4), 4);
    Assert::IsTrue(VerdictOf("", 4) == FallbackLineVerdict::NotALine);
    Assert::IsTrue(VerdictOf(text.substr(0, 13), 4) == FallbackLineVerdict::NotALine);
    Assert::IsTrue(VerdictOf(text + "0", 4) == FallbackLineVerdict::NotALine);
    Assert::IsTrue(VerdictOf("UUUU UUUU UUUU", 4) == FallbackLineVerdict::NotALine);
    Assert::IsTrue(VerdictOf(text + std::string(60, ' '), 4) == FallbackLineVerdict::NotALine);
    Assert::IsTrue(VerdictOf(text, FALLBACK_LINE_COUNT) == FallbackLineVerdict::NotALine);
    Assert::IsTrue(VerdictOf("0000 0000 0000", 0) == FallbackLineVerdict::Slip);
  }

  TEST_METHOD(TheTwoBitsThatAreNoPartOfTheKeyAreZero)
  {
    // With the first nine signs as they are, 32 endings fit the checks, one for each tenth sign. Only the eight whose
    // tenth sign ends in two zero bits are a line: each stands for other bytes.
    const std::size_t line = 3;
    const std::string text = Written(Bytes(21), line);
    std::size_t good = 0;
    for (const char tenth : SIGNS)
    {
      for (const char eleventh : SIGNS)
      {
        for (const char twelfth : SIGNS)
        {
          std::string other = text;
          other[11] = tenth;
          other[12] = eleventh;
          other[13] = twelfth;
          const FallbackLineVerdict verdict = VerdictOf(other, line);
          Assert::IsTrue(verdict == FallbackLineVerdict::Good || verdict == FallbackLineVerdict::Slip ||
                         verdict == FallbackLineVerdict::OtherLine);
          good += verdict == FallbackLineVerdict::Good ? 1U : 0U;
        }
      }
    }
    Assert::AreEqual(std::size_t{8}, good);
  }
};

} // namespace Neuron::EncodingTests
