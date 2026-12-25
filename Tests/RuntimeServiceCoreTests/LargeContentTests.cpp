// Tests/RuntimeServiceCoreTests/LargeContentTests.cpp
//
// Content larger than a chunk (ADR-081, ADR-127): it comes back as it was, an edit makes few new chunks, and what the store
// holds says neither where the content ends nor what it is. Whatever was edited, the chunks are those that sealing the
// whole anew gives, which is what a cutter written here for the tests does.
#include "pch.h"

#include "Crypto/HashKind.h"
#include "RuntimeServiceCore/BlobSeal.h"
#include "RuntimeServiceCore/LargeContent.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

using Bytes = std::vector<std::uint8_t>;
using RuntimeServiceCore::EpochKey;
using RuntimeServiceCore::LargeContent;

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

/// A store that holds chunks by their names, and counts what it is asked for.
struct Store
{
  std::map<Crypto::Hash256, Bytes> chunks;
  std::size_t readCount = 0;
  std::size_t newCount = 0;

  Crypto::Hash256 Keep(Bytes _chunk)
  {
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Chunk, _chunk);
    newCount += chunks.emplace(name, std::move(_chunk)).second ? 1 : 0;
    return name;
  }
};

/// The key, the epoch and the writer of these tests, by one number.
struct Writer
{
  std::uint8_t number = 1;
  [[nodiscard]] Crypto::Hash256 Epoch() const
  {
    return Filled(static_cast<std::uint8_t>(number + 100));
  }
};
const Crypto::Hash256 SELF = Filled(3);
const Crypto::Hash256 OBJECT = Filled(4);

[[nodiscard]] EpochKey KeyOfEpoch(const Crypto::Hash256& _epoch)
{
  return KeyOf(static_cast<std::uint8_t>(_epoch[0] - 100));
}

using Chunks = std::vector<Encoding::ManifestChunk>;

/// The names of the whole content's chunks when all of it is cut and sealed at once.
[[nodiscard]] Chunks SealedWhole(Bytes _content, const Writer& _writer, const Crypto::Hash256& _object = OBJECT, std::uint8_t _firstKey = 1)
{
  RuntimeServiceCore::BlobLayout layout;
  Crypto::DeriveCutSecret(KeyOf(_firstKey).View(), _object, layout.cutSecret);
  const Crypto::ContentCut cut{layout.cutSecret, SMALL};
  layout.contentBytes = _content.size();
  Bytes padding(static_cast<std::size_t>(Crypto::PaddedBytes(_content.size()) - _content.size()));
  Assert::IsTrue(cut.Pad(0, padding));
  _content.insert(_content.end(), padding.begin(), padding.end());
  const Crypto::WriterKey writer{KeyOf(_writer.number), _writer.Epoch(), SELF};
  Chunks chunks{{}};
  const auto name = [&_writer](const std::optional<Bytes>& _chunk)
  {
    return Encoding::ManifestChunk{
      .address = Crypto::HashOf(Crypto::HashKind::Chunk, Require(_chunk)), .epoch = _writer.Epoch(), .writer = SELF};
  };
  for (std::span<const std::uint8_t> rest(_content); !rest.empty();)
  {
    const std::size_t size = cut.PieceBytes(rest);
    layout.pieceBytes.push_back(static_cast<std::uint32_t>(size));
    chunks.push_back(name(RuntimeServiceCore::SealPiece(writer, rest.first(size))));
    rest = rest.subspan(size);
  }
  chunks.front() = name(RuntimeServiceCore::SealLayout(writer, layout));
  return chunks;
}

/// One content, with everything done for it that the runtime does.
class Edited
{
public:
  explicit Edited(Store& _store, LargeContent _content = LargeContent{{}, SMALL})
    : content(std::move(_content)),
      m_store(&_store)
  {
  }

  void Give(const Encoding::ManifestChunk& _named)
  {
    ++m_store->readCount;
    Assert::IsTrue(content.TakePiece(_named, KeyOfEpoch(_named.epoch), m_store->chunks.at(_named.address)));
  }

