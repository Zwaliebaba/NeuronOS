// Tests/ViewsTests/NameWordsTests.cpp
//
// In a question, no two different names look the same (ADR-133). What looks the same is worked out here from the fonts
// that ship, so a new font that draws two more letters alike fails these tests.
#include "pch.h"
#include "Drawing/TextLayout.h"
#include "Drawing/Utf8.h"
#include "ScreenCore/ShippedFonts.h"
#include "Tests/ViewsTests/Person.h"
#include "Views/NameWords.h"
#include "Views/SigningText.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ViewsTests
{
namespace
{

using Views::Readable;
using Views::TraceOf;
using Views::Unmistakable;

const Drawing::FontSet& Fonts()
{
  static const Drawing::FontSet FONTS = ScreenCore::MakeShippedFonts();
  return FONTS;
}

const Drawing::Face& NameFace(std::uint32_t _weight)
{
  return Fonts().FaceAt(Fonts().FaceFor({.weight = _weight, .sizeSteps = 14 * Drawing::STEPS_PER_UNIT, .color = {}}));
}

std::string Utf8(std::u32string_view _text)
{
  std::string bytes;
  for (const char32_t letter : _text)
  {
    const auto value = static_cast<std::uint32_t>(letter);
    const auto put = [&bytes](std::uint32_t _byte) { bytes += static_cast<char>(static_cast<std::uint8_t>(_byte)); };
    if (value < 0x80)
    {
      put(value);
      continue;
    }
    const std::uint32_t more = value < 0x800 ? 1 : value < 0x10000 ? 2 : 3;
    put((more == 1 ? 0xC0u : more == 2 ? 0xE0u : 0xF0u) | (value >> (6 * more)));
    for (std::uint32_t left = more; left != 0; --left)
      put(0x80u | ((value >> (6 * (left - 1))) & 0x3Fu));
  }
  return bytes;
}

std::u32string CodePoints(std::string_view _text)
{
  std::u32string found;
  for (std::size_t offset = 0; offset < _text.size();)
  {
    const Drawing::CodePoint next = Drawing::CodePointAt(_text, offset);
    Assert::IsTrue(next.byteCount != 0, L"what is shown must be UTF-8");
    found += static_cast<char32_t>(next.value);
    offset += next.byteCount;
  }
  return found;
}

std::string OutlineOf(const Drawing::Glyph& _glyph)
{
  // The contours in one order, since a font may list them in any.
  std::vector<std::string> contours;
  for (const Drawing::Contour& contour : _glyph.outline)
  {
    std::string words = std::to_string(contour.start.x) + "," + std::to_string(contour.start.y);
    for (const Drawing::Segment& segment : contour.segments)
      words += " " + std::to_string(static_cast<int>(segment.kind)) + ":" + std::to_string(segment.first.x) + "," +
               std::to_string(segment.first.y) + "," + std::to_string(segment.end.x) + "," + std::to_string(segment.end.y);
    contours.push_back(std::move(words));
  }
  std::ranges::sort(contours);
  std::string all;
  for (const std::string& contour : contours)
    all += contour + ";";
  return all;
}

/// Not the same outline, but the same to a reader: seen in the drawings by comparing the areas of all of them.
constexpr std::array<std::u32string_view, 23> NEARLY_ALIKE{
  // clang-format off
  U"\u2E3A\u2E3B", // ⸺⸻
  U"\u0102\u04D0", // ĂӐ
  U"\u0103\u04D1", // ăӑ
  U"\u0114\u04D6", // ĔӖ
  U"\u0115\u04D7", // ĕӗ
  U"\u03B3\u04AF", // γү
  U"v\u03BD\u0475", // vνѵ
  U"V\u0474", // VѴ
  U"\u00F3\u03CC", // óό
  U"\u0398\u04E8\u0472", // ΘӨѲ
  U"\u04E9\u0473", // өѳ
  U"\u00B5\u03BC", // µμ
  U"\u041F\u220F\u03A0", // П∏Π
  U"\u2013\u2212\u2012", // –−‒
  U"\u0123\u0121", // ģġ
  U"\u0138\u03BA", // ĸκ
  U"\u0218\u1E62", // ȘṢ
  U"\u0219\u1E63", // șṣ
  U"\u021A\u1E6C", // ȚṬ
  U"\u021B\u1E6D", // țṭ
  U"\u0145\u1E46", // ŅṆ
  U"\u013B\u1E36", // ĻḶ
  U"\u2014\u2015", // —―
  // clang-format on
};

/// One code point is drawn like these several.
constexpr std::array<std::pair<char32_t, std::u32string_view>, 15> LIKE_SEVERAL{{
  // clang-format off
  {U'"', U"''"}, // "
  {U'\u201D', U"\u2019\u2019"}, // ”
  {U'\u201C', U"\u2018\u2018"}, // “
  {U'\u201E', U"\u201A\u201A"}, // „
  {U'\u00BB', U"\u203A\u203A"}, // »
  {U'\u00AB', U"\u2039\u2039"}, // «
  {U'\u2033', U"\u2032\u2032"}, // ″
  {U'\u2026', U"..."}, // …
  {U'\u203C', U"!!"}, // ‼
  {U'\u2047', U"??"}, // ⁇
  {U'\u2016', U"||"}, // ‖
  {U'\uFB01', U"fi"}, // ﬁ
  {U'\uFB02', U"fl"}, // ﬂ
  {U'\u0149', U"\u2019n"}, // ŉ
  {U'\u0133', U"ij"}, // ĳ
  // clang-format on
}};

/// For each code point the lowest one that a reader could take it for, in any face that ships.
const std::map<char32_t, char32_t>& LooksLike()
{
  static const std::map<char32_t, char32_t> FOUND = []
  {
    std::map<char32_t, char32_t> found;
    const auto firstOf = [&found](char32_t _letter)
    {
      while (found.contains(_letter) && found[_letter] != _letter)
        _letter = found[_letter];
      return _letter;
    };
    const auto join = [&](char32_t _one, char32_t _other)
    {
      const char32_t one = firstOf(_one);
      const char32_t other = firstOf(_other);
      found[std::max(one, other)] = std::min(one, other);
    };
    for (std::uint16_t face = 0; face < 4; ++face)
    {
      std::map<std::string, char32_t> outlines;
      for (const Drawing::Glyph& glyph : Fonts().FaceAt(face).glyphs)
        if (!glyph.outline.empty() && glyph.codePoint != 0)
          join(outlines.try_emplace(OutlineOf(glyph), glyph.codePoint).first->second, glyph.codePoint);
    }
    for (const std::u32string_view row : NEARLY_ALIKE)
      for (const char32_t letter : row)
        join(row.front(), letter);
    std::map<char32_t, char32_t> flat;
    for (const auto& [letter, first] : found)
      flat[letter] = firstOf(first);
    return flat;
  }();
  return FOUND;
}

/// What a reader makes of a text that is drawn: two texts with one picture are the same to the eye.
std::u32string PictureOf(std::string_view _shown)
{
  std::u32string picture;
  for (const char32_t letter : CodePoints(_shown))
  {
    Assert::IsTrue(letter == U' ' || letter == U'\n' || Views::HasDrawing(static_cast<std::uint32_t>(letter)),
                   L"something is shown that can't be seen");
    const auto several = std::ranges::find(LIKE_SEVERAL, letter, &std::pair<char32_t, std::u32string_view>::first);
    for (const char32_t one : several == LIKE_SEVERAL.end() ? std::u32string_view(&letter, 1) : several->second)
    {
      const auto found = LooksLike().find(one);
      picture += found == LooksLike().end() ? one : found->second;
    }
  }
  return picture;
}

/// The pairs that share an outline in a face, or look the same to a reader.
std::vector<std::pair<char32_t, char32_t>> Pairs()
{
  std::map<char32_t, std::vector<char32_t>> classes;
  for (const auto& [letter, first] : LooksLike())
    classes[first].push_back(letter);
  std::vector<std::pair<char32_t, char32_t>> pairs;
  for (const auto& [first, letters] : classes)
    for (std::size_t one = 0; one < letters.size(); ++one)
      for (std::size_t other = one + 1; other < letters.size(); ++other)
        pairs.emplace_back(letters[one], letters[other]);
  return pairs;
}

std::string AllOf(const Views::QuestionText& _text)
{
  std::string all = _text.title;
  for (const Views::QuestionLine& line : _text.lines)
    all += "\n" + line.label + "\n" + line.text;
  return all;
}

std::size_t WarningsIn(const Views::QuestionText& _text)
{
  return static_cast<std::size_t>(std::ranges::count(_text.lines, true, &Views::QuestionLine::isWarning));
}

/// The three questions that take a name of each kind, for one thing that has this name.
std::vector<std::string> QuestionsAbout(const std::string& _name)
{
  Views::ShownWorkspace workspace = SmallWorkspace();
  workspace.tasks.front().goals = {_name};
  const Crypto::Hash256 task = workspace.tasks.front().task;
  const Crypto::Hash256 device = workspace.devices.front().device;
  const Crypto::Hash256 object = workspace.tasks.front().objects.front().object;
  workspace.names = {{.name = _name, .targets = {device, object}}};
  return {AllOf(Views::TextOfSuspension({.device = device}, workspace)), AllOf(Views::TextOfMarking({.task = task}, workspace)),
          AllOf(Views::TextOfStop({.object = object, .host = Named(250)}, workspace))};
}

} // namespace

TEST_CLASS(NameWordsTests)
{
public:
  TEST_METHOD(WhatHasADrawingIsWhatTheFontsDraw)
  {
    const auto isDrawnIn = [](const Drawing::Face& _face, std::uint32_t _codePoint)
    {
      const auto found = std::ranges::lower_bound(_face.glyphs.begin() + 1, _face.glyphs.end(), _codePoint, {}, &Drawing::Glyph::codePoint);
      return found != _face.glyphs.end() && found->codePoint == _codePoint && !found->outline.empty();
    };
    for (std::uint32_t codePoint = 0; codePoint < 0x110000; ++codePoint)
    {
      // Accents that go on another letter, what has no sight of its own, a font's own signs, and the sign for a fault.
      const bool isBesideOthers = (codePoint >= 0x300 && codePoint < 0x370) || (codePoint >= 0x200B && codePoint < 0x2010) ||
                                  (codePoint >= 0x2028 && codePoint < 0x2030) || (codePoint >= 0xE000 && codePoint < 0xF900) ||
                                  codePoint == 0xFEFF || codePoint == 0xFFFD || codePoint == 0;
      const bool isDrawn = !isBesideOthers && isDrawnIn(NameFace(400), codePoint) && isDrawnIn(NameFace(700), codePoint);
      if (isDrawn != Views::HasDrawing(codePoint))
        Assert::Fail((L"HasDrawing is wrong for " + std::to_wstring(codePoint)).c_str());
    }
  }

  TEST_METHOD(ANameThatNeedsNothingIsLeftAlone)
  {
    for (const std::string_view name :
         {"Thesis", "Book a trip", "Stefan’s laptop", "Café Zoë", "Straße 7", "Łódź", "İstanbul", "Tiếng Việt", "Диплом", "Моя работа",
          "Διπλωματική", "Мой Budget", "C++ & C#", "2026-12-23, 10:15", "a/b_c (2)"})
    {
      Assert::AreEqual(std::string(name), Unmistakable(name));
      Assert::AreEqual(std::string(name), Readable(name));
      Assert::IsFalse(Views::MixesAlphabets(name));
    }
  }

  TEST_METHOD(WhatCouldBeMisreadIsSpelledOut)
  {
    Assert::AreEqual(std::string("P‹Cyrillic а U+0430›ypal"), Unmistakable("Pаypal"));
    Assert::AreEqual(std::string("сосо‹Cyrillic›"), Unmistakable("сосо"));         // from end to end
    Assert::AreEqual(std::string("Орех и Диплом"), Unmistakable("Орех и Диплом")); // a word beside it tells
    Assert::AreEqual(std::string("Диплом Cap‹Latin›"), Unmistakable("Диплом Cap"));
    Assert::AreEqual(std::string("a‹U+200B›b"), Unmistakable("a\xE2\x80\x8B"
                                                             "b"));
    Assert::AreEqual(std::string("a‹U+200B›b"), Readable("a\xE2\x80\x8B"
                                                         "b"));
    Assert::AreEqual(std::string("‹U+1F600›"), Readable("😀"));
    Assert::AreEqual(std::string("e‹U+0301›"), Unmistakable("e\xCC\x81"));
    Assert::AreEqual(std::string("‹space›a‹space›‹space›b"), Unmistakable(" a  b"));
    Assert::AreEqual(std::string("a‹U+201D›, ‹U+201C›b"), Unmistakable("a”, “b"));
    Assert::AreEqual(std::string("‹U+2039›U+200B‹U+203A›"), Unmistakable("‹U+200B›"));
    Assert::AreEqual(std::string("‹byte FF›"), Unmistakable("\xFF"));
    Assert::IsTrue(Views::MixesAlphabets("Pаypal") && !Views::MixesAlphabets("Диплом Cap"));
  }

  TEST_METHOD(NoTwoLettersThatLookAlikeAreShownTheSame)
  {
    const auto pairs = Pairs();
    Assert::IsTrue(pairs.size() > 80);
    for (const auto& [one, other] : pairs)
    {
      for (const std::u32string_view around : {U"", U"p", U"Thesis", U"\u0414\u0438\u043F\u043B\u043E\u043C", U"\u0394\u03B9\u03C0\u03BB",
                                               U"\u0441\u043E"}) // Диплом, Διπλ, со
      {
        const auto within = [around](char32_t _letter)
        {
          std::u32string name(around);
          name += _letter;
          name += around;
          return Utf8(name);
        };
        const std::string first = Unmistakable(within(one));
        const std::string second = Unmistakable(within(other));
        if (PictureOf(first) == PictureOf(second))
          Assert::Fail((L"the same: " + std::to_wstring(static_cast<std::uint32_t>(one)) + L" and " +
                        std::to_wstring(static_cast<std::uint32_t>(other)))
                         .c_str());
      }
    }
  }

  TEST_METHOD(NoTwoLettersThatLookAlikeAreTheSameInAnyQuestion)
  {
    for (const auto& [one, other] : Pairs())
    {
      const auto first = QuestionsAbout(Utf8(std::u32string(U"\u0441\u043E") + one));    // со
      const auto second = QuestionsAbout(Utf8(std::u32string(U"\u0441\u043E") + other)); // со
      for (std::size_t question = 0; question < first.size(); ++question)
        Assert::IsTrue(PictureOf(first[question]) != PictureOf(second[question]));
    }
  }

  TEST_METHOD(NoTwoNamesOfTrickyLettersAreShownTheSame)
  {
    // Every name of up to three of these, which stand for each rule: letters of one drawing in two or three alphabets,
    // letters of one alphabet that tell it, pairs in one alphabet, quotes, spaces, what can't be seen, and the marks.
    constexpr std::u32string_view TRICKY =
      U"a\u0430o\u043E\u03BFc\u0441p\u0440\u0391A\u0410D\u0414\u0394v\u03BD\u00D0\u0110\u0131\u0133ij\u0121\u0123'"
      U"\"\u2019\u201D\u201C\u2039\u203A\u00BB-\u2010 \u00A0\u200B\u0301\u202E\U0001F600\u4E2D.\u20260U+1";
    std::map<std::u32string, std::u32string> shown;
    const auto show = [&shown](const std::u32string& _name)
    {
      const auto [found, isNew] = shown.emplace(PictureOf(Unmistakable(Utf8(_name))), _name);
      if (!isNew && found->second != _name)
        Assert::Fail(L"two names have one picture");
    };
    for (const char32_t first : TRICKY)
    {
      show({first});
      for (const char32_t second : TRICKY)
      {
        show({first, second});
        for (const char32_t third : TRICKY)
          show({first, second, third});
      }
    }
    for (std::uint32_t run = 0; run < 20; ++run)
    {
      std::mt19937 random(run);
      for (int count = 0; count < 1000; ++count)
      {
        std::u32string name;
        for (std::uint32_t left = 4 + random() % 8; left != 0; --left)
          name += TRICKY[random() % TRICKY.size()];
        show(name);
      }
    }
  }

  TEST_METHOD(TheEndOfALineHidesNoSpace)
  {
    // The narrowest and the widest letters, in words of any length: with the lines as they are drawn, a name with a
    // space and the same one without it are never the same.
    std::map<std::string, std::string> shown;
    const auto show = [&shown](const std::string& _name)
    {
      const std::string words = Unmistakable(_name);
      Drawing::TextBlock block;
      block.widthSteps = 374 * Drawing::STEPS_PER_UNIT;
      block.wrap = Drawing::TextWrap::Words;
      block.runs = {{.style = {.weight = 700, .sizeSteps = 14 * Drawing::STEPS_PER_UNIT, .color = {}}, .text = words}};
      const Drawing::TextLayout layout(block, Fonts());
      std::string lines;
      for (const Drawing::TextLine& line : layout.Lines())
      {
        std::string_view seen = std::string_view(words).substr(line.firstByte, line.endByte - line.firstByte);
        while (seen.ends_with(' '))
          seen.remove_suffix(1);
        lines += std::string(seen) + "\n";
      }
      const auto [found, isNew] = shown.emplace(lines, _name);
      Assert::IsTrue(isNew || found->second == _name, L"the end of a line hides a space");
    };
    for (const std::string_view letter : {"W", "i", "o", "-", "\xE2\x80\x8B"})
    {
      for (std::size_t length = 1; length < 150 / letter.size(); ++length)
      {
        std::string word;
        for (std::size_t count = 0; count < length; ++count)
          word += letter;
        for (const std::string_view next : {"a", "Wab", "long-winded"})
        {
          show(word + " " + std::string(next));
          show(word + std::string(next));
        }
      }
    }
  }

  TEST_METHOD(ALongNameIsShownWhole)
  {
    std::string goal;
    for (int count = 0; count < 300; ++count)
      goal += "word" + std::to_string(count) + " ";
    goal += "end";
    Views::ShownWorkspace workspace = SmallWorkspace();
    workspace.tasks.front().goals = {goal};
    const auto text = Views::TextOfMarking({.task = workspace.tasks.front().task}, workspace);
    std::string all;
    for (const Views::QuestionLine& line : text.lines)
    {
      Assert::IsTrue(line.text.size() <= 600, L"a line must fit on a page");
      all += line.text;
    }
    Assert::IsTrue(all.contains("“" + goal + "”") && text.lines.size() > 5);

    // Also one without a place to break it.
    const std::string solid(4000, 'x');
    workspace.tasks.front().goals = {solid};
    all.clear();
    for (const Views::QuestionLine& line : Views::TextOfMarking({.task = workspace.tasks.front().task}, workspace).lines)
      all += line.text;
    Assert::IsTrue(all.contains("“" + solid + "”"));
  }

  TEST_METHOD(ANameThatLooksLikeAnotherOneIsSaidToBeAnother)
  {
    Views::ShownWorkspace workspace = SmallWorkspace();
    const Crypto::Hash256 copy = Named(200);
    const Crypto::Hash256 host = workspace.devices.front().device;
    const auto ask = [&](const std::string& _name)
    {
      workspace.names = {{.name = "Calendar", .targets = {Named(201)}}, {.name = _name, .targets = {copy}}};
      if (_name == "Calendar")
        workspace.names = {{.name = _name, .targets = {copy, Named(201)}}};
      return Views::TextOfStop({.object = copy, .host = host}, workspace);
    };
    const std::string hidden = Utf8(U"Calen\u200Bdar");
    for (const std::string_view name : std::initializer_list<std::string_view>{"Cаlendar", "Calendar", "Сalendar", "calendar", "Ca1endar",
                                                                               "Calen dar", "Calendár", hidden})
    {
      const auto text = ask(std::string(name));
      Assert::IsTrue(WarningsIn(text) >= 1, L"a copy is not told apart");
      const std::string all = AllOf(text);
      Assert::IsTrue(all.contains(Views::ShortWords(Named(201))) && all.contains(Views::LongWords(copy)));
      Assert::IsTrue(all.contains("New: in no task of yours"), L"it is not said to be new");
    }
    for (const std::string_view name : {"Диплом", "Орех", "Calculator", "Kalender"})
      Assert::AreEqual(std::size_t{0}, WarningsIn(ask(std::string(name))), L"a name of its own is no reason to warn");

    // A device with such a name is another kind of thing.
    workspace.names = {{.name = "Calendar", .targets = {host}}, {.name = "Cаlendar", .targets = {copy}}};
    Assert::IsFalse(AllOf(Views::TextOfSuspension({.device = host}, workspace)).contains("Look twice"));
  }

  TEST_METHOD(ATaskIsComparedWithTheOtherTasks)
  {
    Views::ShownWorkspace workspace = SmallWorkspace();
    Assert::IsTrue(workspace.tasks.size() >= 2);
    workspace.tasks[0].goals = {"Pay the rent", "Pay rent"};
    workspace.tasks[1].goals = {"Pаy the rent"};
    const auto text = Views::TextOfMarking({.task = workspace.tasks[0].task}, workspace);
    Assert::AreEqual(std::size_t{1}, WarningsIn(text));
    Assert::IsTrue(AllOf(text).contains("“Pay the rent”, “Pay rent”"), L"every goal is shown, not the first alone");
    workspace.tasks[0].goals.clear();
    Assert::IsTrue(AllOf(Views::TextOfMarking({.task = workspace.tasks[0].task}, workspace)).contains("A task without a goal"));
  }

  TEST_METHOD(ATraceIsWhatAHastyEyeKeeps)
  {
    Assert::AreEqual(TraceOf("Thesis"), TraceOf("THESIS"));
    Assert::AreEqual(TraceOf("modern"), TraceOf("rnodern"));
    Assert::AreEqual(TraceOf("Bill"), TraceOf("BiII"));
    Assert::IsTrue(TraceOf("Thesis") != TraceOf("Theses") && TraceOf("中文") != TraceOf("中国"));
    Assert::IsTrue(TraceOf("- !").empty());
  }
};

} // namespace Neuron::ViewsTests
