// Platform/FrameCopy.cpp
#include "pch.h"

#include "Platform/FrameCopy.h"

#include <algorithm>
#include <cstddef>

namespace Neuron::Platform
{

bool IsFrame(const Frame& _frame, const PixelRectangle& _part) noexcept
{
  if (_frame.widthPixels == 0 || _frame.heightPixels == 0 || _frame.widthPixels > WINDOW_SIDE_PIXELS_MAX ||
      _frame.heightPixels > WINDOW_SIDE_PIXELS_MAX || _frame.heightPixels > WINDOW_PIXELS_MAX / _frame.widthPixels)
    return false;
  // Divided and not multiplied, because the caller's row can be any number.
  const std::uint64_t rowBytes = std::uint64_t{_frame.widthPixels} * PIXEL_BYTES;
  if (_frame.rowBytes < rowBytes || _frame.pixels.size() < rowBytes)
    return false;
  if (_frame.heightPixels > 1 && _frame.rowBytes > (_frame.pixels.size() - rowBytes) / (_frame.heightPixels - 1))
    return false;
  return _part.left <= _frame.widthPixels && _part.widthPixels <= _frame.widthPixels - _part.left && _part.top <= _frame.heightPixels &&
         _part.heightPixels <= _frame.heightPixels - _part.top;
}

FramePart CopyPart(const Frame& _frame, const PixelRectangle& _part)
{
  FramePart copy{.widthPixels = _frame.widthPixels, .heightPixels = _frame.heightPixels, .part = _part, .pixels = {}};
  const std::size_t rowBytes = std::size_t{_part.widthPixels} * PIXEL_BYTES;
  copy.pixels.reserve(rowBytes * _part.heightPixels);
  for (std::uint32_t row = 0; row < _part.heightPixels; ++row)
  {
    const auto offset =
      static_cast<std::size_t>(((std::uint64_t{_part.top} + row) * _frame.rowBytes) + (std::uint64_t{_part.left} * PIXEL_BYTES));
    const auto bytes = _frame.pixels.subspan(offset, rowBytes);
    copy.pixels.insert(copy.pixels.end(), bytes.begin(), bytes.end());
  }
  return copy;
}

void PutPart(KeptFrame& _kept, const FramePart& _part)
{
  const std::size_t rowBytes = std::size_t{_part.widthPixels} * PIXEL_BYTES;
  if (_kept.widthPixels != _part.widthPixels || _kept.heightPixels != _part.heightPixels)
  {
    _kept.widthPixels = _part.widthPixels;
    _kept.heightPixels = _part.heightPixels;
    _kept.pixels.assign(rowBytes * _part.heightPixels, 0);
  }
  const std::size_t partRowBytes = std::size_t{_part.part.widthPixels} * PIXEL_BYTES;
  for (std::uint32_t row = 0; row < _part.part.heightPixels; ++row)
  {
    const std::size_t from = partRowBytes * row;
    const std::size_t to = (rowBytes * (std::size_t{_part.part.top} + row)) + (std::size_t{_part.part.left} * PIXEL_BYTES);
    std::copy_n(_part.pixels.data() + from, partRowBytes, _kept.pixels.data() + to);
  }
}

} // namespace Neuron::Platform
