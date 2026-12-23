// Drawing/WorkMeter.h
//
// How much drawing one element takes at most, before any of it is drawn (ADR-121). One process draws for every view,
// so a list that asks for more than its share is refused and not merely slow.
#pragma once

#include "Drawing/FontSet.h"
#include "Drawing/PixelScale.h"
#include "Drawing/Scene.h"

#include <cstdint>

namespace Neuron::Drawing
{

struct ElementWork
{
  std::int64_t work = 0;
  std::int64_t edgeCount = 0;
};

/// `_layout` is that of a text, and null for anything else.
[[nodiscard]] ElementWork MeasureWork(const Command& _command, const SceneElement& _element, const TextLayout* _layout,
                                      const FontSet& _fonts, const PixelScale& _scale) noexcept;

} // namespace Neuron::Drawing
