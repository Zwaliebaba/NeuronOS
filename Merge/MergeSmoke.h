// Merge/MergeSmoke.h
//
// A placeholder for the merge types, and nothing else. It gives Merge.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives MergeTests'
// SuiteSmoke something of this library to call. Delete it, with MergeSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::Merge
{

[[nodiscard]] std::uint32_t MergeSmokeValue() noexcept;

} // namespace Neuron::Merge
