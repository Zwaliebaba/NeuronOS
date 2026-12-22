// ObjectStoreCore/ObjectStoreCoreSmoke.h
//
// A placeholder for the object store, and nothing else. It gives ObjectStoreCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives ObjectStoreCoreTests'
// SuiteSmoke something of this library to call. Delete it, with ObjectStoreCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::ObjectStoreCore
{

[[nodiscard]] std::uint32_t ObjectStoreCoreSmokeValue() noexcept;

} // namespace Neuron::ObjectStoreCore
