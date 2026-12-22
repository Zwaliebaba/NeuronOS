// Tools/FixtureCore/ComponentInterface.h
//
// The interface an active object is called by, taken from the component that runs it (Design/Components.md, "The
// component file"). The tool does not verify the component: the runtime does that before it runs one.
#pragma once

#include "Crypto/Hash256.h"
#include "Tools/FixtureCore/FixtureFault.h"

#include <cstdint>
#include <expected>
#include <span>

namespace Neuron::FixtureCore
{

/// The hash of the description of the one interface `_component` exports.
[[nodiscard]] std::expected<Crypto::Hash256, FixtureFault> ExportedInterfaceOf(std::span<const std::uint8_t> _component) noexcept;

} // namespace Neuron::FixtureCore
