// BrokerCore/KeyRenewal.h
//
// A new working key after a lift (Design/Identity.md, "Held for review"; ADR-033). A lift that does not accept
// everything counts a device's later work only under a working key whose certificate names the lift. So a device that
// learns of such a lift of its own suspension makes a new working key, certifies it with its device key, and has the
// store keep both in one commit. It signs nothing meanwhile, and it starts again to serve under the new key.
#pragma once

#include "BrokerCore/ServingParts.h"

namespace Neuron::BrokerCore
{

/// Begins the renewal where it is due and not under way. It ends with ServingParts::hasNewKey set, which ends the broker.
void RenewWorkingKeyIfLifted(ServingParts& _parts) noexcept;

} // namespace Neuron::BrokerCore