  [[nodiscard]] Bytes Read(std::uint64_t _offset, std::uint32_t _count)
  {
    while (const auto missing = content.MissingToRead(_offset, _count))
    {
      Give(*missing);
    }
    return content.Read(_offset, _count);
  }

  [[nodiscard]] Bytes ReadAll()
  {
    Bytes all;
    for (Bytes part = Read(0, UNIT); !part.empty(); part = Read(all.size(), UNIT))
    {
      all.insert(all.end(), part.begin(), part.end());
    }
    return all;
  }

  void Replace(std::uint64_t _offset, std::uint64_t _removed, std::span<const std::uint8_t> _bytes)
  {
    while (const auto missing = content.MissingToReplace(_offset, _removed))
    {
      Give(*missing);
    }
    content.Replace(_offset, _removed, _bytes);
  }

  /// Settles all, or some, and stops before the store is given more chunks than allowed. False where it stopped.
  bool Seal(const Writer& _writer, bool _isAll = true, std::size_t _chunksMax = 1'000'000)
  {
    content.SetWriter(KeyOf(_writer.number), OBJECT, _writer.Epoch(), SELF);
    for (;;)
    {
      LargeContent::Step step = _isAll ? content.SealAll(anew) : content.SealSome(anew);
      Assert::IsFalse(std::holds_alternative<LargeContent::CannotSettle>(step));
      if (std::holds_alternative<LargeContent::Settled>(step))
      {
        return true;
      }
      if (const auto* needed = std::get_if<LargeContent::NeedsPiece>(&step))
      {
        Give(needed->named);
      }
      else if (auto* kept = std::get_if<LargeContent::NeedsKept>(&step))
      {
        if (_chunksMax-- == 0)
        {
          return false;
        }
        content.OnKept(m_store->Keep(std::move(kept->chunk)), anew);
      }
    }
  }

  LargeContent content;
  RuntimeServiceCore::SealedAnew anew;

private:
  Store* m_store;
};

[[nodiscard]] LargeContent Loaded(const Store& _store, const Chunks& _chunks)
{
  const Encoding::ManifestChunk& first = _chunks.front();
  auto layout = RuntimeServiceCore::OpenLayout(KeyOfEpoch(first.epoch), first.epoch, first.writer, _store.chunks.at(first.address));
  Assert::IsTrue(layout.has_value());
  auto content = LargeContent::FromLayout(std::move(*layout), std::span<const Encoding::ManifestChunk>(_chunks).subspan(1), SMALL);
  Assert::IsTrue(content.has_value());
  return std::move(*content);
}

[[nodiscard]] Chunks Stored(Store& _store, const Bytes& _content, const Writer& _writer = {})
{
  Edited edited(_store);
  edited.Replace(0, 0, _content);
  Assert::IsTrue(edited.Seal(_writer));
  return edited.content.Chunks();
}

/// The same edit in plain bytes.
void Splice(Bytes& _bytes, std::size_t _offset, std::size_t _removed, std::span<const std::uint8_t> _put)
{
  const auto at = _bytes.begin() + static_cast<std::ptrdiff_t>(_offset);
  _bytes.erase(at, at + static_cast<std::ptrdiff_t>(_removed));
  _bytes.insert(_bytes.begin() + static_cast<std::ptrdiff_t>(_offset), _put.begin(), _put.end());
}

} // namespace

