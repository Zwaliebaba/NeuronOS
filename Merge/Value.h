// Merge/Value.h
//
// What a register holds, a set's element, a sequence's element and a map's key or plain value (ADR-048): bytes, which
// the merge types give no meaning. Anything larger than the ceiling is a blob, and the value is its hash.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Merge
{

inline constexpr std::size_t VALUE_BYTES_MAX = 65536;

using Value = std::vector<std::uint8_t>;

/// A value inside a merge object, as a reader is shown it. It stays valid for as long as the object does, because an
/// object never lets go of an operation.
using ValueView = std::span<const std::uint8_t>;

} // namespace Neuron::Merge
