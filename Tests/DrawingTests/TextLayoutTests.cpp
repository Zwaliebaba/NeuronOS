// Tests/DrawingTests/TextLayoutTests.cpp
//
// Where lines break, where letters stand, and where the caret goes. The text is 10 units high, so in the test font a
// wide letter (e, h, n, o) is 384 steps, H is 448, a space, i and l are 192, and a hyphen is 256.
#include "pch.h"
#include "Drawing/TextLayout.h"
#include "Tests/DrawingTests/Lists.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::DrawingTests
{
namespace
{

using Drawing::TextBlock;
using Drawing::TextLayout;
using Drawing::TextWrap;

/// The text in lines, with | between them.
[[nodiscard]] std::string LinesOf(const TextBlock& _text)
{
  std::string whole;
  for (const Drawing::TextRun& run : _text.runs)
  {
    whole += run.text;
  }
  const Drawing::FontSet fonts = TestFonts();
  const TextLayout layout(_text, fonts);
  std::string lines;
  for (const Drawing::TextLine& line : layout.Lines())
  {
    lines += (lines.empty() && line.firstByte == 0 ? "" : "|") + whole.substr(line.firstByte, line.endByte - line.firstByte);
    lines += !layout.GlyphsOf(line).empty() && layout.GlyphsOf(line).back().byteCount == 0 ? "..." : "";
  }
  return lines;
}

[[nodiscard]] std::string Wrapped(const char* _text, std::int32_t _widthSteps)
{
  TextBlock text = Text({Run(_text)}, 0, TextWrap::Words);
  text.widthSteps = _widthSteps;
  return LinesOf(text);
}

} // namespace

TEST_CLASS(TextLayoutTests)
{
public:
  TEST_METHOD(ALineBreaksWhereAWordEnds)
  {
    // "oh" is 768 and "hello" 1536.
    Assert::AreEqual(std::string("oh hello"), Wrapped("oh hello", 2496));
    Assert::AreEqual(std::string("oh |hello"), Wrapped("oh hello", 2495));
    Assert::AreEqual(std::string("oh |hello"), Wrapped("oh hello", 1536));
    // The spaces at the end of a line take no room on it, however many there are.
    Assert::AreEqual(std::string("oh   |oh"), Wrapped("oh   oh", 768));
    Assert::AreEqual(std::string("oh-|oh"), Wrapped("oh-oh", 1024));
  }

  TEST_METHOD(AWordThatIsTooLongIsBrokenAndEveryLineHasALetter)
  {
    Assert::AreEqual(std::string("hel|lo"), Wrapped("hello", 1000));
    Assert::AreEqual(std::string("oh |hel|lo"), Wrapped("oh hello", 1000));
    Assert::AreEqual(std::string("h|e|l|l|o"), Wrapped("hello", 0));
  }

  TEST_METHOD(ALineFeedEndsALineAndTheLastOneIsEmpty)
  {
    Assert::AreEqual(std::string("oh\n|\n|oh"), Wrapped("oh\n\noh", 9999));
    Assert::AreEqual(std::string("oh\n|"), Wrapped("oh\n", 9999));
    Assert::AreEqual(std::string(), Wrapped("", 9999));
    const Drawing::FontSet fonts = TestFonts();
    const TextLayout nothing(Text({Run("")}, 10), fonts);
    Assert::AreEqual<std::size_t>(1, nothing.Lines().size());
    // An empty line is as high as a full one: 800, 200 and 100 of a thousand, in steps.
    Assert::AreEqual<std::int64_t>(512 + 128 + 64, nothing.HeightSteps());
    Assert::AreEqual<std::int64_t>(0, nothing.WidthSteps());
  }

  TEST_METHOD(TextThatDoesNotWrapStaysOnItsLine)
  {
    Assert::AreEqual(std::string("oh hello\n|oh"), LinesOf(Text({Run("oh hello\noh")}, 1)));
  }

  TEST_METHOD(AnAccentStaysWithItsLetter)
  {
    const std::string accented = "e\xCC\x81";
    Assert::AreEqual(accented + "|" + accented, Wrapped((accented + accented).c_str(), 0));
    const Drawing::FontSet fonts = TestFonts();
    const TextLayout layout(Text({Run(accented + "H")}, 100), fonts);
    // No caret goes between the two: a point on the letter gives its start, or what comes after the accent.
    Assert::AreEqual(0u, layout.OffsetAt(191, 0));
    Assert::AreEqual(3u, layout.OffsetAt(192, 0));
    Assert::AreEqual<std::int64_t>(384, layout.CaretAt(3).xSteps);
  }

  TEST_METHOD(TextThatIsCutEndsInAnEllipsis)
  {
    // The ellipsis is 576 wide.
    TextBlock text = Text({Run("hello hello")}, 0);
    text.widthSteps = 1728;
    text.overflow = Drawing::TextOverflow::Ellipsis;
    Assert::AreEqual(std::string("hell..."), LinesOf(text));
    // No space is left in front of it.
    text.widthSteps = 1536 + 192 + 576;
    Assert::AreEqual(std::string("hello..."), LinesOf(text));
    text.widthSteps = 3264;
    Assert::AreEqual(std::string("hello hello"), LinesOf(text));
    // When not even the ellipsis fits, it is all there is.
    text.widthSteps = 10;
    Assert::AreEqual(std::string("..."), LinesOf(text));
    text.overflow = Drawing::TextOverflow::Show;
    Assert::AreEqual(std::string("hello hello"), LinesOf(text));
  }

  TEST_METHOD(OnlyTheLinesThatWereAskedForAreShown)
  {
    const Drawing::FontSet fonts = TestFonts();
    TextBlock text = Text({Run("oh hello oh")}, 24, TextWrap::Words);
    text.lineCountMax = 2;
    Assert::AreEqual(std::string("oh |hello "), LinesOf(text));
    Assert::IsTrue(TextLayout(text, fonts).IsCut());
    text.overflow = Drawing::TextOverflow::Ellipsis;
    Assert::AreEqual(std::string("oh |hel..."), LinesOf(text));
    text.lineCountMax = 3;
    Assert::AreEqual(std::string("oh |hello |oh"), LinesOf(text));
    Assert::IsFalse(TextLayout(text, fonts).IsCut());
    // An empty line that finds no room is no text that is not shown.
    text = Text({Run("oh\n")}, 24, TextWrap::Words);
    text.overflow = Drawing::TextOverflow::Ellipsis;
    text.lineCountMax = 1;
    Assert::AreEqual(std::string("oh\n"), LinesOf(text));
    Assert::IsFalse(TextLayout(text, fonts).IsCut());
  }

  TEST_METHOD(ALineIsPutWhereItIsAlignedTo)
  {
    const Drawing::FontSet fonts = TestFonts();
    TextBlock text = Text({Run("oh   hello")}, 0, TextWrap::Words);
    text.widthSteps = 2000;
    text.alignment = Drawing::TextAlignment::Center;
    const TextLayout centered(text, fonts);
    // The spaces at the end of the first line do not push it aside.
    Assert::AreEqual<std::int64_t>((2000 - 768) / 2, centered.Lines()[0].leftSteps);
    Assert::AreEqual<std::int64_t>((2000 - 1536) / 2, centered.Lines()[1].leftSteps);
    text.alignment = Drawing::TextAlignment::End;
    Assert::AreEqual<std::int64_t>(2000 - 768, TextLayout(text, fonts).Lines()[0].leftSteps);
    // A line that does not fit begins at the start, so that its beginning is what is read.
    text.wrap = TextWrap::None;
    Assert::AreEqual<std::int64_t>(0, TextLayout(text, fonts).Lines()[0].leftSteps);
  }

  TEST_METHOD(RunsOfTwoSizesStandOnOneLine)
  {
    const Drawing::FontSet fonts = TestFonts();
    const TextLayout layout(Text({Run("H"), Run("H", 20, BLUE, 700)}, 100), fonts);
    const Drawing::TextLine& line = layout.Lines()[0];
    Assert::AreEqual<std::int64_t>(1408, line.heightSteps);
    Assert::AreEqual<std::int64_t>(64 + 1024, line.baselineSteps);
    Assert::AreEqual<std::int64_t>(448 + 896, line.widthSteps);
    Assert::AreEqual<int>(0, layout.GlyphsOf(line)[0].place.face);
    Assert::AreEqual<int>(1, layout.GlyphsOf(line)[1].place.face);
  }

  TEST_METHOD(ALineHeightThatIsGivenIsKept)
  {
    const Drawing::FontSet fonts = TestFonts();
    TextBlock text = Text({Run("oh\noh")}, 100);
    text.lineHeightSteps = 1000;
    const TextLayout layout(text, fonts);
    Assert::AreEqual<std::int64_t>(2000, layout.HeightSteps());
    Assert::AreEqual<std::int64_t>(1000 + (1000 - 640) / 2 + 512, layout.Lines()[1].baselineSteps);
  }

  TEST_METHOD(ACodePointWithoutAGlyphIsSeen)
  {
    const Drawing::FontSet fonts = TestFonts();
    const TextLayout layout(Text({Run("\xF0\x9F\x98\x80\tH")}, 100), fonts);
    const auto glyphs = layout.GlyphsOf(layout.Lines()[0]);
    Assert::AreEqual(0u, glyphs[0].place.glyph);
    Assert::AreEqual<int>(4, glyphs[0].byteCount);
    // A tab is four spaces.
    Assert::AreEqual<std::int64_t>(1152, glyphs[2].xSteps);
  }

  TEST_METHOD(TheCaretGoesWhereAPointIs)
  {
    const Drawing::FontSet fonts = TestFonts();
    const TextLayout layout(Text({Run("oh hello\nH")}, 24, TextWrap::Words), fonts);
    // "oh ", then "hello" with a line feed, then "H". A line is 704 high.
    Assert::AreEqual<std::size_t>(3, layout.Lines().size());
    Assert::AreEqual(0u, layout.OffsetAt(-500, -500));
    Assert::AreEqual(1u, layout.OffsetAt(200, 10));
    // Past the end of a line that was broken: before the space, since the place after it is on the next line.
    Assert::AreEqual(2u, layout.OffsetAt(9999, 10));
    Assert::AreEqual(3u, layout.OffsetAt(0, 704));
    Assert::AreEqual(8u, layout.OffsetAt(9999, 704));
    Assert::AreEqual(10u, layout.OffsetAt(9999, 9999));
    const Drawing::CaretPlace afterBreak = layout.CaretAt(3);
    Assert::AreEqual<std::int64_t>(0, afterBreak.xSteps);
    Assert::AreEqual<std::int64_t>(704, afterBreak.topSteps);
    Assert::AreEqual<std::int64_t>(1536, layout.CaretAt(8).xSteps);
    Assert::AreEqual<std::int64_t>(448, layout.CaretAt(10).xSteps);
    Assert::AreEqual<std::int64_t>(1408, layout.CaretAt(10).topSteps);
  }
};

} // namespace Neuron::DrawingTests
