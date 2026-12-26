// Encoding/RegionName.h
//
// The name of a region, as a person gives it (ADR-095). Where a machine of yours is, where a machine that is not yours
// says it is, and where a task's data may go are all said with it, so that the three can be held against each other.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Neuron::Encoding
{

/// A region by the name you gave it, such as "eu-west". Two regions are one only if their names are the same bytes.
using RegionName = std::vector<std::uint8_t>;

inline constexpr std::size_t REGION_NAME_BYTES_MAX = 32;
inline constexpr std::size_t REGIONS_MAX = 64;

/// Where a task's data may go: anywhere, or to these. Limited to none, it goes nowhere.
struct RegionLimit
{
  bool isLimited = false;
  std::vector<RegionName> regions; // in ascending order, each once; none unless it limits

  bool operator==(const RegionLimit&) const = default;
};

[[nodiscard]] bool Allows(const RegionLimit& _limit, std::span<const std::uint8_t> _region) noexcept;

/// 1 to REGION_NAME_BYTES_MAX lower-case letters, digits and hyphens, so that two names that look alike are alike.
[[nodiscard]] bool IsRegionName(std::span<const std::uint8_t> _name) noexcept;

} // namespace Neuron::Encoding
