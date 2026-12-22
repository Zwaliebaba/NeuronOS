// RuntimeServiceCore/ContentSeal.h
//
// How content becomes a chunk the object store may hold, and back (Design/Objects.md, "Encryption and keys").
//
// THIS IS THE FIRST STAGE'S STUB, AND IT ENCRYPTS NOTHING (Design/ActiveObjects.md, "What the first stage is made
// of"). A chunk is two bytes that say so, and the content as it is. A build with a real cipher refuses such a chunk
// (ADR-061), and P20 replaces both functions.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// What a chunk of the null scheme begins with. No scheme that encrypts has this number.
inline constexpr std::uint16_t NULL_SCHEME = 0;
inline constexpr std::size_t SEAL_HEADER_BYTES = 2;

[[nodiscard]] inline std::vector<std::uint8_t> SealContent(std::span<const std::uint8_t> _content) noexcept
{
  std::vector<std::uint8_t> chunk{static_cast<std::uint8_t>(NULL_SCHEME & 0xffu), static_cast<std::uint8_t>(NULL_SCHEME >> 8u)};
  chunk.insert(chunk.end(), _content.begin(), _content.end());
  return chunk;
}

/// The content of a chunk, or nothing for a chunk of another scheme. A view of the chunk's own bytes.
[[nodiscard]] inline std::optional<std::span<const std::uint8_t>> OpenContent(std::span<const std::uint8_t> _chunk) noexcept
{
  if (_chunk.size() < SEAL_HEADER_BYTES || _chunk[0] != (NULL_SCHEME & 0xffu) || _chunk[1] != (NULL_SCHEME >> 8u))
  {
    return std::nullopt;
  }
  return _chunk.subspan(SEAL_HEADER_BYTES);
}

} // namespace Neuron::RuntimeServiceCore
