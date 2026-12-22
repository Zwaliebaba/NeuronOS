// Encoding/Chunk.cpp
#include "pch.h"
#include "Encoding/Chunk.h"
#include "Encoding/Layout.h"

namespace Neuron::Encoding
{

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<Chunk>& _chunk) noexcept
{
  _archive.Bytes(_chunk.sealed, Crypto::CONTENT_TAG_BYTES + 1, Crypto::CONTENT_TAG_BYTES + CHUNK_CONTENT_BYTES_MAX);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteChunk(const Chunk& _chunk) noexcept
{
  return WriteRecord(_chunk, CHUNK_VERSION, CHUNK_BYTES_MAX);
}

std::expected<Chunk, EncodingFault> ReadChunk(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadRecord<Chunk>(_bytes, CHUNK_VERSION, CHUNK_BYTES_MAX);
}

std::optional<Chunk> SealChunk(const Crypto::WriterKey& _key, std::span<const std::uint8_t> _content) noexcept
{
  if (_content.empty() || _content.size() > CHUNK_CONTENT_BYTES_MAX)
  {
    return std::nullopt;
  }
  Chunk chunk{.sealed = std::vector<std::uint8_t>(_content.size() + Crypto::CONTENT_TAG_BYTES)};
  if (!_key.Seal({}, _content, chunk.sealed))
  {
    return std::nullopt;
  }
  return chunk;
}

std::optional<std::vector<std::uint8_t>> OpenChunk(const Crypto::WriterKey& _key, const Chunk& _chunk) noexcept
{
  if (_chunk.sealed.size() <= Crypto::CONTENT_TAG_BYTES || _chunk.sealed.size() - Crypto::CONTENT_TAG_BYTES > CHUNK_CONTENT_BYTES_MAX)
  {
    return std::nullopt;
  }
  std::vector<std::uint8_t> content(_chunk.sealed.size() - Crypto::CONTENT_TAG_BYTES);
  if (!_key.Open({}, _chunk.sealed, content))
  {
    return std::nullopt;
  }
  return content;
}

} // namespace Neuron::Encoding
