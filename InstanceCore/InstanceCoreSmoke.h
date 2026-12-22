// InstanceCore/InstanceCoreSmoke.h
//
// A placeholder for an instance's program, and nothing else. It gives InstanceCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives InstanceCoreTests'
// SuiteSmoke something of this library to call. Delete it, with InstanceCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::InstanceCore
{

[[nodiscard]] std::uint32_t InstanceCoreSmokeValue() noexcept;

} // namespace Neuron::InstanceCore
