// Platform/Crc32c.h
//
// CRC-32C (Castagnoli), which finds a torn or damaged record in a byte store (ADR-025). It is not cryptography and
// defends against nobody: what names or signs a thing is a hash (AGENTS.md R28), and this is neither.
#pragma once

#include <cstdint>
#include <span>

namespace Neuron::Platform
{

/// The CRC-32C of the bytes, or of everything given so far and then the bytes: _crc is 0 to begin, and after that what
/// the last call returned.
[[nodiscard]] std::uint32_t Crc32c(std::uint32_t _crc, std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Platform
