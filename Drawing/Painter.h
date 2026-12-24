// Drawing/Painter.h
//
// A scene as pixels, on the CPU and in whole numbers alone: the same scene gives the same bytes in every build.
#pragma once

#include "Drawing/Geometry.h"
#include "Drawing/Scene.h"
#include "Drawing/Surface.h"

namespace Neuron::Drawing
{

/// Draws what the scene has in `_part`, on top of what is on the surface. Each pixel in it gets what it would get if
/// the whole were drawn, so a part can be drawn again by itself, on the ground it was first drawn on.
void Paint(const Scene& _scene, const PixelRectangle& _part, Surface& _surface) noexcept;

} // namespace Neuron::Drawing
