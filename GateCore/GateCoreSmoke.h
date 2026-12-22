// GateCore/GateCoreSmoke.h
//
// A placeholder for the network gate, and nothing else. It gives GateCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives GateCoreTests'
// SuiteSmoke something of this library to call. Delete it, with GateCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::GateCore
{

[[nodiscard]] std::uint32_t GateCoreSmokeValue() noexcept;

} // namespace Neuron::GateCore
