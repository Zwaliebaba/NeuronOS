// Fuzz/FontFuzz/FontFuzz.cpp
//
// The fuzz target of the reader of a font's file (AGENTS.md §3; ADR-130). An input is a file. The seeds are
// Build/FontSamples.py's.
//
// A face that is read keeps to the bounds the reader states, and its letters are in order. When a font set takes it, a
// line of its letters is drawn, and stays inside the clip. Anything else stops the process, and libFuzzer keeps the
// input that did it.
#include "pch.h"
#include "Drawing/DrawList.h"
#include "Drawing/FontFile.h"
#include "Drawing/Painter.h"
#include "Drawing/Scene.h"
#include "Drawing/Surface.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Neuron::FontFuzz
{
namespace
{

constexpr std::int32_t SURFACE_WIDTH = 96;
constexpr std::int32_t SURFACE_HEIGHT = 32;
constexpr Drawing::PixelRectangle CLIP{.left = 4, .top = 4, .right = 92, .bottom = 28};
constexpr Drawing::Color GROUND{.value = 0xFF808080};
constexpr std::size_t DRAWN_LETTER_COUNT_MAX = 12;

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

void AppendUtf8(std::string& _text, std::uint32_t _codePoint) noexcept
{
  const auto add = [&_text](std::uint32_t _byte) noexcept { _text.push_back(static_cast<char>(static_cast<std::uint8_t>(_byte))); };
  if (_codePoint < 0x80)
  {
    add(_codePoint);
    return;
  }
  if (_codePoint < 0x800)
  {
    add(0xC0u | (_codePoint >> 6u));
  }
  else if (_codePoint < 0x10000)
  {
    add(0xE0u | (_codePoint >> 12u));
    add(0x80u | ((_codePoint >> 6u) & 0x3Fu));
  }
  else
  {
    add(0xF0u | (_codePoint >> 18u));
    add(0x80u | ((_codePoint >> 12u) & 0x3Fu));
    add(0x80u | ((_codePoint >> 6u) & 0x3Fu));
  }
  add(0x80u | (_codePoint & 0x3Fu));
}

void CheckFace(const Drawing::Face& _face) noexcept
{
  Require(!_face.glyphs.empty() && _face.glyphs.size() <= Drawing::GLYPH_COUNT_MAX);
  std::size_t segmentCount = 0;
  for (std::size_t index = 0; index < _face.glyphs.size(); ++index)
  {
    const Drawing::Glyph& glyph = _face.glyphs[index];
    Require(index < 2 || _face.glyphs[index - 1].codePoint < glyph.codePoint);
    std::size_t ofGlyph = 0;
    for (const Drawing::Contour& contour : glyph.outline)
    {
      Require(contour.isClosed);
      ofGlyph += contour.segments.size() + 1;
    }
    Require(ofGlyph <= Drawing::GLYPH_SEGMENT_COUNT_MAX);
    segmentCount += ofGlyph;
  }
  Require(segmentCount <= Drawing::FACE_SEGMENT_COUNT_MAX);
}

void Draw(const Drawing::FontSet& _fonts, std::string _text) noexcept
{
  Drawing::TextRun run;
  run.style.sizeSteps = 14 * Drawing::STEPS_PER_UNIT;
  run.style.color = {.value = 0xFF000000};
  run.text = std::move(_text);
  const Drawing::Rectangle box{
    .x = 0, .y = 0, .width = SURFACE_WIDTH * Drawing::STEPS_PER_UNIT, .height = SURFACE_HEIGHT * Drawing::STEPS_PER_UNIT};
  Drawing::TextBlock text;
  text.runs.push_back(std::move(run));
  std::vector<Drawing::Command> commands;
  commands.emplace_back(Drawing::BeginItem{.id = 1, .role = Drawing::Role::Text, .states = 0, .box = box, .scroll = {}, .description = {}});
  commands.emplace_back(std::move(text));
  commands.emplace_back(Drawing::EndItem{});
  auto list = Drawing::DrawList::Make(std::move(commands));
  if (!list)
  {
    return; // a code point that no text may have
  }
  const auto scene = Drawing::Scene::Make(*std::move(list), _fonts, {.dotsPerInch = 96, .origin = {}, .clip = CLIP});
  if (!scene)
  {
    return;
  }
  auto surface = Drawing::Surface::Make(SURFACE_WIDTH, SURFACE_HEIGHT, GROUND);
  Require(surface.has_value());
  if (!surface)
  {
    return;
  }
  Drawing::Paint(*scene, surface->Bounds(), *surface);
  const std::span<const std::uint32_t> pixels = surface->Pixels();
  for (std::int32_t y = 0; y < SURFACE_HEIGHT; ++y)
  {
    for (std::int32_t x = 0; x < SURFACE_WIDTH; ++x)
    {
      const std::uint32_t pixel = pixels[static_cast<std::size_t>(y) * SURFACE_WIDTH + static_cast<std::size_t>(x)];
      Require(CLIP.Contains({.x = x, .y = y}) || pixel == GROUND.value);
    }
  }
}

} // namespace
} // namespace Neuron::FontFuzz

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Drawing = Neuron::Drawing;
  namespace FontFuzz = Neuron::FontFuzz;
  auto face = Drawing::ReadFontFile(std::span(_data, _size), {});
  if (!face)
  {
    FontFuzz::Require(face.error() != Drawing::FontFault::None);
    return 0;
  }
  FontFuzz::CheckFace(*face);
  std::string letters;
  for (std::size_t index = 0; index < std::min(face->glyphs.size(), FontFuzz::DRAWN_LETTER_COUNT_MAX); ++index)
  {
    FontFuzz::AppendUtf8(letters, index == 0 ? 0xFFFDu : face->glyphs[index].codePoint);
  }
  std::vector<Drawing::Face> faces;
  faces.push_back(*std::move(face));
  if (const auto fonts = Drawing::FontSet::Make(std::move(faces)); fonts)
  {
    FontFuzz::Draw(*fonts, std::move(letters));
  }
  return 0;
}
