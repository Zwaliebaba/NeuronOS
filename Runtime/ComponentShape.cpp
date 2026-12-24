// Runtime/ComponentShape.cpp
#include "pch.h"
#include "Runtime/ComponentShape.h"

namespace Neuron::Runtime
{

PCode::ComponentShape ShapeOf(const Component& _component) noexcept
{
  PCode::ComponentShape shape{
    .interfaces = {}, .memoryBytes = _component.Header().memoryBytes, .frameSlotCount = _component.Header().frameSlotCount};
  for (const ComponentInterface& entry : _component.Interfaces())
  {
    PCode::InterfaceShape& added = shape.interfaces.emplace_back();
    added.role = entry.role;
    added.hash = entry.hash;
    added.linkKind = entry.description.linkKind;
    for (const PCode::OperationDescription& operation : entry.description.operations)
    {
      added.operations.push_back(operation.kind);
    }
  }
  return shape;
}

std::optional<PCode::ComponentShape> ReadComponentShape(std::span<const std::uint8_t> _file) noexcept
{
  const auto component = Component::Verify(_file);
  return component ? std::optional(ShapeOf(*component)) : std::nullopt;
}

} // namespace Neuron::Runtime
