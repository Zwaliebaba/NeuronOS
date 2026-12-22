// Session/SessionSmoke.h
//
// A placeholder for the session's state machine, and nothing else. It gives Session.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives SessionTests'
// SuiteSmoke something of this library to call. Delete it, with SessionSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::Session
{

[[nodiscard]] std::uint32_t SessionSmokeValue() noexcept;

} // namespace Neuron::Session
