// ScreenCore/ShownPicture.cpp
#include "pch.h"
#include "ScreenCore/ShownPicture.h"

#include "Drawing/Color.h"
#include "Drawing/DrawList.h"
#include "Drawing/Painter.h"
#include "Drawing/PixelScale.h"
#include "Drawing/Utf8.h"

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::ScreenCore
{
namespace
{

using Drawing::Color;
using Drawing::PixelRectangle;
using Drawing::STEPS_PER_UNIT;

constexpr Color GROUND{0xFFF4F5F7};
constexpr Color BAND{0xFF1B2433};
constexpr Color BAND_TEXT{0xFFF4F5F7};
constexpr Color BAND_QUIET{0xFFA9B4C6};
/// Used for a question and for nothing else on the screen.
constexpr Color QUESTION{0xFFFFB000};
constexpr Color QUESTION_TEXT{0xFF1A1300};
constexpr Color SHADE{0xA6101624};

constexpr std::uint32_t BAND_TEXT_STEPS = 14 * STEPS_PER_UNIT;
constexpr std::int32_t BAND_MARGIN_STEPS = 14 * STEPS_PER_UNIT;

[[nodiscard]] PixelRectangle WholeOf(const WindowSize& _window) noexcept
{
  return {.left = 0, .top = 0, .right = _window.widthPixels, .bottom = _window.heightPixels};
}

[[nodiscard]] std::int32_t PixelsOf(const WindowSize& _window, std::int32_t _units) noexcept
{
  return Drawing::PixelScale(_window.dotsPerInch, {}).XToPixel(std::int64_t{_units} * STEPS_PER_UNIT);
}

[[nodiscard]] PixelRectangle BelowTheBand(const WindowSize& _window) noexcept
{
  PixelRectangle room = WholeOf(_window);
  room.top = std::min(PixelsOf(_window, BAND_UNITS), room.bottom);
  return room;
}

/// Where a question may be drawn: below the band and inside the edge.
[[nodiscard]] PixelRectangle InsideTheEdge(const WindowSize& _window) noexcept
{
  const std::int32_t edge = PixelsOf(_window, EDGE_UNITS);
  PixelRectangle room = BelowTheBand(_window);
  room.left += edge;
  room.right -= edge;
  room.bottom -= edge;
  return room.IsEmpty() ? PixelRectangle{} : room;
}

/// The window's own size in steps, rounded up, so that what is drawn over all of it leaves no line of pixels out.
[[nodiscard]] std::int32_t StepsFor(std::int32_t _pixels, std::uint32_t _dotsPerInch) noexcept
{
  return static_cast<std::int32_t>((std::int64_t{_pixels} * STEPS_PER_UNIT * 96 + _dotsPerInch - 1) / _dotsPerInch);
}

[[nodiscard]] Drawing::TextRun Run(std::string_view _text, Color _color, std::uint32_t _weight = 400) noexcept
{
  return {.style = {.weight = _weight, .sizeSteps = BAND_TEXT_STEPS, .color = _color}, .text = std::string(_text)};
}

/// The band's words. An app's name is the publisher's to choose, so it stands between quotes after what it is.
struct BandWords
{
  std::vector<Drawing::TextRun> runs;
  bool isQuestion = false;
};

[[nodiscard]] std::optional<Drawing::Scene> DrawOwn(BandWords&& _words, const Drawing::FontSet& _fonts, const WindowSize& _window) noexcept
{
  const std::int32_t width = StepsFor(_window.widthPixels, _window.dotsPerInch);
  const std::int32_t height = StepsFor(_window.heightPixels, _window.dotsPerInch);
  constexpr std::int32_t BAND_STEPS = BAND_UNITS * STEPS_PER_UNIT;
  constexpr std::int32_t EDGE_STEPS = EDGE_UNITS * STEPS_PER_UNIT;
  std::string spoken;
  for (const Drawing::TextRun& run : _words.runs)
  {
    spoken += run.text;
  }
  std::vector<Drawing::Command> commands;
  commands.emplace_back(
    Drawing::BeginItem{.id = 1,
                       .role = _words.isQuestion ? Drawing::Role::Alert : Drawing::Role::Status,
                       .states = 0,
                       .box = {.x = 0, .y = 0, .width = width, .height = height},
                       .scroll = {},
                       .description = {.name = std::move(spoken), .value = {}, .help = {}, .language = "en", .range = {}}});
  const Color ground = _words.isQuestion ? QUESTION : BAND;
  commands.emplace_back(Drawing::FillRectangle{.box = {.x = 0, .y = 0, .width = width, .height = BAND_STEPS}, .color = ground});
  if (_words.isQuestion)
  {
    commands.emplace_back(Drawing::FillRectangle{.box = {.x = 0, .y = 0, .width = EDGE_STEPS, .height = height}, .color = ground});
    commands.emplace_back(
      Drawing::FillRectangle{.box = {.x = width - EDGE_STEPS, .y = 0, .width = EDGE_STEPS, .height = height}, .color = ground});
    commands.emplace_back(
      Drawing::FillRectangle{.box = {.x = 0, .y = height - EDGE_STEPS, .width = width, .height = EDGE_STEPS}, .color = ground});
  }
  commands.emplace_back(Drawing::TextBlock{.origin = {.x = BAND_MARGIN_STEPS, .y = 8 * STEPS_PER_UNIT},
                                           .widthSteps = std::max(STEPS_PER_UNIT, width - 2 * BAND_MARGIN_STEPS),
                                           .alignment = Drawing::TextAlignment::Start,
                                           .wrap = Drawing::TextWrap::None,
                                           .overflow = Drawing::TextOverflow::Ellipsis,
                                           .lineCountMax = 1,
                                           .lineHeightSteps = 0,
                                           .selection = {},
                                           .runs = std::move(_words.runs)});
  commands.emplace_back(Drawing::EndItem{});
  auto list = Drawing::DrawList::Make(std::move(commands));
  if (!list)
  {
    return std::nullopt;
  }
  auto scene = Drawing::Scene::Make(*std::move(list), _fonts,
                                    {.dotsPerInch = _window.dotsPerInch, .origin = {.x = 0, .y = 0}, .clip = WholeOf(_window)});
  return scene ? std::optional(*std::move(scene)) : std::nullopt;
}

[[nodiscard]] std::optional<Drawing::Scene> Place(std::span<const std::uint8_t> _list, const Drawing::FontSet& _fonts,
                                                  const Drawing::Placement& _placement) noexcept
{
  auto list = Drawing::DrawList::Read(_list);
  if (!list)
  {
    return std::nullopt;
  }
  auto scene = Drawing::Scene::Make(*std::move(list), _fonts, _placement);
  return scene ? std::optional(*std::move(scene)) : std::nullopt;
}

/// An app's name as the band says it: what is no text, or would end the line, is not said.
[[nodiscard]] std::string NameInWords(std::span<const std::uint8_t> _name) noexcept
{
  std::string name(_name.begin(), _name.end());
  if (!Drawing::IsUtf8(name))
  {
    return "?";
  }
  std::ranges::replace_if(name, [](char _byte) { return static_cast<unsigned char>(_byte) < 0x20 || _byte == 0x7F; }, ' ');
  return name;
}

/// Whether all of a question can be seen: no item reaches out of the room it has or of the item around it, and no text is
/// cut, or reaches out of the item it is in, where it could run over the next.
[[nodiscard]] bool IsAllSeen(const Drawing::Scene& _scene) noexcept
{
  const Drawing::Placement& place = _scene.Place();
  const Drawing::PixelScale scale(place.dotsPerInch, place.origin);
  const auto isInside = [](const PixelRectangle& _part, const PixelRectangle& _room)
  { return !_part.IsEmpty() && Drawing::Intersect(_part, _room) == _part; };
  const bool areItemsSeen =
    std::ranges::all_of(_scene.Items(), [&](const Drawing::SceneItem& _item) { return isInside(_item.box, _item.visible); });
  return areItemsSeen && std::ranges::all_of(_scene.Elements(),
                                             [&](const Drawing::SceneElement& _element)
                                             {
                                               const auto* text = std::get_if<Drawing::TextBlock>(&_scene.Commands()[_element.command]);
                                               if (text == nullptr)
                                               {
                                                 return true;
                                               }
                                               const Drawing::TextLayout& layout = _scene.LayoutOf(_element);
                                               const std::int64_t top = _element.originYSteps + text->origin.y;
                                               const std::int64_t left = _element.originXSteps + text->origin.x;
                                               const PixelRectangle box = scale.BoxToPixels(
                                                 left, top, std::max<std::int64_t>(text->widthSteps, STEPS_PER_UNIT), layout.HeightSteps());
                                               return !layout.IsCut() && layout.WidthSteps() <= text->widthSteps &&
                                                      isInside(box, _element.clip) && isInside(box, _scene.Items()[_element.item].box);
                                             });
}

[[nodiscard]] Encoding::ScreenPlace PlaceIn(const Drawing::Scene& _scene, Encoding::ScreenLayer _layer, Drawing::PixelPoint _point) noexcept
{
  const auto hit = _scene.ItemAt(_point);
  if (!hit)
  {
    return {};
  }
  Encoding::ScreenPlace place{.layer = _layer, .item = hit->itemId, .textOffset = {}};
  if (hit->place && hit->place->text == 0)
  {
    place.textOffset = hit->place->offsetBytes;
  }
  return place;
}

} // namespace

std::uint32_t DrawableDotsPerInch(std::uint32_t _reported) noexcept
{
  return std::clamp(_reported, Drawing::DOTS_PER_INCH_MIN, Drawing::DOTS_PER_INCH_MAX);
}

Encoding::SurfaceChanged RoomIn(const WindowSize& _window) noexcept
{
  const PixelRectangle room = BelowTheBand(_window);
  const auto steps = [&_window](std::int32_t _pixels)
  { return static_cast<std::uint32_t>(std::int64_t{_pixels} * STEPS_PER_UNIT * 96 / _window.dotsPerInch); };
  return {.widthSteps = steps(room.right - room.left), .heightSteps = steps(room.bottom - room.top)};
}

std::optional<ShownPicture> ShownPicture::MakeWaiting(const Drawing::FontSet& _fonts, const WindowSize& _window) noexcept
{
  ShownPicture shown;
  shown.m_window = _window;
  shown.m_own = DrawOwn({.runs = {Run("Neuron OS", BAND_TEXT, 700), Run("  is starting", BAND_QUIET)}}, _fonts, _window);
  return shown.m_own ? std::optional(std::move(shown)) : std::nullopt;
}

std::optional<ShownPicture> ShownPicture::Make(const Encoding::ShowPicture& _picture, const Drawing::FontSet& _fonts,
                                               const WindowSize& _window) noexcept
{
  ShownPicture shown;
  shown.m_window = _window;
  shown.m_number = _picture.number;
  const PixelRectangle room = BelowTheBand(_window);
  const Drawing::PixelPoint origin{.x = room.left, .y = PixelsOf(_window, BAND_UNITS)};
  const auto place = [&](std::span<const std::uint8_t> _list, Drawing::PixelPoint _origin, const PixelRectangle& _clip)
  { return Place(_list, _fonts, {.dotsPerInch = _window.dotsPerInch, .origin = _origin, .clip = _clip}); };

  shown.m_workspace = place(_picture.workspace, origin, room);
  if (!shown.m_workspace)
  {
    return std::nullopt;
  }
  BandWords words{.runs = {Run("Neuron OS", BAND_TEXT, 700), Run("  Your workspace", BAND_QUIET)}};
  if (_picture.app)
  {
    const auto items = shown.m_workspace->Items();
    const auto frame = std::ranges::find(items, _picture.app->frameItem,
                                         [&shown](const Drawing::SceneItem& _item) { return shown.m_workspace->ItemCommand(_item).id; });
    if (frame != items.end())
    {
      shown.m_appClip = Drawing::Intersect(frame->visible, room);
      shown.m_appFrame = _picture.app->frameItem;
      shown.m_app = place(_picture.app->list, {.x = frame->box.left, .y = frame->box.top}, shown.m_appClip);
    }
    shown.m_isAppLeftOut = !shown.m_app;
    words.runs = {Run("Neuron OS", BAND_TEXT, 700), Run("  Your workspace, with the app “", BAND_QUIET),
                  Run(NameInWords(_picture.app->name), BAND_TEXT), Run("” in its frame", BAND_QUIET)};
  }
  if (_picture.request)
  {
    shown.m_request = place(_picture.request->list, origin, InsideTheEdge(_window));
    if (!shown.m_request)
    {
      return std::nullopt;
    }
    shown.m_question = _picture.request->question;
    shown.m_isQuestionWhole = IsAllSeen(*shown.m_request);
    words = {.runs = {Run("NeuronCore asks you.", QUESTION_TEXT, 700),
                      Run(shown.m_isQuestionWhole ? "  This bar and the edge around the window are never an app’s."
                                                  : "  Make the window larger to read all of it. Until then it can’t be answered.",
                          QUESTION_TEXT)},
             .isQuestion = true};
  }
  shown.m_own = DrawOwn(std::move(words), _fonts, _window);
  return shown.m_own ? std::optional(std::move(shown)) : std::nullopt;
}

std::uint64_t ShownPicture::Number() const noexcept
{
  return m_number;
}

bool ShownPicture::IsAppLeftOut() const noexcept
{
  return m_isAppLeftOut;
}

std::optional<std::uint64_t> ShownPicture::Question() const noexcept
{
  return m_request ? std::optional(m_question) : std::nullopt;
}

bool ShownPicture::IsQuestionWhole() const noexcept
{
  return m_isQuestionWhole;
}

std::vector<DescribedItem> ShownPicture::Describe() const noexcept
{
  std::vector<DescribedItem> described;
  const auto add = [&described](const std::optional<Drawing::Scene>& _scene, Encoding::ScreenLayer _layer)
  {
    if (!_scene)
    {
      return;
    }
    const std::size_t first = described.size();
    for (const Drawing::SceneItem& item : _scene->Items())
    {
      const Drawing::BeginItem& command = _scene->ItemCommand(item);
      described.push_back({.layer = _layer,
                           .role = command.role,
                           .states = command.states,
                           .name = command.description.name,
                           .value = command.description.value,
                           .text = {},
                           .visible = item.visible});
    }
    for (const Drawing::SceneElement& element : _scene->Elements())
    {
      if (const auto* block = std::get_if<Drawing::TextBlock>(&_scene->Commands()[element.command]))
      {
        std::string& text = described[first + element.item].text;
        for (const Drawing::TextRun& run : block->runs)
        {
          text += run.text;
        }
        text += '\n';
      }
    }
  };
  add(m_workspace, Encoding::ScreenLayer::Workspace);
  add(m_app, Encoding::ScreenLayer::App);
  add(m_request, Encoding::ScreenLayer::Request);
  return described;
}

void ShownPicture::Paint(Drawing::Surface& _surface) const noexcept
{
  const PixelRectangle whole = WholeOf(m_window);
  _surface.Clear(whole, GROUND);
  if (m_workspace)
  {
    Drawing::Paint(*m_workspace, whole, _surface);
  }
  if (m_app)
  {
    Drawing::Paint(*m_app, m_appClip, _surface);
  }
  if (m_request)
  {
    const Drawing::Glaze shade(SHADE, Drawing::OPAQUE_ALPHA);
    for (std::int32_t y = 0; y < m_window.heightPixels; ++y)
    {
      for (std::uint32_t& pixel : _surface.Row(y))
      {
        pixel = shade.Over(pixel);
      }
    }
    Drawing::Paint(*m_request, whole, _surface);
  }
  if (m_own)
  {
    Drawing::Paint(*m_own, whole, _surface);
  }
}

Encoding::ScreenPlace ShownPicture::PlaceAt(Drawing::PixelPoint _point) const noexcept
{
  using Encoding::ScreenLayer;
  if (!BelowTheBand(m_window).Contains(_point))
  {
    return {};
  }
  if (m_request)
  {
    return InsideTheEdge(m_window).Contains(_point) ? PlaceIn(*m_request, ScreenLayer::Request, _point) : Encoding::ScreenPlace{};
  }
  if (m_app && m_appClip.Contains(_point))
  {
    const Encoding::ScreenPlace place = PlaceIn(*m_app, ScreenLayer::App, _point);
    // Where the app has nothing, it is the frame.
    return place.item != 0 ? place : Encoding::ScreenPlace{.layer = ScreenLayer::Workspace, .item = m_appFrame, .textOffset = {}};
  }
  return m_workspace ? PlaceIn(*m_workspace, ScreenLayer::Workspace, _point) : Encoding::ScreenPlace{};
}

} // namespace Neuron::ScreenCore
