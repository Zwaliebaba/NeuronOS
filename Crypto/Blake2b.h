// Crypto/Blake2b.h
//
// BLAKE2b as RFC 7693 specifies it, without a key (ADR-003). This is the primitive: it hashes the bytes it is given.
// Nothing outside this project and its tests calls it. Whatever names or signs a thing takes its hash through
// Crypto/HashKind.h, which puts the thing's kind in front (AGENTS.md R28), and Build/CheckProjectFiles.py holds
// every other project to that.
//
// The message is given at once, as one run of bytes or as two that are hashed as if they were one, or in any number
// of pieces through Blake2bStream (ADR-038). Nothing here depends on the message's contents except the result: there
// is no branch, loop bound or memory index that a byte of the message decides (AGENTS.md R15).
#pragma once

#include "Crypto/Hash256.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t BLAKE2B_MAX_HASH_BYTES = 64;
inline constexpr std::size_t BLAKE2B_BLOCK_BYTES = 128;

/// BLAKE2b with a 64-byte result over a message that arrives in pieces. How the message is divided does not change
/// the result. The state is wiped when the object is destroyed, because what is hashed this way holds a key
/// (Crypto/Hkdf.h).
class Blake2bStream
{
public:
  Blake2bStream() noexcept;
  /// For a result of `_hashBytes`, which the caller has checked is 1 to 64.
  explicit Blake2bStream(std::size_t _hashBytes) noexcept;
  ~Blake2bStream();

  Blake2bStream(const Blake2bStream&) = delete;
  Blake2bStream& operator=(const Blake2bStream&) = delete;

  void Add(std::span<const std::uint8_t> _piece) noexcept;

  /// Writes the hash of everything added: as many bytes of `_outHash` as the result has, or fewer if it is shorter.
  /// Nothing may be added afterwards.
  void Finish(std::span<std::uint8_t> _outHash) noexcept;

private:
  std::array<std::uint64_t, 8> m_h{};
  std::array<std::uint8_t, BLAKE2B_BLOCK_BYTES> m_block{};
  std::size_t m_blockBytes = 0;
  std::uint64_t m_offsetBytes = 0;
};

/// Hashes `_message` into `_outHash`, whose size is the size of the result: 1 to 64 bytes. A different size is a
/// different function, not a shorter spelling of the same one. False, with nothing written, for any other size.
[[nodiscard]] bool Blake2b(std::span<const std::uint8_t> _message, std::span<std::uint8_t> _outHash) noexcept;

/// Hashes the message that is `_first` followed by `_second`, without the two having to lie together in memory.
/// The result is that of the one-part form on the same bytes, wherever the message is divided.
[[nodiscard]] bool Blake2b(std::span<const std::uint8_t> _first, std::span<const std::uint8_t> _second,
                           std::span<std::uint8_t> _outHash) noexcept;

/// BLAKE2b with a 32-byte result.
[[nodiscard]] Hash256 Blake2b256(std::span<const std::uint8_t> _message) noexcept;

} // namespace Neuron::Crypto
