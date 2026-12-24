// Encoding/RegionName.cpp
#include "pch.h"
#include "Encoding/RegionName.h"

#include <algorithm>

namespace Neuron::Encoding
{

bool IsRegionName(std::span<const std::uint8_t> _name) noexcept
{
  return !_name.empty() && _name.size() <= REGION_NAME_BYTES_MAX &&
         std::ranges::all_of(_name, [](std::uint8_t _byte)
                             { return (_byte >= 'a' && _byte <= 'z') || (_byte >= '0' && _byte <= '9') || _byte == '-'; });
}

bool Allows(const RegionLimit& _limit, std::span<const std::uint8_t> _region) noexcept
{
  return !_limit.isLimited ||
         std::ranges::any_of(_limit.regions, [_region](const RegionName& _allowed) { return std::ranges::equal(_allowed, _region); });
}

} // namespace Neuron::Encoding
