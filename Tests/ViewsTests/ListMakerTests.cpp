// Tests/ViewsTests/ListMakerTests.cpp
//
// What the views guess about letters they have not seen, held to the letters there are (Views/ListMaker.h).
#include "pch.h"
#include "Drawing/DrawList.h"
#include "Drawing/FontSet.h"
#include "Drawing/Geometry.h"
#include "Drawing/TextLayout.h"
#include "ScreenCore/ShippedFonts.h"
#include "Views/ListMaker.h"

#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ViewsTests
{
namespace
{

constexpr std::string_view TEXTS[] = {
  "WWWWWWWWWW MMMMM @@@@ %%%% mmmmm wwww",
  "Let “Edge” run “Flight search” until 2026-12-31 00:00 UTC, and nothing beside it.",
  "iiiii lllll ''''' ..... |||||",
  "a4f1 09bc 77de 1234 ffff 0000 aaaa bbbb",
  "Ærøskøbing, Mañana, Übergröße, Œuvre, Łódź, 東京, привет",
  "one-word-that-is-far-longer-than-any-line-can-ever-be-in-a-window-of-an-ordinary-size-and-goes-on",
  "Two\nlines and\n\na gap",
};

} // namespace

TEST_CLASS(ListMakerTests)
{
public:
  TEST_METHOD(NoLetterIsWiderThanGuessed)
  {
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    for (const std::uint32_t weight : {400u, 700u})
    {
      for (std::uint32_t letter = 0x20; letter < 0x7F; ++letter)
        ExpectWideEnough(fonts, std::string(20, static_cast<char>(letter)), weight);
      for (const std::string_view text : TEXTS)
        if (!text.contains('\n'))
          ExpectWideEnough(fonts, std::string(text), weight);
    }
  }

  TEST_METHOD(NoLetterOfTheFontIsWiderThanGuessed)
  {
    // Someone else's name can have any of them, and a question that is wider than its window can't be answered.
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    for (const std::uint32_t weight : {400u, 700u})
    {
      const Drawing::Face& face = fonts.FaceAt(fonts.FaceFor({.weight = weight, .color = {}}));
      for (const Drawing::Glyph& glyph : face.glyphs)
      {
        if (glyph.codePoint >= 0x20)
          Assert::IsTrue(glyph.advance <= Views::WidthAtMost(Utf8Of(glyph.codePoint), face.unitsPerEm, weight),
                         std::format(L"wider than guessed: {:x}", glyph.codePoint).c_str());
      }
    }
  }

  TEST_METHOD(NoTextIsHigherThanGuessed)
  {
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    for (const std::uint32_t weight : {400u, 700u})
      for (const std::string_view text : TEXTS)
        for (std::int32_t width = 40; width < 700; width += 13)
        {
          Views::ItemNumbers numbers;
          Views::ListMaker maker(numbers);
          maker.Begin({.control = Views::Control::Card}, Views::Units(0, 0, 1000, 5000), {});
          const std::int32_t height = maker.Paragraph(text, 0, 0, width, {.sizeUnits = 14, .weight = weight});
          maker.End();
          const auto bytes = maker.Take();
          Assert::IsTrue(bytes.has_value());
          const auto list = Drawing::DrawList::Read(*bytes);
          Assert::IsTrue(list.has_value());
          for (const Drawing::Command& command : list->Commands())
            if (const auto* block = std::get_if<Drawing::TextBlock>(&command))
            {
              const Drawing::TextLayout layout(*block, fonts);
              Assert::IsFalse(layout.IsCut());
              if (layout.HeightSteps() > std::int64_t{height} * Drawing::STEPS_PER_UNIT)
                Assert::Fail(std::format(L"{} lines run over {} units at a width of {}: {}", layout.Lines().size(), height, width,
                                         std::wstring(text.begin(), text.end()))
                               .c_str());
            }
        }
  }

  TEST_METHOD(AThingKeepsItsNumberAndNoTwoShareOne)
  {
    Views::ItemNumbers numbers;
    const Views::Target first{.control = Views::Control::Remove, .first = {1}};
    const Views::Target second{.control = Views::Control::Suspend, .first = {1}};
    const std::uint32_t number = numbers.NumberOf(first);
    Assert::AreNotEqual(number, numbers.NumberOf(second));
    Assert::AreEqual(number, numbers.NumberOf(first));
    Assert::IsTrue(numbers.TargetOf(number) == first);
    Assert::IsFalse(numbers.TargetOf(0).has_value());
    // Even once it starts over, an old number is on nothing and not on something else.
    for (std::uint32_t other = 0; other <= Views::ItemNumbers::KEPT_MAX; ++other)
      static_cast<void>(numbers.NumberOf({.control = Views::Control::Card, .number = other}));
    Assert::IsTrue(!numbers.TargetOf(number) || numbers.TargetOf(number) == first);
  }

private:
  [[nodiscard]] static std::string Utf8Of(std::uint32_t _codePoint)
  {
    // The font has none beyond 16 bits.
    const auto byte = [](std::uint32_t _value) { return static_cast<char>(static_cast<std::uint8_t>(_value)); };
    if (_codePoint < 0x80)
      return {byte(_codePoint)};
    if (_codePoint < 0x800)
      return {byte(0xC0u | (_codePoint >> 6u)), byte(0x80u | (_codePoint & 0x3Fu))};
    return {byte(0xE0u | (_codePoint >> 12u)), byte(0x80u | ((_codePoint >> 6u) & 0x3Fu)), byte(0x80u | (_codePoint & 0x3Fu))};
  }

  static void ExpectWideEnough(const Drawing::FontSet& _fonts, const std::string& _text, std::uint32_t _weight)
  {
    const Drawing::TextBlock block{
      .origin = {},
      .widthSteps = 100000 * Drawing::STEPS_PER_UNIT / 64,
      .alignment = Drawing::TextAlignment::Start,
      .wrap = Drawing::TextWrap::None,
      .overflow = Drawing::TextOverflow::Show,
      .lineCountMax = 0,
      .lineHeightSteps = 0,
      .selection = {},
      .runs = {{.style = {.weight = _weight, .sizeSteps = 100 * Drawing::STEPS_PER_UNIT, .color = {}}, .text = _text}}};
    const Drawing::TextLayout layout(block, _fonts);
    const std::int64_t guessed = std::int64_t{Views::WidthAtMost(_text, 100, _weight)} * Drawing::STEPS_PER_UNIT;
    if (layout.WidthSteps() > guessed)
      Assert::Fail((L"wider than guessed: " + std::wstring(_text.begin(), _text.end())).c_str());
  }
};

} // namespace Neuron::ViewsTests
