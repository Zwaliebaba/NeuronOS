// Platform/OpenPort.h
//
// How a process gets its port (ADR-025). Its main calls this once and hands what it returns to the code that runs
// there. Each platform's port defines it, and the linker takes the one the process is built with, so no code outside a
// port names a platform. At most one port is open in a process at a time: a second call while one is open fails
// Invalid.
#pragma once

#include "Platform/Port.h"
#include "Platform/PortFault.h"

#include <expected>
#include <memory>

namespace Neuron::Platform
{

[[nodiscard]] std::expected<std::unique_ptr<Port>, PortFault> OpenPort() noexcept;

} // namespace Neuron::Platform
