// Encoding/HardwareKind.h
//
// Hardware that a component may need, and that a machine may have. An app's manifest says the one (ADR-096), the stored
// description of your machines the other (ADR-095), and placement holds them against each other (ADR-094).
#pragma once

#include <cstddef>
#include <cstdint>

namespace Neuron::Encoding
{

/// The numbers are the same in all three.
enum class HardwareKind : std::uint8_t
{
  Gpu = 1
};

inline constexpr std::size_t HARDWARE_KINDS_MAX = 16;

} // namespace Neuron::Encoding
