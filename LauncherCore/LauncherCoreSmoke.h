// LauncherCore/LauncherCoreSmoke.h
//
// A placeholder for the launcher, and nothing else. It gives LauncherCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives LauncherCoreTests'
// SuiteSmoke something of this library to call. Delete it, with LauncherCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::LauncherCore
{

[[nodiscard]] std::uint32_t LauncherCoreSmokeValue() noexcept;

} // namespace Neuron::LauncherCore
