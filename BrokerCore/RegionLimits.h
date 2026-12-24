// BrokerCore/RegionLimits.h
//
// To which regions a task is limited, by the records this device holds (Encoding/TaskRegions.h; ADR-093).
//
// Every record that stands counts, and a region has to be in all of them. A record stands until another takes its
// place, and only a record of the device that decides the task now does that. So what arrives late, or was signed by a
// device that is gone, takes regions away and never adds one.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "Crypto/Hash256.h"
#include "Encoding/RegionName.h"

#include <vector>

namespace Neuron::BrokerCore
{

/// The records about a task that stand, by name in ascending order. While the task's creation is not here, none is
/// taken for replaced: Creations::TakeMissing names it then.
[[nodiscard]] std::vector<Crypto::Hash256> StandingLimitsOf(LocalIdentity& _identity, const Crypto::Hash256& _task) noexcept;

/// What they come to: where the task's data may go.
[[nodiscard]] Encoding::RegionLimit LimitOf(LocalIdentity& _identity, const Crypto::Hash256& _task) noexcept;

/// What both allow.
[[nodiscard]] Encoding::RegionLimit BothOf(const Encoding::RegionLimit& _one, const Encoding::RegionLimit& _other) noexcept;

/// Whether the second allows a region that the first doesn't.
[[nodiscard]] bool IsWider(const Encoding::RegionLimit& _before, const Encoding::RegionLimit& _after) noexcept;

} // namespace Neuron::BrokerCore
