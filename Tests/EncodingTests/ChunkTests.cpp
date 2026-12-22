// Tests/EncodingTests/ChunkTests.cpp
#include "pch.h"
#include "Encoding/Chunk.h"
#include "Tests/EncodingTests/SampleValues.h"
#include "Tests/EncodingTests/Samples.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{
namespace
{

using Encoding::EncodingFault;
using Bytes = std::vector<std::uint8_t>;

[[nodiscard]] Crypto::WriterKey KeyOf(std::uint8_t _epoch, std::uint8_t _writer)
{
  Crypto::SecretBytes<Crypto::CONTENT_KEY_BYTES> epochKey;
  std::ranges::fill(epochKey.Fill(), std::uint8_t{7});
  return Crypto::WriterKey(epochKey, Name(_epoch), Name(_writer));
}

} // namespace

TEST_CLASS(ChunkTests)
{
public:
  TEST_METHOD(TheBytesOfAChunk)
  {
    RequireSample(SAMPLE_CHUNK, SAMPLE_CHUNK_HASH, Crypto::HashKind::Chunk, Encoding::Chunk{.sealed = Bytes(35, std::uint8_t{0xE1})},
                  Encoding::WriteChunk, Encoding::ReadChunk);
  }

  TEST_METHOD(ContentComesBackUnderItsOwnKeyAlone)
  {
    const Bytes content{1, 2, 3};
    const auto chunk = Require(Encoding::SealChunk(KeyOf(1, 2), content));
    Assert::IsTrue(Encoding::OpenChunk(KeyOf(1, 2), chunk) == content);
    Assert::IsFalse(Encoding::OpenChunk(KeyOf(1, 3), chunk).has_value());
    Assert::IsFalse(Encoding::OpenChunk(KeyOf(3, 2), chunk).has_value());
    // The same content gives the same chunk, so a store that was put back writes nothing new.
    Assert::IsTrue(Encoding::SealChunk(KeyOf(1, 2), content) == chunk);
  }

  TEST_METHOD(AChunkHasContentAndHasACeiling)
  {
    const Crypto::WriterKey key = KeyOf(1, 2);
    Assert::IsFalse(Encoding::SealChunk(key, {}).has_value());
    RequireFault(EncodingFault::SizeOutOfRange, Encoding::WriteChunk({.sealed = Bytes(Crypto::CONTENT_TAG_BYTES)}));
    Assert::IsFalse(Encoding::OpenChunk(key, {.sealed = Bytes(Crypto::CONTENT_TAG_BYTES)}).has_value());
    Assert::IsFalse(Encoding::OpenChunk(key, {}).has_value());

    Bytes content(Encoding::CHUNK_CONTENT_BYTES_MAX, std::uint8_t{1});
    const auto largest = Require(Encoding::SealChunk(key, content));
    const auto bytes = Encoding::WriteChunk(largest);
    Assert::IsTrue(bytes.has_value() && bytes->size() == Encoding::CHUNK_BYTES_MAX);
    Assert::IsTrue(Encoding::ReadChunk(*bytes).has_value());
    content.push_back(1);
    Assert::IsFalse(Encoding::SealChunk(key, content).has_value());
  }
};

} // namespace Neuron::EncodingTests
