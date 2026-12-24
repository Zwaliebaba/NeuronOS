// Platform/FrameCopy.h
//
// Taking a frame over from the process that drew it (ADR-122): whether it is one, and the part that changed, copied. It
// is the same on every platform.
#pragma once

#include "Platform/Port.h"

#include <cstdint>
#include <vector>

namespace Neuron::Platform
{

/// Whether a frame is within the bounds, its bytes hold every pixel of it, and the part lies in it.
[[nodiscard]] bool IsFrame(const Frame& _frame, const PixelRectangle& _part) noexcept;

/// The last frame of a window, as its port keeps it: rows one after another with nothing between them.
/// R8: a public aggregate, so plain fields.
struct KeptFrame
{
  std::vector<std::uint8_t> pixels;
  std::uint32_t widthPixels = 0;
  std::uint32_t heightPixels = 0;
};

/// The part of a frame that is on its way to a KeptFrame.
/// R8: a public aggregate, so plain fields.
struct FramePart
{
  std::uint32_t widthPixels = 0; // of the whole frame
  std::uint32_t heightPixels = 0;
  PixelRectangle part;
  std::vector<std::uint8_t> pixels; // of the part alone
};

/// Copies the part out of the caller's memory.
[[nodiscard]] FramePart CopyPart(const Frame& _frame, const PixelRectangle& _part);

/// Puts a part where it belongs. If the frame has another size than the one kept, the part is all of it.
void PutPart(KeptFrame& _kept, const FramePart& _part);

} // namespace Neuron::Platform
