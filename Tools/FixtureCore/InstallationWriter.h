// Tools/FixtureCore/InstallationWriter.h
//
// Puts a fixture's records into the object store of one installation, through the port the store itself reads it
// with (Platform/Port.h). The installation is opened on the port already.
#pragma once

#include "Platform/Port.h"
#include "Tools/FixtureCore/FixtureFault.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <vector>

namespace Neuron::FixtureCore
{

/// Appends the records to the installation's object store, which must hold none, and returns once they are durable.
/// It waits no longer than `_timeoutNanoseconds` for each thing the store has to say.
[[nodiscard]] std::expected<void, FixtureFault> WriteStore(Platform::Port& _port, std::span<const std::vector<std::uint8_t>> _records,
                                                           std::uint64_t _timeoutNanoseconds) noexcept;

/// The same after whatever the store holds already, of a stopped installation: what a tool adds to it later.
[[nodiscard]] std::expected<void, FixtureFault> AppendToStore(Platform::Port& _port, std::span<const std::vector<std::uint8_t>> _records,
                                                              std::uint64_t _timeoutNanoseconds) noexcept;

} // namespace Neuron::FixtureCore