TEST_CLASS(LargeContentTests)
{
public:
  TEST_METHOD(ContentComesBackHoweverItWasWritten)
  {
    for (const std::size_t size : {std::size_t{0}, std::size_t{1}, std::size_t{77}, std::size_t{5'000}, (20 * UNIT) + 45})
    {
      const Bytes content = MadeContent(size, 11);
      Store store;
      const Chunks chunks = Stored(store, content);
      Assert::IsTrue(chunks == SealedWhole(content, {}));
      Assert::IsTrue(Edited(store, Loaded(store, chunks)).ReadAll() == content);

      // In parts, with whatever is certain already sealed on the way: the same chunks, and little of it in memory.
      Edited inParts(store);
      for (std::size_t done = 0; done < size; done += 2'701)
      {
        inParts.Replace(done, 0, std::span<const std::uint8_t>(content).subspan(done, std::min<std::size_t>(2'701, size - done)));
        Assert::IsTrue(inParts.Seal({}, false));
        Assert::IsTrue(inParts.content.OpenBytes() < SMALL.pieceBytesMax);
      }
      Assert::IsTrue(inParts.Seal({}));
      Assert::IsTrue(inParts.content.Chunks() == chunks);
    }
  }

  TEST_METHOD(AnyEditsGiveWhatSealingAllAnewGives)
  {
    std::uint64_t random = 1;
    const auto draw = [&random](std::uint64_t _count)
    {
      random = (random * 6'364'136'223'846'793'005u) + 1'442'695'040'888'963'407u;
      return static_cast<std::size_t>((random >> 33u) % _count);
    };
    for (std::uint32_t round = 0; round < 24; ++round)
    {
      Bytes plain = MadeContent(draw(16 * UNIT), 100 + round);
      if (round % 4 == 0)
      {
        std::ranges::fill(plain, std::uint8_t{0}); // pieces that are all alike, and so have one name
      }
      Store store;
      Chunks chunks = Stored(store, plain);
      for (std::uint32_t version = 0; version < 4; ++version)
      {
        Edited edited(store, Loaded(store, chunks));
        Writer writer{.number = static_cast<std::uint8_t>(1 + (version / 2))};
        for (std::size_t edit = draw(6) + 1; edit != 0; --edit)
        {
          const std::size_t offset = draw(4) == 0 ? plain.size() : draw(plain.size() + 1);
          const std::size_t left = plain.size() - offset;
          const std::size_t removed = draw(3) == 0 ? left : std::min(left, draw(2) == 0 ? draw(20) : draw(6 * UNIT));
          // Now and then as many as were removed, so that what follows stays where it is.
          const std::size_t put = draw(3) == 0 ? removed : (draw(2) == 0 ? draw(20) : draw(6 * UNIT));
          const Bytes bytes = round % 4 == 0 ? Bytes(put, 0) : MadeContent(put, random);
          edited.Replace(offset, removed, bytes);
          Splice(plain, offset, removed, bytes);
          Assert::AreEqual(static_cast<std::uint64_t>(plain.size()), edited.content.SizeBytes());
          if (draw(3) == 0)
          {
            Assert::IsTrue(edited.Seal(writer, false));
          }
          if (draw(4) == 0)
          {
            Assert::IsFalse(edited.Seal(writer, true, 0)); // a chunk that nobody was told is stored
          }
          if (draw(4) == 0)
          {
            Assert::IsTrue(edited.ReadAll() == plain);
          }
        }
        Assert::IsTrue(edited.Seal(writer));
        chunks = edited.content.Chunks();
        Assert::IsTrue(chunks == SealedWhole(plain, writer), std::to_wstring((round * 10) + version).c_str());
        Assert::IsTrue(Edited(store, Loaded(store, chunks)).ReadAll() == plain);
      }
    }
  }

  TEST_METHOD(ASmallEditReadsAndMakesFewChunks)
  {
    Bytes plain = MadeContent(60 * UNIT, 15);
    Store store;
    const Chunks before = Stored(store, plain);
    Assert::IsTrue(before.size() >= 20, L"the content is cut too seldom to show anything");
    const Bytes ten(10, 7);

    // Ten bytes in the place of ten: the piece they are in, perhaps the next one, and the layout.
    store.readCount = store.newCount = 0;
    Edited changed(store, Loaded(store, before));
    changed.Replace(25 * UNIT, ten.size(), ten);
    Assert::IsTrue(changed.Seal({}));
    Assert::IsTrue(store.newCount <= 3 && store.readCount <= 2);

    // Ten bytes more, so everything behind them lies elsewhere: the last piece with its padding as well.
    store.readCount = store.newCount = 0;
    Edited grown(store, Loaded(store, before));
    grown.Replace(25 * UNIT, 0, ten);
    Assert::IsTrue(grown.Seal({}));
    Assert::IsTrue(store.newCount <= 5 && store.readCount <= 3);

    // A value that grew out of what fits a chunk has no pieces to keep.
    Edited value(store, LargeContent{plain, SMALL});
    value.Replace(plain.size(), 0, ten);
    Assert::IsTrue(value.Seal({}));
    Splice(plain, plain.size(), 0, ten);
    Assert::IsTrue(value.content.Chunks() == SealedWhole(plain, {}));
  }

  TEST_METHOD(ALaterEpochSealsAllAnewAndGoesOnWhereItWasStopped)
  {
    const Bytes plain = MadeContent(60 * UNIT, 15);
    Store store;
    const Chunks before = Stored(store, plain);
    const Writer later{.number = 2};
    RuntimeServiceCore::SealedAnew anew;
    std::size_t tries = 0;
    for (bool isDone = false; !isDone; ++tries)
    {
      // Each try begins from the stored version, as an activation does.
      Edited edited(store, Loaded(store, before));
      edited.anew = std::move(anew);
      const Bytes one{static_cast<std::uint8_t>(9)};
      edited.Replace(30 * UNIT, 1, one);
      isDone = edited.Seal(later, true, 6);
      anew = std::move(edited.anew);
      if (isDone)
      {
        Bytes after = plain;
        after[30 * UNIT] = 9;
        Assert::IsTrue(edited.content.Chunks() == SealedWhole(after, later), L"the cuts are the first epoch's");
      }
      Assert::IsTrue(tries < before.size());
    }
    Assert::IsTrue(tries > 2);
  }

  TEST_METHOD(AnotherObjectCutsTheSameContentElsewhere)
  {
    const Bytes content = MadeContent(12 * UNIT, 11);
    Assert::IsTrue(SealedWhole(content, {}).back().address != SealedWhole(content, {}, Filled(5)).back().address);
  }

  TEST_METHOD(APieceInAnothersPlaceIsRefused)
  {
    Store store;
    const Chunks chunks = Stored(store, MadeContent(12 * UNIT, 11));
    Assert::IsTrue(chunks.size() > 2);
    LargeContent content = Loaded(store, chunks);
    const Bytes& layout = store.chunks.at(chunks[0].address);
    const Bytes& piece = store.chunks.at(chunks[1].address);
    const Bytes& other = store.chunks.at(chunks[2].address);
    Assert::IsTrue(content.TakePiece(chunks[1], KeyOf(1), piece));
    Assert::IsFalse(content.TakePiece(chunks[1], KeyOf(1), other), L"another piece");
    Assert::IsFalse(content.TakePiece(chunks[0], KeyOf(1), layout), L"the layout");
    Assert::IsFalse(content.TakePiece(chunks[1], KeyOf(9), piece), L"another key");
    // A piece is no layout, and neither is content of the other form.
    const Crypto::Hash256 epoch = Writer{}.Epoch();
    Assert::IsFalse(RuntimeServiceCore::OpenLayout(KeyOf(1), epoch, SELF, piece).has_value());
    const auto plain = RuntimeServiceCore::SealContent(KeyOf(1), epoch, SELF, MadeContent(40, 1));
    Assert::IsTrue(plain && !RuntimeServiceCore::OpenLayout(KeyOf(1), epoch, SELF, *plain));
    Assert::IsFalse(RuntimeServiceCore::OpenContent(KeyOf(1), epoch, SELF, layout).has_value());
    // A manifest that names more pieces than the layout has, or fewer.
    auto read = RuntimeServiceCore::OpenLayout(KeyOf(1), epoch, SELF, layout);
    Assert::IsTrue(read.has_value());
    Assert::IsFalse(LargeContent::FromLayout(std::move(*read), std::span<const Encoding::ManifestChunk>(chunks), SMALL).has_value());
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
