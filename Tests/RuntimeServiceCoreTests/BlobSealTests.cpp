// Tests/RuntimeServiceCoreTests/BlobSealTests.cpp
//
// Content larger than a chunk (ADR-081): it comes back as it was, an edit makes few new chunks, and what the store holds
// says neither where the content ends nor what it is.
#include "pch.h"

#include "Crypto/HashKind.h"
#include "RuntimeServiceCore/BlobSeal.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;
using RuntimeServiceCore::EpochKey;

/// The same shape as what is stored, 256 times smaller.
constexpr Crypto::CutBounds SMALL{.pieceBytesMin = 1'024, .pieceBytesMax = 16'383, .odds = 4'096};
constexpr std::size_t UNIT = 4'096;

[[nodiscard]] Crypto::Hash256 Filled(std::uint8_t _byte)
{
  Crypto::Hash256 name{};
  name.fill(_byte);
  return name;
}

[[nodiscard]] EpochKey KeyOf(std::uint8_t _byte)
{
  EpochKey key;
  std::ranges::fill(key.Fill(), _byte);
  return key;
}

/// The SplitMix64 sequence, each number's lowest byte first.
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

template <class Value> [[nodiscard]] Value Require(std::optional<Value> _value)
{
  Assert::IsTrue(_value.has_value());
  return _value ? std::move(*_value) : Value{};
}

/// A blob as its manifest names it: the layout and then the pieces.
struct Sealed
{
  Bytes layout;
  std::vector<Bytes> pieces;

  [[nodiscard]] std::set<Crypto::Hash256> Names() const
  {
    std::set<Crypto::Hash256> names{Crypto::HashOf(Crypto::HashKind::Chunk, layout)};
    for (const Bytes& piece : pieces)
    {
      names.insert(Crypto::HashOf(Crypto::HashKind::Chunk, piece));
    }
    return names;
  }
};

[[nodiscard]] Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> FirstSecret(const Crypto::Hash256& _object)
{
  Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> secret;
  Crypto::DeriveCutSecret(KeyOf(1).View(), _object, secret);
  return secret;
}

[[nodiscard]] Sealed Seal(std::span<const std::uint8_t> _content, Crypto::SecretBytes<Crypto::CUT_SECRET_BYTES> _secret,
                          std::size_t _atOnce, std::uint8_t _key = 1)
{
  RuntimeServiceCore::BlobSealer sealer(KeyOf(_key), Filled(2), Filled(3), std::move(_secret), SMALL);
  Sealed sealed;
  const auto keep = [&sealed](RuntimeServiceCore::BlobSealer::Chunks& _chunks)
  { std::ranges::move(_chunks, std::back_inserter(sealed.pieces)); };
  while (!_content.empty())
  {
    const std::size_t count = std::min(_atOnce, _content.size());
    auto chunks = Require(sealer.Add(_content.first(count)));
    keep(chunks);
    _content = _content.subspan(count);
  }
  auto end = Require(sealer.Finish());
  keep(end.pieces);
  sealed.layout = std::move(end.layout);
  return sealed;
}

[[nodiscard]] RuntimeServiceCore::BlobLayout LayoutOf(const Sealed& _sealed)
{
  return Require(RuntimeServiceCore::OpenLayout(KeyOf(1), Filled(2), Filled(3), _sealed.layout));
}

[[nodiscard]] Bytes Open(const Sealed& _sealed)
{
  const RuntimeServiceCore::BlobLayout layout = LayoutOf(_sealed);
  Assert::AreEqual(layout.pieceBytes.size(), _sealed.pieces.size());
  Bytes content;
  for (std::size_t piece = 0; piece < _sealed.pieces.size(); ++piece)
  {
    const Bytes opened = Require(RuntimeServiceCore::OpenPiece(KeyOf(1), Filled(2), Filled(3), layout, piece, _sealed.pieces[piece]));
    const auto at = layout.Find(content.size());
    Assert::IsTrue(opened.empty() ? !at : at && at->piece == piece && at->startBytes == content.size());
    content.insert(content.end(), opened.begin(), opened.end());
  }
  return content;
}

} // namespace

