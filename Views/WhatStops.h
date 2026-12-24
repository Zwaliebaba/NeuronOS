// Views/WhatStops.h
//
// What rests on a root key and stops with it, sorted by what a person knows it as (ADR-041, ADR-107): on the page for
// replacing a root key, in the question before the signature, and afterwards on each thing that waits.
#pragma once

#include "Encoding/Approval.h"
#include "Encoding/TaskRequests.h"
#include "Views/ShownWorkspace.h"

#include <string>

namespace Neuron::Views
{

[[nodiscard]] WhatStops WhatStopsOf(const Encoding::WhatRestsOn& _resting) noexcept;
/// "Up to 1250 cents for payments by the object …, until …".
[[nodiscard]] std::string AmountWords(const Encoding::AllowSpending& _spending, const ShownWorkspace& _workspace) noexcept;
[[nodiscard]] const ShownObject* FindObject(const ShownWorkspace& _workspace, const Crypto::Hash256& _object) noexcept;

} // namespace Neuron::Views
