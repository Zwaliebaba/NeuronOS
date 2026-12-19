// Crypto/Hash256.h
//
// The 32 bytes NeuronCore names a thing by. What they are the hash of is the thing's kind followed by its bytes
// (Crypto/HashKind.h, AGENTS.md R28), and nothing outside this project takes a hash any other way.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace Neuron::Crypto
{

inline constexpr std::size_t HASH256_BYTES = 32;

using Hash256 = std::array<std::uint8_t, HASH256_BYTES>;

} // namespace Neuron::Crypto
