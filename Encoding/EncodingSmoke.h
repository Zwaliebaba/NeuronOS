// Encoding/EncodingSmoke.h
//
// A placeholder for the canonical encodings, and nothing else. It gives Encoding.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives EncodingTests'
// SuiteSmoke something of this library to call. Delete it, with EncodingSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::Encoding
{

[[nodiscard]] std::uint32_t EncodingSmokeValue() noexcept;

} // namespace Neuron::Encoding
