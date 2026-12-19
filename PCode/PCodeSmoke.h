// PCode/PCodeSmoke.h
//
// A placeholder, and nothing else. It gives PCode.lib one public symbol, because lib.exe reports LNK4221 for an
// archive whose objects define none and CI's /warnaserror makes that fatal, and it gives PCodeTests' SuiteSmoke
// something of this library to call. Delete it, with PCodeSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::PCode
{

[[nodiscard]] std::uint32_t PCodeSmokeValue() noexcept;

} // namespace Neuron::PCode
