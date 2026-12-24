// Tests/PortProbe/FenceTrial.h
//
// What a process can still do behind a second fence, a restricted token beside its AppContainer (ADR-147). The suite starts
// the probe for it without the port, whose starts have no such token, so what the probe finds goes back in its exit status.
#pragma once

#include <optional>

namespace Neuron::FenceTrial
{

/// The status to end with, or nothing if this isn't a start of the trial.
[[nodiscard]] std::optional<int> Run();

} // namespace Neuron::FenceTrial
