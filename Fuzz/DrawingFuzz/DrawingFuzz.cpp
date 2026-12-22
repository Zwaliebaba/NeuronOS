// Fuzz/DrawingFuzz/DrawingFuzz.cpp
//
// The fuzz target of the list an app's view hands over to be drawn (AGENTS.md §3; ADR-120, ADR-121). The first three
// bytes of an input are where the list goes: dots per inch, and its origin. The rest is the list. The seeds are
// Build/DrawingSamples.py's.
//
// What the reader accepts is written back as the bytes it was read from. What is drawn stays inside the clip, and is
// the same in one go and in parts. A point is traced to an item that is there, and a caret stands between two code
// points. Anything else stops the process, and libFuzzer keeps the input that did it.
#include "pch.h"
#include "Drawing/DrawList.h"
#include "Drawing/Outline.h"
#include "Drawing/Painter.h"
#include "Drawing/Scene.h"
#include "Drawing/Surface.h"
#include "Drawing/TextLayout.h"
#include "Drawing/Utf8.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace Neuron::DrawingFuzz
{
namespace
{

constexpr std::size_t PLACE_BYTES = 3;
constexpr std::int32_t SURFACE_WIDTH = 72;
constexpr std::int32_t SURFACE_HEIGHT = 56;
constexpr Drawing::PixelRectangle CLIP{.left = 5, .top = 3, .right = 69, .bottom = 51};
constexpr Drawing::Color GROUND{.value = 0xFF808080};

/// Stops the process when a promise does not hold: libFuzzer reports it and keeps the input.
void Require(bool _holds) noexcept
{
  if (!_holds)
  {
    std::abort();
  }
}

/// Two faces with a square for every letter they have. How a letter looks finds no defect here.
[[nodiscard]] std::optional<Drawing::FontSet> MakeFonts() noexcept
{
  const auto line = [](std::int32_t _x, std::int32_t _y) noexcept
  { return Drawing::Segment{.kind = Drawing::SegmentKind::Line, .first = {}, .second = {}, .end = {.x = _x, .y = _y}}; };
  const Drawing::Path square{{.start = {.x = 0, .y = 0}, .isClosed = true, .segments = {line(0, 9), line(9, 9), line(9, 0)}}};
  Drawing::Face face{
    .unitsPerEm = 16, .ascent = 12, .descent = 4, .lineGap = 1, .underlineTop = 1, .strikeTop = 5, .lineThickness = 1, .glyphs = {}};
  face.glyphs.push_back({.codePoint = 0, .advance = 10, .outline = square});
  face.glyphs.push_back({.codePoint = ' ', .advance = 5, .outline = {}});
  face.glyphs.push_back({.codePoint = 'e', .advance = 11, .outline = square});
  face.glyphs.push_back({.codePoint = 0x0301, .advance = 0, .outline = square});
  face.glyphs.push_back({.codePoint = 0x2026, .advance = 16, .outline = square});
  Drawing::Face bold = face;
  bold.weight = 700;
  bold.ascent = 14;
  std::vector<Drawing::Face> faces;
  faces.push_back(std::move(face));
  faces.push_back(std::move(bold));
  return Drawing::FontSet::Make(std::move(faces));
}

[[nodiscard]] std::string WholeText(const Drawing::TextBlock& _text) noexcept
{
  std::string whole;
  for (const Drawing::TextRun& run : _text.runs)
  {
    whole += run.text;
  }
  return whole;
}

void CheckLayout(const Drawing::TextBlock& _text, const Drawing::TextLayout& _layout) noexcept
{
  Require(!_layout.Lines().empty());
  const std::string whole = WholeText(_text);
  std::uint32_t nextByte = 0;
  std::int64_t nextTop = 0;
  for (const Drawing::TextLine& line : _layout.Lines())
  {
    // Line after line, with nothing left out and nothing said twice until the text is cut.
    Require(line.firstByte == nextByte || _layout.IsCut());
    Require(line.endByte >= line.firstByte && line.topSteps == nextTop && line.heightSteps > 0);
    Require(Drawing::IsCodePointBoundary(whole, line.endByte));
    nextByte = line.endByte;
    nextTop += line.heightSteps;
    std::int64_t x = line.leftSteps;
    for (const Drawing::PlacedGlyph& glyph : _layout.GlyphsOf(line))
    {
      Require(glyph.xSteps == x);
      x += glyph.advanceSteps;
    }
  }
  Require(_layout.IsCut() || nextByte == whole.size() || _text.lineCountMax != 0);
  Require(_text.lineCountMax == 0 || _layout.Lines().size() <= _text.lineCountMax);
  Require(Drawing::IsCodePointBoundary(whole, _layout.OffsetAt(-1, -1)));
  Require(Drawing::IsCodePointBoundary(whole, _layout.OffsetAt(_layout.WidthSteps() / 2, _layout.HeightSteps() / 2)));
  Require(Drawing::IsCodePointBoundary(whole, _layout.OffsetAt(_layout.WidthSteps(), _layout.HeightSteps())));
}

void CheckPicture(const Drawing::Scene& _scene) noexcept
{
  auto whole = Drawing::Surface::Make(SURFACE_WIDTH, SURFACE_HEIGHT, GROUND);
  auto parts = whole;
  Require(whole.has_value() && parts.has_value());
  if (!whole || !parts)
  {
    return;
  }
  Drawing::Paint(_scene, whole->Bounds(), *whole);
  Drawing::Paint(_scene, {.left = 0, .top = 0, .right = 31, .bottom = SURFACE_HEIGHT}, *parts);
  Drawing::Paint(_scene, {.left = 31, .top = 0, .right = SURFACE_WIDTH, .bottom = 20}, *parts);
  Drawing::Paint(_scene, {.left = 31, .top = 20, .right = SURFACE_WIDTH, .bottom = SURFACE_HEIGHT}, *parts);
  Require(std::ranges::equal(whole->Pixels(), parts->Pixels()));
  for (std::int32_t y = 0; y < SURFACE_HEIGHT; ++y)
  {
    const std::span<const std::uint32_t> row = whole->Row(y);
    for (std::int32_t x = 0; x < SURFACE_WIDTH; ++x)
    {
      const std::uint32_t pixel = row[static_cast<std::size_t>(x)];
      Require(CLIP.Contains({.x = x, .y = y}) ? pixel >> 24u == 0xFFu : pixel == GROUND.value);
    }
  }
}

void CheckScene(Drawing::DrawList _list, const Drawing::Placement& _placement) noexcept
{
  static const std::optional<Drawing::FontSet> FONTS = MakeFonts();
  Require(FONTS.has_value());
  if (!FONTS)
  {
    return;
  }
  const auto scene = Drawing::Scene::Make(std::move(_list), *FONTS, _placement);
  if (!scene)
  {
    // The place is always a good one here.
    Require(scene.error() == Drawing::SceneFault::TooMuchWork);
    return;
  }
  for (const Drawing::SceneElement& element : scene->Elements())
  {
    if (const auto* text = std::get_if<Drawing::TextBlock>(&scene->Commands()[element.command]))
    {
      CheckLayout(*text, scene->LayoutOf(element));
    }
  }
  CheckPicture(*scene);
  for (std::int32_t step = -1; step < SURFACE_WIDTH; step += 7)
  {
    const Drawing::PixelPoint point{.x = step, .y = step * 2 / 3};
    if (const auto hit = scene->ItemAt(point))
    {
      Require(CLIP.Contains(point) && scene->Items()[hit->item].box.Contains(point));
      Require(scene->ItemCommand(scene->Items()[hit->item]).id == hit->itemId);
    }
  }
  for (const Drawing::OutlineEntry& entry : Drawing::MakeOutline(*scene))
  {
    Require(entry.id != 0 && entry.role != Drawing::Role::None && entry.role != Drawing::Role::Decoration);
    Require(Drawing::IsUtf8(entry.name));
  }
}

} // namespace
} // namespace Neuron::DrawingFuzz

// libFuzzer's entry, with the name and the signature it calls (R4). It returns 0, as libFuzzer asks.
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* _data, std::size_t _size)
{
  namespace Drawing = Neuron::Drawing;
  namespace DrawingFuzz = Neuron::DrawingFuzz;
  const std::span<const std::uint8_t> bytes(_data, _size);
  if (bytes.size() < DrawingFuzz::PLACE_BYTES)
  {
    return 0;
  }
  const auto list = Drawing::DrawList::Read(bytes.subspan(DrawingFuzz::PLACE_BYTES));
  if (!list)
  {
    DrawingFuzz::Require(list.error() != Drawing::ListFault::None);
    return 0;
  }
  DrawingFuzz::Require(std::ranges::equal(list->Write(), bytes.subspan(DrawingFuzz::PLACE_BYTES)));
  const Drawing::Placement placement{
    .dotsPerInch = Drawing::DOTS_PER_INCH_MIN + bytes[0], .origin = {.x = bytes[1] - 8, .y = bytes[2] - 8}, .clip = DrawingFuzz::CLIP};
  DrawingFuzz::CheckScene(*list, placement);
  return 0;
}
