// Encoding/RuntimePlacementCalls.cpp
#include "pch.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "Encoding/ServiceLayouts.h"

namespace Neuron::Encoding
{

template <> struct LastNumber<PlacementReason>
{
  static constexpr PlacementReason VALUE = PlacementReason::NotReachable;
};

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RankHosts>& _rank) noexcept
{
  DescribeName(_archive, _rank.object);
  _archive.List(_rank.hosts, 1, SERVICE_LIST_MAX, [&_archive](auto& _host) { Describe(_archive, _host); });
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<RankedHost>& _host) noexcept
{
  DescribeName(_archive, _host.device);
  _archive.Enumerated(_host.reason);
}

template <class Archive> void Describe(Archive& _archive, typename Archive::template Field<HostsRanked>& _ranked) noexcept
{
  _archive.List(_ranked.hosts, 0, SERVICE_LIST_MAX, [&_archive](auto& _host) { Describe(_archive, _host); });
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
