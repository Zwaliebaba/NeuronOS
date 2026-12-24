// BrokerCore/StandingKey.h
//
// The standing key of a device that has a lock (ADR-144, "What a locked device is to the others"). Each time a person
// unlocks the device, its broker draws a new one, has the working key sign a certificate for it, and has the store
// keep both in the clear. A locked broker proves its sessions with it: it has no other key then. The key signs the
// certificates of such sessions and nothing else, and it is worth those until its certificate ends.
#pragma once

#include "BrokerCore/LocalIdentity.h"
#include "BrokerCore/ServingParts.h"
#include "Platform/Port.h"

#include <cstdint>
#include <optional>
#include <vector>

namespace Neuron::BrokerCore
{

/// A new standing key with its certificate, as the store keeps it (Encoding::StandingKeys). The certificate ends
/// after 30 days, or with the working key's own certificate where that is sooner: it is worth nothing after that
/// anyway, and a thief is told nothing longer than it holds. None where the device has no working key that counts
/// now, where a key could not be drawn, or where nothing could be signed.
[[nodiscard]] std::optional<std::vector<std::uint8_t>> MakeStandingKeys(Platform::Port& _port, const LocalIdentity& _identity) noexcept;

/// Makes one and has the store keep it, in the place of the one before. Nobody waits for it: a device whose standing
/// key was not kept receives nothing while it is locked, and gets another when it is unlocked next.
void KeepNewStandingKey(ServingParts& _parts) noexcept;

} // namespace Neuron::BrokerCore
