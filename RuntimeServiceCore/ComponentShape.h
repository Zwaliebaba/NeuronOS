// RuntimeServiceCore/ComponentShape.h
//
// What the runtime's service needs to know of a component to start an instance of it: its interfaces in the order it
// lists them, and what it asks for in memory. The interpreter is not here: it runs in the instance's process.
#pragma once

#include "Crypto/Hash256.h"
#include "PCode/InterfaceEncoding.h"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

/// R8: a public aggregate, so plain fields.
struct InterfaceShape
{
  PCode::InterfaceRole role = PCode::InterfaceRole::Imported;
  Crypto::Hash256 hash{};
  PCode::LinkKind linkKind = PCode::LinkKind::Fused;
  std::vector<PCode::OperationKind> operations;
};

/// R8: a public aggregate, so plain fields.
struct ComponentShape
{
  std::vector<InterfaceShape> interfaces;
  std::uint64_t memoryBytes = 0;
  std::uint64_t frameSlotCount = 0;
};

/// Reads a component's shape, or nothing where the bytes are not a component that verifies.
using ShapeReader = std::optional<ComponentShape> (*)(std::span<const std::uint8_t> _file) noexcept;

/// The reader the service runs with: Runtime::Component::Verify.
[[nodiscard]] std::optional<ComponentShape> ReadComponentShape(std::span<const std::uint8_t> _file) noexcept;

} // namespace Neuron::RuntimeServiceCore
