// ScreenCore/ShippedFonts.h
//
// What NeuronCore writes with: IBM Plex Sans and IBM Plex Mono, the owner's choice (ADR-132). An I has its bars, an l
// its hook and a 1 its foot, because names are read here before something is approved.
#pragma once

#include "Drawing/FontSet.h"

#include <cstddef>
#include <cstdint>
#include <span>

namespace Neuron::ScreenCore
{

/// A font's file as Build/ShippedFonts.py wrote it down: eight bytes to a number, the first one lowest.
struct FontBytes
{
  std::span<const std::uint64_t> numbers;
  std::size_t byteCount = 0;
};

[[nodiscard]] FontBytes IBMPlexSansRegular() noexcept;
[[nodiscard]] FontBytes IBMPlexSansBold() noexcept;
[[nodiscard]] FontBytes IBMPlexMonoRegular() noexcept;
[[nodiscard]] FontBytes IBMPlexMonoBold() noexcept;

/// Both families, regular and bold. Reading them takes some milliseconds, so a process does it once.
[[nodiscard]] Drawing::FontSet MakeShippedFonts() noexcept;

} // namespace Neuron::ScreenCore
