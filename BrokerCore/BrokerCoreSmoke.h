// BrokerCore/BrokerCoreSmoke.h
//
// A placeholder for the identity broker, and nothing else. It gives BrokerCore.lib one public symbol, because lib.exe reports
// LNK4221 for an archive whose objects define none and CI's /warnaserror makes that fatal, and it gives BrokerCoreTests'
// SuiteSmoke something of this library to call. Delete it, with BrokerCoreSmoke.cpp, when the first real code lands here, never
// before (the SuiteSmoke rule, AGENTS.md §3).
#pragma once

#include <cstdint>

namespace Neuron::BrokerCore
{

[[nodiscard]] std::uint32_t BrokerCoreSmokeValue() noexcept;

} // namespace Neuron::BrokerCore
