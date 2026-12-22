// RuntimeServiceCore/ComponentShape.cpp
#include "pch.h"
#include "RuntimeServiceCore/ComponentShape.h"
#include "Runtime/Component.h"

namespace Neuron::RuntimeServiceCore
{

std::optional<ComponentShape> ReadComponentShape(std::span<const std::uint8_t> _file) noexcept
{
  const auto component = Runtime::Component::Verify(_file);
  if (!component)
  {
    return std::nullopt;
  }
  ComponentShape shape{.interfaces = {},
                       .memoryBytes = component->Header().memoryBytes,
                       .frameSlotCount = component->Header().frameSlotCount};
  for (const Runtime::ComponentInterface& entry : component->Interfaces())
  {
    InterfaceShape& added = shape.interfaces.emplace_back();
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

} // namespace Neuron::RuntimeServiceCore
