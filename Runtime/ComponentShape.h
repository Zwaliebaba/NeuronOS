// Runtime/ComponentShape.h
//
// The shape of a component, as the component itself has it (PCode/ComponentShape.h). Only what may take a component
// apart uses this: whoever makes an app, and the confined processes. The runtime's service goes by the manifest (ADR-142).
#pragma once

#include "PCode/ComponentShape.h"
#include "Runtime/Component.h"

#include <cstdint>
#include <optional>
#include <span>

namespace Neuron::Runtime
{

[[nodiscard]] PCode::ComponentShape ShapeOf(const Component& _component) noexcept;

/// The shape of a component's file, or nothing where the bytes are not a component that verifies.
[[nodiscard]] std::optional<PCode::ComponentShape> ReadComponentShape(std::span<const std::uint8_t> _file) noexcept;

} // namespace Neuron::Runtime
