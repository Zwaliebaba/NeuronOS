// Tests/CryptoTests/ContentCutTests.cpp
//
// Where content is cut (ADR-081). Nobody publishes answers for it, so these were produced by a Python program written from
// the ADR, on CPython's hmac and a ChaCha20 of its own, which shares nothing with the code under test.
#include "pch.h"
#include "Crypto/ChaCha20.h"
#include "Crypto/ContentCut.h"
#include "Tests/CryptoTests/TestBytes.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

namespace
{

/// The SplitMix64 sequence, each number's lowest byte first: content that is the same in every run and in the program.
[[nodiscard]] Bytes MadeContent(std::size_t _size, std::uint64_t _seed)
{
  Bytes content;
  content.reserve(_size + 8);
  while (content.size() < _size)
  {
    _seed += 0x9E3779B97F4A7C15u;
    std::uint64_t value = _seed;
    value = (value ^ (value >> 30u)) * 0xBF58476D1CE4E5B9u;
    value = (value ^ (value >> 27u)) * 0x94D049BB133111EBu;
    value ^= value >> 31u;
    for (std::uint32_t shift = 0; shift < 64; shift += 8)
    {
      content.push_back(static_cast<std::uint8_t>(value >> shift));
    }
  }
  content.resize(_size);
  return content;
}

constexpr Crypto::CutBounds SMALL{.pieceBytesMin = 1'024, .pieceBytesMax = 16'384, .odds = 4'096};

[[nodiscard]] Crypto::ContentCut CutOf(std::uint8_t _objectFirst = 100, const Crypto::CutBounds& _bounds = {})
{
  Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> secret;
  Crypto::DeriveCutSecret(CountingBytes<32>(0), CountingBytes<32>(_objectFirst), secret);
  return Crypto::ContentCut(secret, _bounds);
}

[[nodiscard]] std::vector<std::size_t> PiecesOf(const Crypto::ContentCut& _cut, std::span<const std::uint8_t> _content)
{
  std::vector<std::size_t> pieces;
  while (!_content.empty())
  {
    pieces.push_back(_cut.PieceBytes(_content));
    _content = _content.subspan(pieces.back());
  }
  return pieces;
}

} // namespace

TEST_CLASS(ContentCutTests)
{
public:
  TEST_METHOD(TheSecretAndTheCutsAreTheKnownOnes)
  {
    Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> secret;
    Crypto::DeriveCutSecret(CountingBytes<32>(0), CountingBytes<32>(100), secret);
    Assert::IsTrue(std::ranges::equal(secret.View(), BytesFromHex("e3437063faf9857c7ac4e44d77ce0972e8b0504f795c93de42b8a7b512c50110")));
    const Bytes content = MadeContent(700'000, 7);
    Assert::IsTrue(PiecesOf(CutOf(), content) == std::vector<std::size_t>{636'517, 63'483});
    Assert::IsTrue(PiecesOf(CutOf(100, SMALL), std::span(content).first(60'000)) ==
                   std::vector<std::size_t>{8'055, 2'106, 1'150, 4'729, 5'367, 2'831, 1'902, 9'060, 11'682, 3'233, 2'963, 2'119, 4'803});
  }

  TEST_METHOD(AnotherSecretCutsElsewhere)
  {
    const Bytes content = MadeContent(60'000, 7);
    Assert::IsTrue(PiecesOf(CutOf(100, SMALL), content) != PiecesOf(CutOf(101, SMALL), content));
  }

  TEST_METHOD(ACutIsFoundFromTheContentAlone)
  {
    const Crypto::ContentCut cut = CutOf(100, SMALL);
    Bytes content = MadeContent(20'000, 7);
    const std::size_t first = cut.PieceBytes(content);
    Assert::IsTrue(first > SMALL.pieceBytesMin && first + 100 < SMALL.pieceBytesMax);
    // With bytes put in front of the content the cut lies as much further on.
    const Bytes front = MadeContent(100, 8);
    content.insert(content.begin(), front.begin(), front.end());
    const std::size_t moved = cut.PieceBytes(content);
    Assert::AreEqual(first + 100, moved);
    // Another byte in the window that decided it, at its end or its beginning, and it is no cut any more.
    for (const std::size_t place : {moved - 1, moved - Crypto::CUT_WINDOW_BYTES})
    {
      Bytes other = content;
      other[place] ^= 1u;
      Assert::IsTrue(cut.PieceBytes(other) != moved);
    }
    content[moved - Crypto::CUT_WINDOW_BYTES - 1] ^= 1u;
    Assert::AreEqual(moved, cut.PieceBytes(content), L"a byte before the window decides");
  }

  TEST_METHOD(APieceHasItsBounds)
  {
    const Crypto::ContentCut cut = CutOf();
    Assert::AreEqual(std::size_t{0}, cut.PieceBytes({}));
    const Bytes content = MadeContent(Crypto::PIECE_BYTES_MIN + 1, 7);
    Assert::AreEqual(std::size_t{1}, cut.PieceBytes(std::span(content).first(1)));
    Assert::AreEqual(Crypto::PIECE_BYTES_MIN, cut.PieceBytes(std::span(content).first(Crypto::PIECE_BYTES_MIN)));
    Assert::AreEqual(content.size(), cut.PieceBytes(content));
  }

  TEST_METHOD(PaddingKeepsTheLeadingBitsOfASize)
  {
    // The last ones by hand: 2^20 + 1 has the exponent 20, five bits, so 15 bits of it become zero.
    constexpr std::array<std::array<std::uint64_t, 2>, 9> SIZES{{{0, 0},
                                                                 {1, 1},
                                                                 {8, 8},
                                                                 {9, 10},
                                                                 {17, 18},
                                                                 {1u << 20u, 1u << 20u},
                                                                 {(1u << 20u) + 1, (1u << 20u) + (1u << 15u)},
                                                                 {(1u << 21u) - 1, 1u << 21u},
                                                                 {~std::uint64_t{0}, ~std::uint64_t{0}}}};
    for (const auto& [content, padded] : SIZES)
    {
      Assert::AreEqual(padded, Crypto::PaddedBytes(content));
      Assert::AreEqual(padded, Crypto::PaddedBytes(padded), L"a padded size is padded again");
    }
  }

  TEST_METHOD(PaddingIsOneStreamFromAnyPlace)
  {
    const Crypto::ContentCut cut = CutOf();
    Bytes whole(1'000, 9);
    Assert::IsTrue(cut.Pad(0, whole));
    Bytes later(500);
    Assert::IsTrue(cut.Pad(128, later));
    Assert::IsTrue(std::ranges::equal(later, std::span(whole).subspan(128, 500)));
    Assert::IsFalse(cut.Pad(1, later));
    Assert::IsFalse(cut.Pad(std::uint64_t{1} << 38u, later));
  }
};

} // namespace Neuron::CryptoTests
