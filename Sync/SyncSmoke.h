// Sync/SyncSmoke.h
//
// A placeholder for which changes and chunks each side lacks, and nothing else. It gives Sync.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives SyncTests'
// SuiteSmoke something of this library to call. Delete it, with SyncSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::Sync
{

[[nodiscard]] std::uint32_t SyncSmokeValue() noexcept;

} // namespace Neuron::Sync
