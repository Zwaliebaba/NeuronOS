// Crypto/Blake2b.h
//
// BLAKE2b as RFC 7693 specifies it, without a key (ADR-003). This is the primitive: it hashes the bytes it is given.
// Nothing outside this project and its tests calls it. Whatever names or signs a thing takes its hash through
// Crypto/HashKind.h, which puts the thing's kind in front (AGENTS.md R28), and Build/CheckProjectFiles.py holds
// every other project to that.
//
// The whole message is given at once, as one run of bytes or as two that are hashed as if they were one. Nothing
// here depends on the message's contents except the result: there is no branch, loop bound or memory index that a
// byte of the message decides (AGENTS.md R15).
#pragma once

#include "Crypto/Hash256.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t BLAKE2B_MAX_HASH_BYTES = 64;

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
