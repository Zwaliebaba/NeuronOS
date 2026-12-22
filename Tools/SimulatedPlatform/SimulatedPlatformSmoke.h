// Tools/SimulatedPlatform/SimulatedPlatformSmoke.h
//
// A placeholder for the platform contract simulated in one process, and nothing else. It gives SimulatedPlatform.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives SimulatedPlatformTests'
// SuiteSmoke something of this library to call. Delete it, with SimulatedPlatformSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::SimulatedPlatform
{

[[nodiscard]] std::uint32_t SimulatedPlatformSmokeValue() noexcept;

} // namespace Neuron::SimulatedPlatform
