// Encoding/RuntimePlacementCalls.h
//
// The one call the placement scheduler serves (ADR-094; Design/Execution.md, "Placement"). It is given machines and
// what is known of them, leaves out those that a constraint rules out, ranks the rest and says why. It never adds a
// machine and asks nothing of anybody.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/EncodingFault.h"
#include "Encoding/ServiceAnswer.h"
#include "Encoding/ServiceParts.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <variant>
#include <vector>

namespace Neuron::Encoding
{

/// What is known of something that a constraint asks after. Unknown never passes one.
enum class Fact : std::uint8_t
{
  Unknown = 1,
  No = 2,
  Yes = 3
};

/// Hardware that a component may require. The numbers are also those in the stored description of your machines.
enum class HardwareKind : std::uint8_t
{
  Gpu = 1
};

/// How a machine is powered. The numbers are also those in the stored description of your machines.
enum class EnergyState : std::uint8_t
{
  Mains = 1,
  Battery = 2,
  BatteryLow = 3
};

[[nodiscard]] constexpr bool IsEnergyState(std::uint8_t _number) noexcept
{
  return _number >= static_cast<std::uint8_t>(EnergyState::Mains) && _number <= static_cast<std::uint8_t>(EnergyState::BatteryLow);
}

/// A region by the name you gave it, such as "eu-west". Two regions are one only if their names are the same bytes.
using RegionName = std::vector<std::uint8_t>;

inline constexpr std::size_t REGION_NAME_BYTES_MAX = 32;
inline constexpr std::size_t REGIONS_MAX = 64;
inline constexpr std::size_t HARDWARE_KINDS_MAX = 16;

/// 1 to REGION_NAME_BYTES_MAX lower-case letters, digits and hyphens, so that two names that look alike are alike.
[[nodiscard]] bool IsRegionName(std::span<const std::uint8_t> _name) noexcept;

/// What the shared description of your machines says of one, seen from the device that asks. What is absent is unknown.
/// It holds no role and no place: those are in HostCandidate, from the key-event log.
struct MachineMeasurements
{
  std::vector<HardwareKind> hardware;       // what it is known to have, in ascending order
  std::optional<std::uint64_t> memoryBytes; // the most that one instance may have there
  std::optional<RegionName> region;
  std::optional<std::uint64_t> latencyMicroseconds; // there and back, from the device that asks
  std::optional<std::uint64_t> costMicrocentsPerHour;
  std::optional<EnergyState> energy;

  bool operator==(const MachineMeasurements&) const = default;
};

/// A machine that was offered, with all that is known of it for this piece of work.
struct PlacementCandidate
{
  HostCandidate host;
  MachineMeasurements measured;
  Fact reachesObjects = Fact::Unknown;  // the objects the instance needs
  Fact isCleared = Fact::Unknown;       // a node only: all those objects were placed on it
  Fact hasCapabilities = Fact::Unknown; // the capabilities the instance needs are valid there
  Fact holdsData = Fact::Unknown;       // the objects are there already; ranks and rules nothing out

  bool operator==(const PlacementCandidate&) const = default;
};

/// What the work asks of a machine.
struct WorkNeeds
{
  Fact isSensitive = Fact::Unknown;
  Fact isRegionLimited = Fact::Unknown;
  std::vector<RegionName> regions;    // in ascending order; there exactly when the work is limited to regions
  std::vector<HardwareKind> hardware; // in ascending order
  std::uint64_t memoryBytes = 0;      // zero where it needs no more than every machine gives

  bool operator==(const WorkNeeds&) const = default;
};

inline constexpr std::uint16_t RANKING_WEIGHT_MAX = 1000;
inline constexpr std::uint16_t RANKING_PENALTY_MAX = 1000;

/// How much each thing counts when machines are ranked, against the others. Each is at most RANKING_WEIGHT_MAX.
struct RankingWeights
{
  std::uint16_t data = 0; // that the data is there already
  std::uint16_t latency = 0;
  std::uint16_t cost = 0;
  std::uint16_t energy = 0;

  bool operator==(const RankingWeights&) const = default;
};

struct RankHosts
{
  Crypto::Hash256 object{};
  WorkNeeds needs;
  std::vector<PlacementCandidate> hosts; // at least one, in the hosting set's order
  std::optional<RankingWeights> weights; // yours; without them the scheduler takes its default
  std::optional<EnergyState> energyHere; // of the device that asks, which the default goes by
  std::optional<Crypto::Hash256> chosen; // the machine you chose yourself

  bool operator==(const RankHosts&) const = default;
};

using RuntimeToPlacement = std::variant<RankHosts>;

/// Why a machine stands above the next one. Every placement explains itself.
enum class PlacementReason : std::uint8_t
{
  NothingAfter = 1, // it is the last, or the only one
  Chosen = 2,       // you chose it
  Reachable = 3,    // it was reachable when last heard of, and the next one was not
  Data = 4,         // of what the weights weigh, this made the most difference; so for the next three
  Latency = 5,
  Cost = 6,
  Energy = 7,
  ThisDevice = 8,  // the two weigh the same, and this is the device that asks
  HostingOrder = 9 // the two weigh the same, and it was given first
};

/// What rules a machine out: the six of Design/Execution.md, "Placement", in its order.
enum class PlacementConstraint : std::uint8_t
{
  Sensitivity = 1,
  Region = 2,
  Reach = 3,
  Clearance = 4,
  Hardware = 5,
  Capabilities = 6
};

/// What stands against a machine, each from 0, the best, to RANKING_PENALTY_MAX, before the weights.
struct RankingPenalties
{
  std::uint16_t data = 0;
  std::uint16_t latency = 0;
  std::uint16_t cost = 0;
  std::uint16_t energy = 0;

  bool operator==(const RankingPenalties&) const = default;
};

struct RankedHost
{
  Crypto::Hash256 device{};
  PlacementReason reason = PlacementReason::NothingAfter;
  RankingPenalties penalties;

  bool operator==(const RankedHost&) const = default;
};

struct LeftOutHost
{
  Crypto::Hash256 device{};
  std::vector<PlacementConstraint> constraints; // every one it fails, at least one, in ascending order

  bool operator==(const LeftOutHost&) const = default;
};

/// Every machine that was given is in one of the two lists, once, and no other is in either. Where `hosts` is empty the
/// outcome is Rejected, with NoMachineFits.
struct HostsRanked
{
  std::vector<RankedHost> hosts; // the best first
  std::vector<LeftOutHost> leftOut;
  RankingWeights weights; // those that were used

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
