// Crypto/Base64Url.h
//
// base64url without padding (RFC 4648 section 5), as WebAuthn's client data has it. Nothing here reads it back: a text is
// written and compared. Nothing outside this project and its tests includes this. Not for a secret: the alphabet is a
// table that is indexed by what is written.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace Neuron::Crypto
{

[[nodiscard]] constexpr std::size_t Base64UrlCharacters(std::size_t _byteCount) noexcept
{
  return (_byteCount * 8 + 5) / 6;
}

/// Writes `_bytes` into the first Base64UrlCharacters of `_out`, which has room for them.
constexpr void WriteBase64Url(std::span<const std::uint8_t> _bytes, std::span<std::uint8_t> _out) noexcept
{
  constexpr std::string_view ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  std::uint32_t pending = 0;
  std::uint32_t pendingBits = 0;
  std::size_t end = 0;
  for (const std::uint8_t byte : _bytes)
  {
    pending = ((pending << 8u) | byte) & 0xFFFFu;
    pendingBits += 8;
    while (pendingBits >= 6)
    {
      pendingBits -= 6;
      _out[end++] = static_cast<std::uint8_t>(ALPHABET[(pending >> pendingBits) & 0x3Fu]);
    }
  }
  if (pendingBits != 0)
  {
    // What is left stands above zeros.
    _out[end] = static_cast<std::uint8_t>(ALPHABET[(pending << (6 - pendingBits)) & 0x3Fu]);
  }
}

} // namespace Neuron::Crypto
