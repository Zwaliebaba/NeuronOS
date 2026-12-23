// ScreenCore/ShippedFonts.cpp
#include "pch.h"
#include "ScreenCore/ShippedFonts.h"
#include "Drawing/FontFile.h"

#include <cstdlib>
#include <utility>
#include <vector>

namespace Neuron::ScreenCore
{
namespace
{

using Drawing::FontFamily;

[[nodiscard]] Drawing::Face Read(const FontBytes& _font, FontFamily _family, std::uint32_t _weight) noexcept
{
  std::vector<std::uint8_t> file;
  file.reserve(_font.numbers.size() * 8);
  for (const std::uint64_t number : _font.numbers)
  {
    for (std::uint32_t shift = 0; shift < 64; shift += 8)
    {
      file.push_back(static_cast<std::uint8_t>(number >> shift));
    }
  }
  file.resize(_font.byteCount);
  auto face = Drawing::ReadFontFile(file, {.family = _family, .weight = _weight, .slant = Drawing::FontSlant::Upright});
  if (!face)
  {
    std::abort(); // the file is part of the program, and a test reads all four
  }
  return *std::move(face);
}

} // namespace

Drawing::FontSet MakeShippedFonts() noexcept
{
  std::vector<Drawing::Face> faces;
  faces.push_back(Read(IBMPlexSansRegular(), FontFamily::Standard, 400));
  faces.push_back(Read(IBMPlexSansBold(), FontFamily::Standard, 700));
  faces.push_back(Read(IBMPlexMonoRegular(), FontFamily::Monospaced, 400));
  faces.push_back(Read(IBMPlexMonoBold(), FontFamily::Monospaced, 700));
  auto fonts = Drawing::FontSet::Make(std::move(faces));
  if (!fonts)
  {
    std::abort();
  }
  return *std::move(fonts);
}

} // namespace Neuron::ScreenCore
