// Crypto/ConstantTime.h
//
// Comparing without telling the clock where the difference is (AGENTS.md R15). A hash, a MAC or a tag is compared
// with this and never with memcmp, std::equal or == on a container, each of which stops at the first byte that
// differs.
#pragma once

#include <cstdint>
#include <span>

namespace Neuron::Crypto
{

/// True when the two runs of bytes are the same. The time taken depends on their sizes, which are not secret, and
/// not on their contents. Two runs of different sizes are never equal.
[[nodiscard]] bool ConstantTimeEqual(std::span<const std::uint8_t> _left, std::span<const std::uint8_t> _right) noexcept;

} // namespace Neuron::Crypto
