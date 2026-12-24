// CoreLibrary/DigitGroups.h
//
// How a number that names a thing is written for a person: hexadecimal digits in groups of four. Every place that shows
// one uses this, so that two of them can be compared.
#pragma once

#include <cstdint>
#include <span>
#include <string>

namespace Neuron::CoreLibrary
{

[[nodiscard]] std::string DigitGroups(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::CoreLibrary
