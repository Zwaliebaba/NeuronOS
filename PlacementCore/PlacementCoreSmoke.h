// PlacementCore/PlacementCoreSmoke.h
//
// A placeholder for the placement scheduler, and nothing else. It gives PlacementCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives PlacementCoreTests'
// SuiteSmoke something of this library to call. Delete it, with PlacementCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::PlacementCore
{

[[nodiscard]] std::uint32_t PlacementCoreSmokeValue() noexcept;

} // namespace Neuron::PlacementCore
