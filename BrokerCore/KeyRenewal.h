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

/// Called at the start and whenever the key log holds other events than before. Begins the renewal where it is due and
/// not under way; it ends with ServingParts::hasNewKey set, which ends the broker. It also says on the console when the
/// log stops this device for good: the event that added it is void, as a switch leaves it (ADR-078), or the list of
/// accepted algorithms has none its working key signs with (ADR-079).
void RenewWorkingKeyIfLifted(ServingParts& _parts) noexcept;

} // namespace Neuron::BrokerCore
