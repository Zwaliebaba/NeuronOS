// Tests/ScreenCoreTests/StandInFontTests.cpp
#include "pch.h"
#include "Drawing/DrawList.h"
#include "Drawing/FontSet.h"
#include "ScreenCore/StandInFont.h"

#include <array>
#include <cstdint>
#include <map>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ScreenCoreTests
{

namespace
{

constexpr std::u32string_view LETTERS_OF_WESTERN_EUROPE =
  U"ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏÑÒÓÔÕÖØÙÚÛÜÝàáâãäåæçèéêëìíîïñòóôõöøùúûüýÿßŒœ“”‘’–—…€";
constexpr std::uint32_t WEIGHTS[] = {400, 700};

} // namespace

TEST_CLASS(StandInFontTests)
{
public:
  TEST_METHOD(EveryLetterThatNeuronCoreWritesIsThere)
  {
    const Drawing::FontSet fonts = ScreenCore::MakeStandInFonts();
    for (const std::uint32_t weight : WEIGHTS)
    {
      const std::uint16_t face = fonts.FaceFor({.weight = weight, .color = {}});
      const auto missing = fonts.GlyphFor(face, 0x10FFFF);
      const auto expectKnown = [&](std::uint32_t _codePoint)
      {
        const auto place = fonts.GlyphFor(face, _codePoint);
        Assert::IsFalse(place.face == missing.face && place.glyph == missing.glyph, L"a letter has no drawing");
        Assert::IsTrue(fonts.GlyphAt(place).advance > 0);
      };
      for (std::uint32_t codePoint = 0x20; codePoint < 0x7F; ++codePoint)
        expectKnown(codePoint);
      for (const char32_t letter : LETTERS_OF_WESTERN_EUROPE)
        expectKnown(static_cast<std::uint32_t>(letter));
    }
  }

  TEST_METHOD(NoTwoLettersOfAsciiLookTheSame)
  {
    // A name is read before something is approved.
    const Drawing::FontSet fonts = ScreenCore::MakeStandInFonts();
    for (const std::uint32_t weight : WEIGHTS)
    {
      const std::uint16_t face = fonts.FaceFor({.weight = weight, .color = {}});
      for (std::uint32_t first = 0x21; first < 0x7F; ++first)
      {
        const Drawing::Path& outline = fonts.GlyphAt(fonts.GlyphFor(face, first)).outline;
        for (std::uint32_t second = first + 1; second < 0x7F; ++second)
          Assert::IsFalse(outline == fonts.GlyphAt(fonts.GlyphFor(face, second)).outline, L"two letters are drawn alike");
      }
    }
  }
};

} // namespace Neuron::ScreenCoreTests
