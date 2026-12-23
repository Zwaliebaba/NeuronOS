// Encoding/RuntimePlacementCalls.cpp
#include "pch.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/ServiceLayouts.h"

#include <algorithm>

namespace Neuron::Encoding
{

template <> struct LastNumber<Fact>
{
  static constexpr Fact VALUE = Fact::Yes;
};

template <> struct LastNumber<HardwareKind>
{
  static constexpr HardwareKind VALUE = HardwareKind::Gpu;
};

template <> struct LastNumber<EnergyState>
{
  static constexpr EnergyState VALUE = EnergyState::BatteryLow;
};

template <> struct LastNumber<PlacementReason>
{
  static constexpr PlacementReason VALUE = PlacementReason::HostingOrder;
};

template <> struct LastNumber<PlacementConstraint>
{
  static constexpr PlacementConstraint VALUE = PlacementConstraint::Capabilities;
};

bool IsRegionName(std::span<const std::uint8_t> _name) noexcept
{
  return !_name.empty() && _name.size() <= REGION_NAME_BYTES_MAX &&
         std::ranges::all_of(_name, [](std::uint8_t _byte)
                             { return (_byte >= 'a' && _byte <= 'z') || (_byte >= '0' && _byte <= '9') || _byte == '-'; });
}

namespace
{

/// Numbers of a stated list in ascending order, so that none is there twice.
template <class Archive, class Numbers>
void DescribeNumbers(Archive& _archive, Numbers& _numbers, std::size_t _minCount, std::size_t _maxCount) noexcept
{
  std::uint8_t previous = 0;
  _archive.List(_numbers, _minCount, _maxCount,
                [&_archive, &previous](auto& _number)
                {
                  _archive.Enumerated(_number);
                  _archive.Require(previous < static_cast<std::uint8_t>(_number), EncodingFault::NotInOrder);
                  previous = static_cast<std::uint8_t>(_number);
                });
}

template <class Archive> void DescribeRegion(Archive& _archive, typename Archive::template Field<RegionName>& _region) noexcept
{
  _archive.Bytes(_region, 1, REGION_NAME_BYTES_MAX);
  _archive.Require(IsRegionName(_region), EncodingFault::UnknownNumber);
}

template <class Archive> void DescribeUpTo(Archive& _archive, typename Archive::template Field<std::uint16_t>& _number) noexcept
{
  static_assert(RANKING_WEIGHT_MAX == RANKING_PENALTY_MAX);
  _archive.U16(_number);
  _archive.Require(_number <= RANKING_WEIGHT_MAX, EncodingFault::SizeOutOfRange);
}

/// Weights and penalties: four numbers in one order.
template <class Archive, class Criteria> void DescribeCriteria(Archive& _archive, Criteria& _criteria) noexcept
{
  DescribeUpTo(_archive, _criteria.data);
  DescribeUpTo(_archive, _criteria.latency);
  DescribeUpTo(_archive, _criteria.cost);
  DescribeUpTo(_archive, _criteria.energy);
}

} // namespace

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<MachineMeasurements>& _measured) noexcept
{
  DescribeNumbers(_archive, _measured.hardware, 0, HARDWARE_KINDS_MAX);
  _archive.Optional(_measured.memoryBytes, [&_archive](auto& _bytes) { _archive.U64(_bytes); });
  _archive.Optional(_measured.region, [&_archive](auto& _region) { DescribeRegion(_archive, _region); });
  _archive.Optional(_measured.latencyMicroseconds, [&_archive](auto& _latency) { _archive.U64(_latency); });
  _archive.Optional(_measured.costMicrocentsPerHour, [&_archive](auto& _cost) { _archive.U64(_cost); });
  _archive.Optional(_measured.energy, [&_archive](auto& _energy) { _archive.Enumerated(_energy); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<PlacementCandidate>& _candidate) noexcept
{
  Describe(_archive, _candidate.host);
  Describe(_archive, _candidate.measured);
  _archive.Enumerated(_candidate.reachesObjects);
  _archive.Enumerated(_candidate.isCleared);
  _archive.Enumerated(_candidate.hasCapabilities);
  _archive.Enumerated(_candidate.holdsData);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<WorkNeeds>& _needs) noexcept
{
  _archive.Enumerated(_needs.isSensitive);
  _archive.Enumerated(_needs.isRegionLimited);
  RegionName previous;
  _archive.List(_needs.regions, 0, REGIONS_MAX,
                [&_archive, &previous](auto& _region)
                {
                  DescribeRegion(_archive, _region);
                  _archive.Require(previous < _region, EncodingFault::NotInOrder);
                  previous = _region;
                });
  _archive.Require(_needs.regions.empty() == (_needs.isRegionLimited != Fact::Yes), EncodingFault::Contradiction);
  DescribeNumbers(_archive, _needs.hardware, 0, HARDWARE_KINDS_MAX);
  _archive.U64(_needs.memoryBytes);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RankHosts>& _rank) noexcept
{
  DescribeName(_archive, _rank.object);
  Describe(_archive, _rank.needs);
  _archive.List(_rank.hosts, 1, SERVICE_LIST_MAX, [&_archive](auto& _host) { Describe(_archive, _host); });
  _archive.Optional(_rank.weights, [&_archive](auto& _weights) { DescribeCriteria(_archive, _weights); });
  _archive.Optional(_rank.energyHere, [&_archive](auto& _energy) { _archive.Enumerated(_energy); });
  _archive.Optional(_rank.chosen, [&_archive](auto& _device) { DescribeName(_archive, _device); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RankedHost>& _host) noexcept
{
  DescribeName(_archive, _host.device);
  _archive.Enumerated(_host.reason);
  DescribeCriteria(_archive, _host.penalties);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<LeftOutHost>& _host) noexcept
{
  DescribeName(_archive, _host.device);
  DescribeNumbers(_archive, _host.constraints, 1, static_cast<std::size_t>(PlacementConstraint::Capabilities));
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HostsRanked>& _ranked) noexcept
{
  _archive.List(_ranked.hosts, 0, SERVICE_LIST_MAX, [&_archive](auto& _host) { Describe(_archive, _host); });
  _archive.List(_ranked.leftOut, 0, SERVICE_LIST_MAX, [&_archive](auto& _host) { Describe(_archive, _host); });
  DescribeCriteria(_archive, _ranked.weights);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToPlacement(const RuntimeToPlacement& _request) noexcept
{
  return WriteServiceRequest(_request);
}

std::expected<RuntimeToPlacement, EncodingFault> ReadRuntimeToPlacement(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceRequest<RuntimeToPlacement>(_bytes);
}

std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToPlacementAnswer(const RuntimeToPlacementAnswer& _answer) noexcept
{
  return WriteServiceAnswer(_answer);
}

std::expected<RuntimeToPlacementAnswer, EncodingFault> ReadRuntimeToPlacementAnswer(std::span<const std::uint8_t> _bytes) noexcept
{
  return ReadServiceAnswer<RuntimeToPlacementAnswer>(_bytes);
}

} // namespace Neuron::Encoding
