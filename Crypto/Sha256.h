// Crypto/Sha256.h
//
// SHA-256 as FIPS 180-4 specifies it. It is here because SLH-DSA is made of it (FIPS 205, ADR-031), and a thing is still
// named and signed by the hash of Crypto/HashKind.h: nothing outside this project and its tests includes this header.
//
// It is used as Crypto/Sha512.h is, and keeps the same promises: no branch, loop bound or memory index that a byte of
// the message decides, and a state that is wiped (AGENTS.md R15).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t SHA256_HASH_BYTES = 32;
inline constexpr std::size_t SHA256_BLOCK_BYTES = 64;

class Sha256
{
public:
  Sha256() noexcept;
  ~Sha256();
  Sha256(const Sha256&) = delete;
  Sha256& operator=(const Sha256&) = delete;

  /// Takes over where `_prefix` stands: the same message so far. A hash that begins many messages the same way is
  /// worked out once and continued from (ADR-031).
  void ContinueFrom(const Sha256& _prefix) noexcept;

  /// Adds `_bytes` to the end of the message.
  void Update(std::span<const std::uint8_t> _bytes) noexcept;

  /// Writes the hash of everything added, and starts a new, empty message.
  void Finish(std::span<std::uint8_t, SHA256_HASH_BYTES> _outHash) noexcept;

private:
  void Restart() noexcept;
  void Compress(const std::uint8_t* _block) noexcept;

  std::array<std::uint32_t, 8> m_state{};
  std::array<std::uint8_t, SHA256_BLOCK_BYTES> m_pending{};
  std::size_t m_pendingBytes = 0;
  std::uint64_t m_messageBytes = 0;
};

} // namespace Neuron::Crypto
