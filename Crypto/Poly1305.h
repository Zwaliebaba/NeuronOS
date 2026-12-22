// Crypto/Poly1305.h
//
// The one-time authenticator Poly1305 (RFC 8439 section 2.5). A key authenticates one message: two under the same key
// give the key away. Nothing outside this project calls it: Crypto/ChaCha20Poly1305.h makes a fresh key each time.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t POLY1305_KEY_BYTES = 32;
inline constexpr std::size_t POLY1305_TAG_BYTES = 16;

/// Authenticates a message that arrives in pieces. How it is divided does not change the tag.
class Poly1305
{
public:
  explicit Poly1305(std::span<const std::uint8_t, POLY1305_KEY_BYTES> _key) noexcept;
  ~Poly1305();

  Poly1305(const Poly1305&) = delete;
  Poly1305& operator=(const Poly1305&) = delete;

  void Add(std::span<const std::uint8_t> _piece) noexcept;

  /// Writes the tag of everything added. Nothing may be added afterwards.
  void Finish(std::span<std::uint8_t, POLY1305_TAG_BYTES> _outTag) noexcept;

private:
  static constexpr std::size_t BLOCK_BYTES = 16;
  static constexpr std::size_t LIMB_COUNT = 5;

  void AddBlock(const std::uint8_t* _block, std::uint32_t _topBit) noexcept;

  // Numbers modulo 2^130 - 5, as five limbs of 26 bits, the lowest first.
  std::array<std::uint32_t, LIMB_COUNT> m_r{};
  std::array<std::uint32_t, LIMB_COUNT> m_accumulator{};
  // The second half of the key, which is added at the end.
  std::array<std::uint32_t, 4> m_s{};
  std::array<std::uint8_t, BLOCK_BYTES> m_block{};
  std::size_t m_blockBytes = 0;
};

} // namespace Neuron::Crypto
