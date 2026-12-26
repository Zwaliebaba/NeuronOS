// Encoding/Chunk.h
//
// A piece of an object's content as it is stored and sent (ADR-049): encrypted, and named by
// HashOf(HashKind::Chunk, its bytes), so that whoever holds no key can still check it. It says nothing of what it
// belongs to. The manifest does, and names the epoch and the writer whose key opens it.
#pragma once

#include "Crypto/ContentCipher.h"
#include "Encoding/EncodingFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

inline constexpr std::uint16_t CHUNK_VERSION = 1;
inline constexpr std::size_t CHUNK_CONTENT_BYTES_MAX = std::size_t{4} * 1024 * 1024;
/// What sealed content begins with, under the cipher (ADR-073). A chunk holds at least this byte, so that content of no
/// bytes is a chunk too. Whoever writes a version of an object seals its content behind it.
inline constexpr std::uint8_t CONTENT_FORM = 1;
/// The version, the length and the tag come on top of the content.
inline constexpr std::size_t CHUNK_BYTES_MAX = CHUNK_CONTENT_BYTES_MAX + Crypto::CONTENT_TAG_BYTES + 6;

struct Chunk
{
  std::vector<std::uint8_t> sealed; // what WriterKey::Seal gives, with no associated data

  bool operator==(const Chunk&) const = default;
};

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteChunk(const Chunk& _chunk) noexcept;
[[nodiscard]] std::expected<Chunk, EncodingFault> ReadChunk(std::span<const std::uint8_t> _bytes) noexcept;

/// The chunk that holds `_content`. Nothing for no content, which no version has a chunk for, and for more than
/// CHUNK_CONTENT_BYTES_MAX.
[[nodiscard]] std::optional<Chunk> SealChunk(const Crypto::WriterKey& _key, std::span<const std::uint8_t> _content) noexcept;

/// The content of `_chunk`, or nothing when it was not sealed under `_key`.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> OpenChunk(const Crypto::WriterKey& _key, const Chunk& _chunk) noexcept;

} // namespace Neuron::Encoding
