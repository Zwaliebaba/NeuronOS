// Ipc/IpcSmoke.h
//
// A placeholder for the IPC between the processes, and nothing else. It gives Ipc.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives IpcTests'
// SuiteSmoke something of this library to call. Delete it, with IpcSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::Ipc
{

[[nodiscard]] std::uint32_t IpcSmokeValue() noexcept;

} // namespace Neuron::Ipc
