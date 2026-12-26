// WorkspaceCore/Machines.h
//
// The shared description of your machines (Design/Execution.md, "Machines" and "Placement"; ADR-095): a merge object
// that your home and cache devices hold and write, and placement reads. It is one flat map, as every object here is.
//
// **It holds measurements and nothing else.** Whether a machine is yours, its role and whether a node stands on your
// premises are root-signed facts in the key-event log. There is no entry for them here and no way to ask for one, so a
// device that writes the description can't promote itself or another.
//
// A machine's name is its device's, as the key-event log names it. What two devices wrote apart and differs is unknown
// until one of them is written again, and unknown never passes a constraint.
#pragma once

#include "Crypto/Hash256.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::WorkspaceCore
{

/// An object of this type is the description, as its creation states it.
inline constexpr std::uint32_t MACHINES_OBJECT_TYPE = 12;

/// Every edit below is false, with nothing added, where a machine's name is zeros or a value is none.

/// Whether the machine has hardware of this kind.
[[nodiscard]] bool SetHardware(Edit& _edit, const Crypto::Hash256& _machine, Encoding::HardwareKind _kind, bool _isThere) noexcept;
/// The most memory that one instance may have there.
[[nodiscard]] bool SetMemory(Edit& _edit, const Crypto::Hash256& _machine, std::uint64_t _memoryBytes) noexcept;
[[nodiscard]] bool SetRegion(Edit& _edit, const Crypto::Hash256& _machine, const Encoding::RegionName& _region) noexcept;
/// How long a message takes from one machine to another and back, as the first has measured it.
[[nodiscard]] bool SetLatency(Edit& _edit, const Crypto::Hash256& _from, const Crypto::Hash256& _to,
                              std::uint64_t _latencyMicroseconds) noexcept;
[[nodiscard]] bool SetCost(Edit& _edit, const Crypto::Hash256& _machine, std::uint64_t _costMicrocentsPerHour) noexcept;
[[nodiscard]] bool SetEnergy(Edit& _edit, const Crypto::Hash256& _machine, Encoding::EnergyState _energy) noexcept;

/// What the description says of a machine, for a device `_from` that would call it.
[[nodiscard]] Encoding::MachineMeasurements MeasurementsOf(const MergeDocument& _machines, const Crypto::Hash256& _from,
                                                           const Crypto::Hash256& _machine) noexcept;

/// Every value that stands there for what a person types in, each once: none, one, or those that two devices wrote apart.
struct WrittenOfMachine
{
  std::vector<Encoding::RegionName> regions;
  std::vector<std::uint64_t> costsMicrocentsPerHour;
  std::vector<Encoding::EnergyState> energies;

  bool operator==(const WrittenOfMachine&) const = default;
};
[[nodiscard]] WrittenOfMachine WrittenOf(const MergeDocument& _machines, const Crypto::Hash256& _machine) noexcept;

/// Whether a latency is far enough from the one written to be written again: twice as long, or half. The object keeps
/// every version it ever had, so each small change can't have one. Up to two milliseconds all are alike: machines beside
/// each other would have one after another, and it makes no difference to where work runs.
[[nodiscard]] bool IsLatencyWorthWriting(std::optional<std::uint64_t> _writtenMicroseconds, std::uint64_t _measuredMicroseconds) noexcept;

} // namespace Neuron::WorkspaceCore
