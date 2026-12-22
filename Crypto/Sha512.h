// Crypto/Sha512.h
//
// SHA-512 as FIPS 180-4 specifies it. It is here because Ed25519 is made of it (RFC 8032 section 5.1, ADR-030), and
// for nothing else: a thing is named and signed by the hash of Crypto/HashKind.h, and nothing outside this project
// and its tests includes this header.
//
// The message arrives in pieces, because Ed25519 hashes two or three things as one message. There is no branch, loop
// bound or memory index that a byte of the message decides (AGENTS.md R15). What was hashed may be secret, so the
// state is wiped when the hash is taken and when the object dies.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t SHA512_HASH_BYTES = 64;
inline constexpr std::size_t SHA512_BLOCK_BYTES = 128;

class Sha512
{
public:
  Sha512() noexcept;
  ~Sha512();
  Sha512(const Sha512&) = delete;
  Sha512& operator=(const Sha512&) = delete;

  /// Adds `_bytes` to the end of the message.
  void Update(std::span<const std::uint8_t> _bytes) noexcept;

  /// Writes the hash of everything added, and starts a new, empty message.
  void Finish(std::span<std::uint8_t, SHA512_HASH_BYTES> _outHash) noexcept;

private:
  void Restart() noexcept;
  void Compress(const std::uint8_t* _block) noexcept;

  std::array<std::uint64_t, 8> m_state{};
  std::array<std::uint8_t, SHA512_BLOCK_BYTES> m_pending{};
  std::size_t m_pendingBytes = 0;
  std::uint64_t m_messageBytes = 0;
};

} // namespace Neuron::Crypto
