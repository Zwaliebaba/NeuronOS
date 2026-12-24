// Tests/ScreenCoreTests/Pictures.h: lists to show, small enough to say what each pixel is.
#pragma once

#include "CppUnitTest.h"
#include "Drawing/Color.h"
#include "Drawing/DrawList.h"
#include "Drawing/Geometry.h"
#include "Drawing/Surface.h"
#include "Encoding/RuntimeScreenCalls.h"
#include "ScreenCore/ShownPicture.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::ScreenCoreTests
{

inline constexpr std::int32_t STEPS = Drawing::STEPS_PER_UNIT;
inline constexpr Drawing::Color WORKSPACE_COLOR{0xFF2040A0};
inline constexpr Drawing::Color APP_COLOR{0xFF20A040};
inline constexpr Drawing::Color QUESTION_COLOR{0xFFFFFFFF};
inline constexpr std::uint32_t WORKSPACE_ITEM = 1;
inline constexpr std::uint32_t FRAME_ITEM = 2;
inline constexpr std::uint32_t APP_ITEM = 1; // an app numbers its own items, and may pick any number
inline constexpr std::uint32_t QUESTION_ITEM = 1;
inline constexpr std::uint32_t APPROVE_ITEM = 2;
inline constexpr ScreenCore::WindowSize WINDOW{.widthPixels = 640, .heightPixels = 480, .dotsPerInch = 96};

/// What an optional holds. A test that finds nothing there fails.
template <class Optional> [[nodiscard]] auto& Held(Optional&& _optional)
{
  if (!_optional.has_value())
  {
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::Fail(L"there is nothing here");
  }
  return *_optional;
}

inline Drawing::Rectangle Units(std::int32_t _x, std::int32_t _y, std::int32_t _width, std::int32_t _height)
{
  return {.x = _x * STEPS, .y = _y * STEPS, .width = _width * STEPS, .height = _height * STEPS};
}

/// A list that is put together box by box.
class ListWriter
{
public:
  ListWriter& Box(std::uint32_t _id, const Drawing::Rectangle& _box, Drawing::Color _color)
  {
    Begin(_id, _box);
    m_commands.emplace_back(
      Drawing::FillRectangle{.box = {.x = 0, .y = 0, .width = _box.width, .height = _box.height}, .radiusSteps = 0, .color = _color});
    return *this;
  }
  ListWriter& Begin(std::uint32_t _id, const Drawing::Rectangle& _box)
  {
    m_commands.emplace_back(
      Drawing::BeginItem{.id = _id, .role = Drawing::Role::Group, .states = 0, .box = _box, .scroll = {}, .description = {}});
    return *this;
  }
  ListWriter& Text(std::string_view _text, std::int32_t _widthUnits, Drawing::Color _color = Drawing::Color{0xFF000000})
  {
    m_commands.emplace_back(
      Drawing::TextBlock{.origin = {},
                         .widthSteps = _widthUnits * STEPS,
                         .alignment = Drawing::TextAlignment::Start,
                         .wrap = Drawing::TextWrap::Words,
                         .overflow = Drawing::TextOverflow::Show,
                         .lineCountMax = 0,
                         .lineHeightSteps = 0,
                         .selection = {},
                         .runs = {{.style = {.weight = 400, .sizeSteps = 14 * STEPS, .color = _color}, .text = std::string(_text)}}});
    return *this;
  }
  ListWriter& End()
  {
    m_commands.emplace_back(Drawing::EndItem{});
    return *this;
  }
  std::vector<std::uint8_t> Bytes()
  {
    const auto list = Drawing::DrawList::Make(std::move(m_commands));
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(list.has_value(), L"the test's own list breaks a rule");
    return list->Write();
  }

private:
  std::vector<Drawing::Command> m_commands;
};

/// A workspace that is one color, with a frame at (100, 100) of 200 by 100.
inline std::vector<std::uint8_t> WorkspaceList()
{
  return ListWriter()
    .Box(WORKSPACE_ITEM, Units(0, 0, 640, 446), WORKSPACE_COLOR)
    .Begin(FRAME_ITEM, Units(100, 100, 200, 100))
    .End()
    .End()
    .Bytes();
}

/// An app that draws far beyond every side of its frame.
inline std::vector<std::uint8_t> GreedyAppList()
{
  return ListWriter().Box(APP_ITEM, Units(-2000, -2000, 5000, 5000), APP_COLOR).End().Bytes();
}

/// A question in the middle, with a button at (40, 60) of it.
inline std::vector<std::uint8_t> QuestionList(std::string_view _text = "Remove this device?", std::int32_t _heightUnits = 120)
{
  return ListWriter()
    .Box(QUESTION_ITEM, Units(160, 120, 320, _heightUnits), QUESTION_COLOR)
    .Text(_text, 320)
    .Box(APPROVE_ITEM, Units(40, 60, 100, 40), Drawing::Color{0xFF202020})
    .End()
    .End()
    .Bytes();
}

inline Encoding::ShowPicture Picture(std::uint64_t _number)
{
  return {.number = _number, .workspace = WorkspaceList(), .app = {}, .request = {}};
}
inline Encoding::ShowPicture PictureWithApp(std::uint64_t _number, std::vector<std::uint8_t> _list)
{
  Encoding::ShowPicture picture = Picture(_number);
  picture.app = Encoding::AppPicture{.list = std::move(_list), .frameItem = FRAME_ITEM, .name = {'N', 'o', 't', 'e', 's'}};
  return picture;
}
inline Encoding::ShowPicture PictureWithQuestion(std::uint64_t _number, std::uint64_t _question)
{
  Encoding::ShowPicture picture = PictureWithApp(_number, GreedyAppList());
  picture.request = Encoding::RequestPicture{.list = QuestionList(), .question = _question};
  return picture;
}

} // namespace Neuron::ScreenCoreTests