TEST_CLASS(BlobSealTests)
{
public:
  TEST_METHOD(ABlobComesBackHoweverItWasHandedOver)
  {
    const Bytes content = MadeContent((20 * UNIT) + 45, 11);
    const Sealed sealed = Seal(content, FirstSecret(Filled(4)), content.size());
    Assert::IsTrue(sealed.pieces.size() > 1);
    Assert::IsTrue(Open(sealed) == content);
    const Sealed inParts = Seal(content, FirstSecret(Filled(4)), 2'701);
    Assert::IsTrue(inParts.layout == sealed.layout && inParts.pieces == sealed.pieces);

    // All that the store sees is the padded size: 81,965 bytes, in steps of 2^11.
    std::uint64_t pieceBytes = 0;
    for (const std::uint32_t bytes : LayoutOf(sealed).pieceBytes)
    {
      pieceBytes += bytes;
    }
    Assert::AreEqual(std::uint64_t{(20 * UNIT) + (UNIT / 2)}, pieceBytes);
  }

  TEST_METHOD(NothingAndALittleAreBlobsToo)
  {
    for (const std::size_t size : {std::size_t{0}, std::size_t{1}, std::size_t{77}, std::size_t{5'000}})
    {
      const Bytes content = MadeContent(size, 12);
      Assert::IsTrue(Open(Seal(content, FirstSecret(Filled(4)), 1'000)) == content);
    }
  }

  TEST_METHOD(ASmallEditMakesFewNewChunks)
  {
    Bytes content = MadeContent(60 * UNIT, 15);
    const Sealed before = Seal(content, FirstSecret(Filled(4)), content.size());
    Assert::IsTrue(before.pieces.size() >= 20, L"the content is cut too seldom to show anything");
    // Ten bytes are put in, so everything behind them lies elsewhere.
    content.insert(content.begin() + static_cast<std::ptrdiff_t>(25 * UNIT), 10, std::uint8_t{7});
    const Sealed after = Seal(content, std::move(LayoutOf(before).cutSecret), content.size());
    Assert::IsTrue(Open(after) == content);
    const std::set<Crypto::Hash256> held = before.Names();
    const auto isNew = [&held](const Crypto::Hash256& _name) { return !held.contains(_name); };
    // The piece it is in, perhaps the next one, the last with its padding, and the layout.
    Assert::IsTrue(std::ranges::count_if(after.Names(), isNew) <= 4);
  }

  TEST_METHOD(AnotherObjectCutsTheSameContentElsewhere)
  {
    const Bytes content = MadeContent(12 * UNIT, 11);
    const Sealed one = Seal(content, FirstSecret(Filled(4)), content.size());
    const Sealed other = Seal(content, FirstSecret(Filled(5)), content.size());
    Assert::IsTrue(LayoutOf(one).pieceBytes != LayoutOf(other).pieceBytes);
  }

  TEST_METHOD(APieceInAnothersPlaceIsRefused)
  {
    const Bytes content = MadeContent(12 * UNIT, 11);
    const Sealed sealed = Seal(content, FirstSecret(Filled(4)), content.size());
    const RuntimeServiceCore::BlobLayout layout = LayoutOf(sealed);
    Assert::IsTrue(sealed.pieces.size() > 1);
    const auto open = [&](std::size_t _piece, const Bytes& _chunk, std::uint8_t _key)
    { return RuntimeServiceCore::OpenPiece(KeyOf(_key), Filled(2), Filled(3), layout, _piece, _chunk).has_value(); };
    Assert::IsTrue(open(0, sealed.pieces[0], 1));
    Assert::IsFalse(open(1, sealed.pieces[0], 1), L"another piece");
    Assert::IsFalse(open(sealed.pieces.size(), sealed.pieces[0], 1), L"no piece");
    Assert::IsFalse(open(0, sealed.layout, 1), L"the layout");
    Assert::IsFalse(open(0, sealed.pieces[0], 9), L"another key");
    // A piece is no layout, and neither is content of the other form.
    Assert::IsFalse(RuntimeServiceCore::OpenLayout(KeyOf(1), Filled(2), Filled(3), sealed.pieces[0]).has_value());
    const auto plain = RuntimeServiceCore::SealContent(KeyOf(1), Filled(2), Filled(3), MadeContent(40, 1));
    Assert::IsTrue(plain && !RuntimeServiceCore::OpenLayout(KeyOf(1), Filled(2), Filled(3), *plain));
    Assert::IsFalse(RuntimeServiceCore::OpenContent(KeyOf(1), Filled(2), Filled(3), sealed.layout).has_value());
  }

  TEST_METHOD(ALayoutThatDoesNotAddUpIsRefused)
  {
    const auto sealedLayout = [](std::uint64_t _contentBytes, const std::vector<std::uint32_t>& _pieces, std::size_t _cutOff = 0)
    {
      Bytes formed(1 + Crypto::CUT_SECRET_BYTES, 5);
      formed[0] = RuntimeServiceCore::LAYOUT_FORM;
      for (std::uint32_t shift = 0; shift < 64; shift += 8)
      {
        formed.push_back(static_cast<std::uint8_t>(_contentBytes >> shift));
      }
      for (const std::uint32_t piece : _pieces)
      {
        for (std::uint32_t shift = 0; shift < 32; shift += 8)
        {
          formed.push_back(static_cast<std::uint8_t>(piece >> shift));
        }
      }
      formed.resize(formed.size() - _cutOff);
      const Crypto::WriterKey writer{KeyOf(1), Filled(2), Filled(3)};
      const auto chunk = Encoding::SealChunk(writer, formed);
      Assert::IsTrue(chunk.has_value());
      return *Encoding::WriteChunk(*chunk);
    };
    const auto isTaken = [](const Bytes& _chunk)
    { return RuntimeServiceCore::OpenLayout(KeyOf(1), Filled(2), Filled(3), _chunk).has_value(); };
    Assert::IsTrue(isTaken(sealedLayout(9, {4, 6})), L"nine bytes are padded to ten");
    Assert::IsFalse(isTaken(sealedLayout(9, {4, 5})), L"not padded");
    Assert::IsFalse(isTaken(sealedLayout(9, {4, 0, 6})), L"an empty piece");
    Assert::IsFalse(isTaken(sealedLayout(9, {4, 6}, 1)), L"cut off");
    Assert::IsFalse(isTaken(sealedLayout(9, {}, 1)), L"a header cut off");
    Assert::IsFalse(isTaken(sealedLayout(std::uint64_t{4} << 20u, {std::uint32_t{4} << 20u})), L"a piece larger than a chunk");
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
