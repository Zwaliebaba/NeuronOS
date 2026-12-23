// Tests/ScreenCoreTests/ShippedFontsTests.cpp
#include "pch.h"
#include "Drawing/DrawList.h"
#include "Drawing/FontSet.h"
#include "ScreenCore/ShippedFonts.h"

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

constexpr std::u32string_view LETTERS_OF_WESTERN_EUROPE = U"ÀÁÂÃÄÅÆÇÈÉÊËÌÍÎÏÑÒÓÔÕÖØÙÚÛÜÝàáâãäåæçèéêëìíîïñòóôõöøùúûüýÿßŒœ“”‘’–—…€";
/// The four faces that ship.
constexpr Drawing::TextStyle STYLES[] = {{.family = Drawing::FontFamily::Standard, .weight = 400, .color = {}},
                                         {.family = Drawing::FontFamily::Standard, .weight = 700, .color = {}},
                                         {.family = Drawing::FontFamily::Monospaced, .weight = 400, .color = {}},
                                         {.family = Drawing::FontFamily::Monospaced, .weight = 700, .color = {}}};

} // namespace

TEST_CLASS(ShippedFontsTests)
{
public:
  TEST_METHOD(EveryLetterThatNeuronCoreWritesIsThere)
  {
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    for (const Drawing::TextStyle& style : STYLES)
    {
      const std::uint16_t face = fonts.FaceFor(style);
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

  TEST_METHOD(EachStyleHasAFaceOfItsOwn)
  {
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    for (const Drawing::TextStyle& style : STYLES)
    {
      const Drawing::Face& face = fonts.FaceAt(fonts.FaceFor(style));
      Assert::IsTrue(face.family == style.family && face.weight == style.weight);
      Assert::AreEqual(1000, face.unitsPerEm);
    }
    Assert::AreEqual<std::size_t>(952, fonts.FaceAt(fonts.FaceFor(STYLES[0])).glyphs.size());
    Assert::AreEqual<std::size_t>(1050, fonts.FaceAt(fonts.FaceFor(STYLES[2])).glyphs.size());
  }

  TEST_METHOD(EveryLetterOfPlexMonoIsAsWide)
  {
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    for (std::uint32_t codePoint = 0x20; codePoint < 0x7F; ++codePoint)
    {
      Assert::AreEqual(600, fonts.GlyphAt(fonts.GlyphFor(fonts.FaceFor(STYLES[2]), codePoint)).advance);
      Assert::AreEqual(600, fonts.GlyphAt(fonts.GlyphFor(fonts.FaceFor(STYLES[3]), codePoint)).advance);
    }
  }

  TEST_METHOD(NoTwoLettersOfAsciiLookTheSame)
  {
    // A name is read before something is approved.
    const Drawing::FontSet fonts = ScreenCore::MakeShippedFonts();
    for (const Drawing::TextStyle& style : STYLES)
    {
      const std::uint16_t face = fonts.FaceFor(style);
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
