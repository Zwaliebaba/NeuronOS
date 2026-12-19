// Crypto/Blake2b.h
//
// BLAKE2b as RFC 7693 specifies it, without a key (ADR-002). With a 32-byte result it is the hash NeuronCore names
// things by: an interface by its canonical encoding, a component by its file.
//
// The whole message is given at once. Nothing here depends on the message's contents except the result: there is no
// branch, loop bound or memory index that a byte of the message decides (AGENTS.md R15).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

inline constexpr std::size_t BLAKE2B_MAX_HASH_BYTES = 64;
inline constexpr std::size_t HASH256_BYTES = 32;

using Hash256 = std::array<std::uint8_t, HASH256_BYTES>;

/// Hashes `_message` into `_outHash`, whose size is the size of the result: 1 to 64 bytes. A different size is a
/// different function, not a shorter spelling of the same one. False, with nothing written, for any other size.
[[nodiscard]] bool Blake2b(std::span<const std::uint8_t> _message, std::span<std::uint8_t> _outHash) noexcept;

/// BLAKE2b with a 32-byte result.
[[nodiscard]] Hash256 Blake2b256(std::span<const std::uint8_t> _message) noexcept;

} // namespace Neuron::Crypto
