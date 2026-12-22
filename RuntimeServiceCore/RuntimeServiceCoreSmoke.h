// RuntimeServiceCore/RuntimeServiceCoreSmoke.h
//
// A placeholder for the runtime service, and nothing else. It gives RuntimeServiceCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives RuntimeServiceCoreTests'
// SuiteSmoke something of this library to call. Delete it, with RuntimeServiceCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::RuntimeServiceCore
{

[[nodiscard]] std::uint32_t RuntimeServiceCoreSmokeValue() noexcept;

} // namespace Neuron::RuntimeServiceCore
