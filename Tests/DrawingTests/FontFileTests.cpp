// Tests/DrawingTests/FontFileTests.cpp
//
// Reading the letters of a font out of its file. The two files are Build/FontSamples.py's, which has its own idea of the
// format, and what is damaged here is one of them.
#include "pch.h"
#include "Drawing/FontFile.h"
#include "Tests/DrawingTests/FontSamples.h"
#include "Tests/DrawingTests/Lists.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::DrawingTests
{
namespace
{

using Drawing::Face;
using Drawing::FontFault;
using Drawing::ReadFontFile;

/// The outline of a letter as a drawing would be told on the telephone.
[[nodiscard]] std::string WordsOf(const Drawing::Path& _outline)
{
  std::string words;
  for (const Drawing::Contour& contour : _outline)
  {
    words += std::format("M {} {} ", contour.start.x, contour.start.y);
    for (const Drawing::Segment& segment : contour.segments)
    {
      words += segment.kind == Drawing::SegmentKind::Line
                 ? std::format("L {} {} ", segment.end.x, segment.end.y)
                 : std::format("Q {} {} {} {} ", segment.first.x, segment.first.y, segment.end.x, segment.end.y);
    }
  }
  return words;
}

[[nodiscard]] FontFault FaultOf(const std::vector<std::uint8_t>& _file)
{
  const auto face = ReadFontFile(_file, {});
  return face ? FontFault::None : face.error();
}

void AreSame(FontFault _expected, FontFault _actual)
{
  Assert::AreEqual(std::to_underlying(_expected), std::to_underlying(_actual));
}

/// A font file that has something changed in it.
class Damaged
{
public:
  explicit Damaged(std::string_view _hex = SAMPLE_SMALL_FONT)
    : m_file(FromHex(_hex))
  {
  }

  [[nodiscard]] std::uint32_t Read(std::size_t _at, std::size_t _byteCount) const
  {
    std::uint32_t value = 0;
    for (std::size_t index = 0; index < _byteCount; ++index)
    {
      value = (value << 8u) | m_file.at(_at + index);
    }
    return value;
  }

  /// Where the directory says a table is.
  [[nodiscard]] std::size_t EntryOf(std::string_view _tag) const
  {
    const auto found = std::ranges::search(m_file, _tag, {}, {}, [](char _letter) { return static_cast<std::uint8_t>(_letter); });
    return static_cast<std::size_t>(found.begin() - m_file.begin());
  }

  /// Puts `_value` in two bytes at a place in a table, and says what then comes of the file.
  [[nodiscard]] FontFault With(std::string_view _tag, std::size_t _at, std::uint32_t _value) const
  {
    std::vector<std::uint8_t> file = m_file;
    const std::size_t at = Read(EntryOf(_tag) + 8, 4) + _at;
    file.at(at) = static_cast<std::uint8_t>(_value >> 8u);
    file.at(at + 1) = static_cast<std::uint8_t>(_value);
    return FaultOf(file);
  }

  /// The same, at a place in the file.
  [[nodiscard]] FontFault WithByte(std::size_t _at, std::uint8_t _value) const
  {
    std::vector<std::uint8_t> file = m_file;
    file.at(_at) = _value;
    return FaultOf(file);
  }

  /// Where in `glyf` a glyph begins, in a file with short places.
  [[nodiscard]] std::size_t OutlineOf(std::size_t _glyph) const
  {
    return std::size_t{Read(Read(EntryOf("loca") + 8, 4) + _glyph * 2, 2)} * 2;
  }

private:
  std::vector<std::uint8_t> m_file;
};

} // namespace

TEST_CLASS(FontFileTests)
{
public:
  TEST_METHOD(TheMeasuresAreThoseOfTheFile)
  {
    const Face face = Need(ReadFontFile(FromHex(SAMPLE_SMALL_FONT),
                                        {.family = Drawing::FontFamily::Monospaced, .weight = 700, .slant = Drawing::FontSlant::Upright}));
    Assert::IsTrue(face.family == Drawing::FontFamily::Monospaced);
    Assert::AreEqual(700u, face.weight);
    Assert::AreEqual(1000, face.unitsPerEm);
    Assert::AreEqual(800, face.ascent);
    Assert::AreEqual(200, face.descent);
    Assert::AreEqual(90, face.lineGap);
    Assert::AreEqual(75, face.underlineTop);
    Assert::AreEqual(260, face.strikeTop);
    Assert::AreEqual(60, face.lineThickness);
  }

  TEST_METHOD(EveryLetterIsReadAsItWasWritten)
  {
    const Face face = Need(ReadFontFile(FromHex(SAMPLE_SMALL_FONT), {}));
    const std::string bar = "M 100 0 L 100 700 L 180 700 L 180 0 ";
    // B is in the font's table and has nothing drawn for it, so the face does not have it.
    const std::vector<std::pair<std::uint32_t, std::int32_t>> letters = {{0, 500},   {' ', 250},  {'A', 280},
                                                                         {'C', 310}, {0xE9, 310}, {0xEA, 310}};
    Assert::AreEqual(letters.size(), face.glyphs.size());
    for (std::size_t index = 0; index < letters.size(); ++index)
    {
      Assert::AreEqual(letters[index].first, face.glyphs[index].codePoint);
      Assert::AreEqual(letters[index].second, face.glyphs[index].advance);
    }
    Assert::AreEqual(std::string("M 50 0 L 50 700 L 450 700 L 450 0 "), WordsOf(face.glyphs[0].outline));
    Assert::AreEqual(std::string(), WordsOf(face.glyphs[1].outline));
    Assert::AreEqual(bar, WordsOf(face.glyphs[2].outline));
    // It begins at a bend, so it is read from its first corner.
    Assert::AreEqual(std::string("M 0 0 Q 300 0 300 150 Q 300 300 150 300 Q 0 300 0 0 M 100 100 L 200 100 L 150 200 "),
                     WordsOf(face.glyphs[3].outline));
    // The bar with a dot, which has no corner at all, under it.
    Assert::AreEqual(bar + "M 140 -120 Q 90 -120 90 -70 Q 90 -19 140 -19 Q 191 -19 191 -70 Q 191 -120 140 -120 ",
                     WordsOf(face.glyphs[4].outline));
    Assert::IsTrue(Drawing::FontSet::Make({face}).has_value());
  }

  TEST_METHOD(TheTableWithAllOfUnicodeGoesFirst)
  {
    const Face face = Need(ReadFontFile(FromHex(SAMPLE_WIDE_FONT), {}));
    std::vector<std::uint32_t> codePoints;
    for (const Drawing::Glyph& glyph : face.glyphs)
    {
      codePoints.push_back(glyph.codePoint);
      Assert::AreEqual(600, glyph.advance);
    }
    Assert::IsTrue(codePoints == std::vector<std::uint32_t>{0, 0x20, 0x21, 0x43, 0x44, 0x1F600});
    const Face small = Need(ReadFontFile(FromHex(SAMPLE_SMALL_FONT), {}));
    Assert::AreEqual(WordsOf(small.glyphs.back().outline), WordsOf(face.glyphs.back().outline));
  }

  TEST_METHOD(AFileThatIsCutIsRefused)
  {
    for (const std::string_view hex : {SAMPLE_SMALL_FONT, SAMPLE_WIDE_FONT})
    {
      std::vector<std::uint8_t> file = FromHex(hex);
      while (!file.empty())
      {
        file.pop_back();
        // The last table's last bytes are not looked at, but the directory says that they are there.
        Assert::IsTrue(FaultOf(file) != FontFault::None);
      }
    }
  }

  TEST_METHOD(NoByteStopsTheReader)
  {
    for (const std::string_view hex : {SAMPLE_SMALL_FONT, SAMPLE_WIDE_FONT})
    {
      const Damaged damaged(hex);
      for (std::size_t at = 0; at < hex.size() / 2; ++at)
      {
        for (const std::uint8_t value : {std::uint8_t{0}, std::uint8_t{0x7F}, std::uint8_t{0x80}, std::uint8_t{0xFF}})
        {
          static_cast<void>(damaged.WithByte(at, value));
        }
      }
    }
  }

  TEST_METHOD(AFileThatIsNoFontIsRefused)
  {
    AreSame(FontFault::NotAFont, FaultOf({}));
    AreSame(FontFault::NotAFont, Damaged().WithByte(0, 'O')); // as a font with the other kind of outlines begins
    AreSame(FontFault::Missing, Damaged().WithByte(Damaged().EntryOf("post"), 'x'));
    AreSame(FontFault::TooLarge, FaultOf(std::vector<std::uint8_t>(Drawing::FONT_FILE_BYTES_MAX + 1)));
  }

  TEST_METHOD(ATableThatIsNotWhereItIsSaidToBeIsRefused)
  {
    AreSame(FontFault::Truncated, Damaged().WithByte(Damaged().EntryOf("glyf") + 8, 0x7F));
    AreSame(FontFault::Truncated, Damaged().WithByte(Damaged().EntryOf("glyf") + 12, 0xFF));
  }

  TEST_METHOD(MeasuresThatDoNotAgreeAreRefused)
  {
    const Damaged damaged;
    AreSame(FontFault::Malformed, damaged.With("head", 50, 2));
    AreSame(FontFault::Malformed, damaged.With("maxp", 4, 0));
    AreSame(FontFault::Malformed, damaged.With("hhea", 34, 0));
    AreSame(FontFault::Malformed, damaged.With("hhea", 34, 8)); // more advances than glyphs
    AreSame(FontFault::Truncated, damaged.With("maxp", 4, 100));
  }

  TEST_METHOD(CodePointsThatMakeNoSenseAreRefused)
  {
    const Damaged damaged;
    // The table begins at 12: the last code points of four stretches at 26, the first ones at 36, what to add at 44.
    AreSame(FontFault::Malformed, damaged.With("cmap", 18, 7));      // half a stretch
    AreSame(FontFault::Malformed, damaged.With("cmap", 36, 0x21));   // begins after its end
    AreSame(FontFault::Malformed, damaged.With("cmap", 38, 0x20));   // begins again in the stretch before it
    AreSame(FontFault::Malformed, damaged.With("cmap", 44, 1000));   // a glyph that is not there
    AreSame(FontFault::Truncated, damaged.With("cmap", 54, 0x7FFE)); // a list of glyphs outside the table
    AreSame(FontFault::Missing, damaged.With("cmap", 4, 1));         // a table for another system alone
    AreSame(FontFault::Missing, damaged.With("cmap", 12, 6));        // written in a way that is not read
  }

  TEST_METHOD(AnOutlineThatMakesNoSenseIsRefused)
  {
    const Damaged damaged;
    const std::size_t drop = damaged.OutlineOf(4);
    AreSame(FontFault::Malformed, damaged.With("glyf", drop + 10, 6)); // its first contour ends where its second does
    AreSame(FontFault::Truncated, damaged.With("glyf", drop + 12, 500));
    AreSame(FontFault::TooLarge, damaged.With("glyf", drop + 12, 1024));
    AreSame(FontFault::Truncated, damaged.With("glyf", drop + 14, 0x7FFF)); // hints that go on after the end
  }

  TEST_METHOD(APartThatCanNotBeLaidDownIsRefused)
  {
    const Damaged damaged;
    const std::size_t composed = damaged.OutlineOf(5);
    AreSame(FontFault::Unsupported, damaged.With("glyf", composed + 10, 0x2A)); // scaled
    AreSame(FontFault::Unsupported, damaged.With("glyf", composed + 10, 0x20)); // laid with one point on another
    AreSame(FontFault::Unsupported, damaged.With("glyf", composed + 12, 5));    // made of itself
    AreSame(FontFault::Malformed, damaged.With("glyf", composed + 12, 7));      // a glyph that is not there
    AreSame(FontFault::Truncated, damaged.With("glyf", composed + 16, 0x22));   // there is a part after the last
  }
};

} // namespace Neuron::DrawingTests
