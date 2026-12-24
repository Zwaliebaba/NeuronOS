// Drawing/Outline.h
//
// A scene in words: what is on the screen, what each thing is called and where it is, in the order it is read. It is
// what a screen reader's side of a port will be given, and what a test of a view can look at. NeuronCore draws its own
// screen, so nothing else on the machine knows (ADR-120).
#pragma once

#include "Drawing/DrawList.h"
#include "Drawing/Geometry.h"
#include "Drawing/Scene.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Neuron::Drawing
{

/// A name taken from the text inside an item is cut off here.
inline constexpr std::size_t DERIVED_NAME_BYTES_MAX = 1024;

struct OutlineEntry
{
  static constexpr std::size_t NO_PARENT = SIZE_MAX;

  std::uint32_t id = 0;
  Role role = Role::None;
  std::uint32_t states = 0; // its own, and SECRET when an item around it is
  /// The name it was given, or that of the item that labels it if that has one, or for what is read as one thing the text inside it.
  std::string name;
  std::size_t parent = NO_PARENT; // its place in the outline
  PixelRectangle box;
  PixelRectangle visible;
  std::size_t item = 0; // its place among the scene's items, for the rest of its description
};

/// The items that have something to say. Those of the role None are left out and what is inside them is not, and a
/// Decoration is left out with everything inside it.
[[nodiscard]] std::vector<OutlineEntry> MakeOutline(const Scene& _scene) noexcept;

/// Whether an item of this role is of no use without a name.
[[nodiscard]] bool NeedsName(Role _role) noexcept;

/// The ids of the items that need a name and have none. A view's own tests ask for this: a list with such an item is
/// still drawn, because an owner is better off with a button that is not told than with an empty window.
[[nodiscard]] std::vector<std::uint32_t> ItemsWithoutName(const std::vector<OutlineEntry>& _outline) noexcept;

} // namespace Neuron::Drawing
