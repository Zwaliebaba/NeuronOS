// ScreenCore/StandInFont.h
//
// Letters to read until the owner chooses a font (ADR-106). They are drawn here, stroke by stroke, and come from no
// font: the tree holds no font file and nothing of one. They have the letters of ASCII, those with the marks that the
// languages of western Europe put on them, and a few signs. What they lack is shown as an empty box.
//
// An I has its bars, an l its hook and a 1 its foot, because names are read here before something is approved.
#pragma once

#include "Drawing/FontSet.h"

namespace Neuron::ScreenCore
{

/// A regular and a bold face. The same two serve where letters of one width are asked for.
[[nodiscard]] Drawing::FontSet MakeStandInFonts() noexcept;

} // namespace Neuron::ScreenCore
