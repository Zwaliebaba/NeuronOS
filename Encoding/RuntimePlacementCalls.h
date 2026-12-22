// Encoding/RuntimePlacementCalls.h
//
// The one call the placement scheduler serves (ADR-111; Design/Execution.md, "Placement"). It ranks the machines it is
// given and never adds one. It asks nothing of anybody.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"

#include <cstdint>
#include <expected>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

struct RankHosts
{
  Crypto::Hash256 object{};
  std::vector<HostCandidate> hosts; // at least one, in the hosting set's order

  bool operator==(const RankHosts&) const = default;
};

using RuntimeToPlacement = std::variant<RankHosts>;

/// Why a machine stands where it does. Every placement explains itself.
enum class PlacementReason : std::uint8_t
{
  ThisDevice = 1,  // the call need not leave the machine
  Reachable = 2,   // the hosting set's order, among those that were reachable
  NotReachable = 3 // was not when last heard of: tried only after the others
};

struct RankedHost
{
  Crypto::Hash256 device{};
  PlacementReason reason = PlacementReason::ThisDevice;

  bool operator==(const RankedHost&) const = default;
};

struct HostsRanked
{
  std::vector<RankedHost> hosts; // the best first; only machines that were given, each at most once

  bool operator==(const HostsRanked&) const = default;
};

using RuntimeToPlacementAnswer = ServiceAnswer<std::variant<HostsRanked>>;

[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault> WriteRuntimeToPlacement(const RuntimeToPlacement& _request) noexcept;
[[nodiscard]] std::expected<RuntimeToPlacement, EncodingFault> ReadRuntimeToPlacement(std::span<const std::uint8_t> _bytes) noexcept;
[[nodiscard]] std::expected<std::vector<std::uint8_t>, EncodingFault>
WriteRuntimeToPlacementAnswer(const RuntimeToPlacementAnswer& _answer) noexcept;
[[nodiscard]] std::expected<RuntimeToPlacementAnswer, EncodingFault>
ReadRuntimeToPlacementAnswer(std::span<const std::uint8_t> _bytes) noexcept;

} // namespace Neuron::Encoding
