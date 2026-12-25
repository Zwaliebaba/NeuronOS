// PCode/ComponentShape.h
//
// What has to be known of a component to start it: its interfaces in the order it lists them, and what it takes of
// memory. An app's manifest says it of every build, so that whoever starts an instance needs to read no component. The
// instance itself holds the component against it before anything runs (ADR-142).
#pragma once

#include "PCode/InterfaceEncoding.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace Neuron::PCode
{

/// The most a shape can say. A component with more than this runs in no app.
inline constexpr std::size_t SHAPE_INTERFACES_MAX = 256;
inline constexpr std::size_t SHAPE_OPERATIONS_MAX = 256; // of one interface

struct InterfaceShape
{
  InterfaceRole role = InterfaceRole::Imported;
  std::array<std::uint8_t, INTERFACE_HASH_BYTES> hash{};
  LinkKind linkKind = LinkKind::Fused;
  std::vector<OperationKind> operations;

  bool operator==(const InterfaceShape&) const = default;
};

struct ComponentShape
{
  std::vector<InterfaceShape> interfaces;
  std::uint64_t memoryBytes = 0;
  std::uint64_t frameSlotCount = 0;

  bool operator==(const ComponentShape&) const = default;
};

} // namespace Neuron::PCode
