// Tools/FixtureCore/FixtureCoreSmoke.h
//
// A placeholder for the fixture tool, and nothing else. It gives FixtureCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives FixtureCoreTests'
// SuiteSmoke something of this library to call. Delete it, with FixtureCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::FixtureCore
{

[[nodiscard]] std::uint32_t FixtureCoreSmokeValue() noexcept;

} // namespace Neuron::FixtureCore
