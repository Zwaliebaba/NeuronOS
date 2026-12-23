// Views/NameWords.cpp
#include "pch.h"
#include "Views/NameWords.h"

#include "Drawing/Utf8.h"

#include <algorithm>
#include <array>
#include <span>
#include <vector>

namespace Neuron::Views
{
namespace
{

enum class Alphabet : std::uint8_t
{
  None,
  Latin,
  Greek,
  Cyrillic,
};

struct Range
{
  std::uint32_t first = 0;
  std::uint32_t last = 0;
};

/// What both weights of the letters that names are drawn with have a visible drawing for. ScreenCoreTests works it out
/// from the fonts and compares.
constexpr std::array DRAWN{
  // clang-format off
  Range{0x21, 0x7E}, Range{0xA1, 0xAC}, Range{0xAE, 0x17F}, Range{0x18F, 0x18F}, Range{0x192, 0x192}, Range{0x1A0, 0x1A1},
  Range{0x1AF, 0x1B0}, Range{0x1CD, 0x1DC}, Range{0x1FA, 0x1FF}, Range{0x218, 0x21B}, Range{0x237, 0x237}, Range{0x259, 0x259},
  Range{0x2BB, 0x2BC}, Range{0x2C6, 0x2C7}, Range{0x2D8, 0x2DD}, Range{0x37E, 0x37E}, Range{0x384, 0x38A}, Range{0x38C, 0x38C},
  Range{0x38E, 0x3A1}, Range{0x3A3, 0x3CE}, Range{0x400, 0x45F}, Range{0x462, 0x463}, Range{0x46A, 0x46B}, Range{0x472, 0x475},
  Range{0x490, 0x4C2}, Range{0x4CF, 0x4D9}, Range{0x4DC, 0x4E9}, Range{0x4EE, 0x4F9}, Range{0x524, 0x525}, Range{0xE3F, 0xE3F},
  Range{0x1E0C, 0x1E0D}, Range{0x1E12, 0x1E13}, Range{0x1E24, 0x1E25}, Range{0x1E36, 0x1E37}, Range{0x1E3C, 0x1E3D},
  Range{0x1E40, 0x1E47}, Range{0x1E4A, 0x1E4B}, Range{0x1E62, 0x1E63}, Range{0x1E6C, 0x1E6D}, Range{0x1E70, 0x1E71},
  Range{0x1E80, 0x1E85}, Range{0x1E92, 0x1E93}, Range{0x1E9E, 0x1E9E}, Range{0x1EA0, 0x1EF9}, Range{0x2010, 0x2016},
  Range{0x2018, 0x201A}, Range{0x201C, 0x201E}, Range{0x2020, 0x2022}, Range{0x2026, 0x2026}, Range{0x2030, 0x2030},
  Range{0x2032, 0x2033}, Range{0x2039, 0x203A}, Range{0x203C, 0x203E}, Range{0x2042, 0x2042}, Range{0x2044, 0x2044},
  Range{0x2047, 0x2049}, Range{0x2051, 0x2051}, Range{0x2053, 0x2053}, Range{0x2056, 0x2056}, Range{0x2058, 0x205B},
  Range{0x205D, 0x205E}, Range{0x2070, 0x2070}, Range{0x2074, 0x2079}, Range{0x2080, 0x2089}, Range{0x20A1, 0x20A1},
  Range{0x20A4, 0x20A4}, Range{0x20A6, 0x20A6}, Range{0x20A8, 0x20AE}, Range{0x20B1, 0x20B2}, Range{0x20B4, 0x20B5},
  Range{0x20B8, 0x20BA}, Range{0x20BC, 0x20C1}, Range{0x20C3, 0x20C4}, Range{0x2113, 0x2113}, Range{0x2116, 0x2116},
  Range{0x2122, 0x2122}, Range{0x2126, 0x2126}, Range{0x212E, 0x212E}, Range{0x2150, 0x2151}, Range{0x2153, 0x215E},
  Range{0x2190, 0x2199}, Range{0x21A9, 0x21AA}, Range{0x21B0, 0x21B3}, Range{0x21B6, 0x21B7}, Range{0x21BA, 0x21BB},
  Range{0x21C4, 0x21C4}, Range{0x21C6, 0x21C6}, Range{0x2202, 0x2202}, Range{0x2206, 0x2206}, Range{0x220F, 0x220F},
  Range{0x2211, 0x2212}, Range{0x2215, 0x2215}, Range{0x2219, 0x221A}, Range{0x221E, 0x221E}, Range{0x222B, 0x222B},
  Range{0x2236, 0x2236}, Range{0x2248, 0x2248}, Range{0x2260, 0x2260}, Range{0x2264, 0x2265}, Range{0x25CA, 0x25CA},
  Range{0x2713, 0x2713}, Range{0x274C, 0x274C}, Range{0x2B0E, 0x2B11}, Range{0x2E3A, 0x2E3B}, Range{0xFB01, 0xFB02},
  // clang-format on
};

/// The letters that are written as themselves in a word of their alphabet. Within one alphabet no two of them have the
/// same drawing: Ð gives way to Đ, ġ to ģ, Ӏ to І, and so do letters that are drawn like two others, such as ĳ and ŉ.
constexpr std::array LATIN_LETTERS{
  Range{0x41, 0x5A},   Range{0x61, 0x7A},   Range{0xC0, 0xCF},   Range{0xD1, 0xD6},   Range{0xD8, 0xF6},     Range{0xF8, 0x120},
  Range{0x122, 0x131}, Range{0x134, 0x137}, Range{0x139, 0x13E}, Range{0x141, 0x148}, Range{0x14A, 0x17E},   Range{0x18F, 0x18F},
  Range{0x1A0, 0x1A1}, Range{0x1AF, 0x1B0}, Range{0x218, 0x21B}, Range{0x259, 0x259}, Range{0x1E9E, 0x1E9E}, Range{0x1EA0, 0x1EF9},
};
constexpr std::array GREEK_LETTERS{Range{0x386, 0x386}, Range{0x388, 0x38A}, Range{0x38C, 0x38C}, Range{0x38E, 0x3A1}, Range{0x3A3, 0x3CE}};
constexpr std::array CYRILLIC_LETTERS{Range{0x400, 0x45F}, Range{0x490, 0x4BF}, Range{0x4CF, 0x4D9}, Range{0x4DC, 0x4E9},
                                      Range{0x4EE, 0x4F9}};

/// Signs beside those of ASCII that are written as themselves. Every other one is like one of these or of ASCII, or it
/// is rare enough in a name to be spelled out.
constexpr std::u32string_view SIGNS = U"\u2019\u2013\u2014\u20AC\u00A3\u00A7\u00B0\u00BF\u00A1"; // ’–—€£§°¿¡

/// Letters of different alphabets, and a few digits, that are the same drawing or nearly so in our letters. The first of
/// each row stands for the others in a trace. A word with a letter in no row can be read in one alphabet only.
constexpr std::array<std::u32string_view, 45> ALIKE{
  // clang-format off
  U"A\u0391\u0410\u0386\u039B\u04D2\u04D0", // AΑАΆΛӒӐ
  U"B\u0392\u0412\u0411", // BΒВБ
  U"C\u0421\u0404\u04AA", // CСЄҪ
  U"E\u0395\u0415\u0388\u0400\u0401\u04D6", // EΕЕΈЀЁӖ
  U"H\u0397\u041D\u0389\u04A2\u04A4", // HΗНΉҢҤ
  U"I\u0399\u0406\u038A\u0407\u03AA\u04C0", // IΙІΊЇΪӀ
  U"J\u0408", // JЈ
  U"K\u039A\u041A\u049A\u049E\u040C", // KΚКҚҞЌ
  U"M\u039C\u041C", // MΜМ
  U"N\u039D", // NΝ
  U"O\u039F\u041E\u038C\u0398\u04E8\u0472\u04E6", // OΟОΌΘӨѲӦ
  U"P\u03A1\u0420", // PΡР
  U"S\u0405", // SЅ
  U"T\u03A4\u0422\u04AC", // TΤТҬ
  U"U\u040F", // UЏ
  U"X\u03A7\u0425\u04B2", // XΧХҲ
  U"Y\u03A5\u04AE\u04B0\u038E\u0423\u040E\u03AB\u04F0\u04F2\u04EE", // YΥҮҰΎУЎΫӰӲӮ
  U"Z\u0396", // ZΖ
  U"a\u0430\u04D1\u04D3\u03B1", // aаӑӓα
  U"c\u0441\u04AB\u0454\u03C2", // cсҫєς
  U"e\u0435\u0451\u0450\u04D7\u03B5\u03AD", // eеёѐӗεέ
  U"h\u04BB", // hһ
  U"i\u0456\u0457\u03AF\u03CA\u0390\u03B9", // iіїίϊΐι
  U"j\u0458", // jј
  U"k\u03BA\u043A\u049B\u049D\u045C\u049F", // kκкқҝќҟ
  U"l\u04CF", // lӏ
  U"n\u043F\u03B7\u03AE", // nпηή
  U"o\u03BF\u043E\u03C3\u03CC\u04E9\u0473\u04E7", // oοоσόөѳӧ
  U"p\u0440\u03C1", // pрρ
  U"r\u0433\u0491\u0453\u0493\u04F7", // rгґѓғӷ
  U"s\u0455", // sѕ
  U"t\u03C4\u0442\u04AD", // tτтҭ
  U"u\u03C5\u03CD\u03CB\u03B0\u045F", // uυύϋΰџ
  U"v\u03BD\u0475", // vνѵ
  U"x\u0445\u04B3", // xхҳ
  U"y\u0443\u045E\u04EF\u04F1\u04F3\u04AF\u04B1\u03B3", // yуўӯӱӳүұγ
  U"3\u0417\u0498\u04DE\u042D", // 3ЗҘӞЭ
  U"6\u0431", // 6б
  U"\u0393\u0413\u0490\u0492\u0403\u04F6", // ΓГҐҒЃӶ
  U"\u03A0\u041F", // ΠП
  U"\u03A6\u0424", // ΦФ
  U"\u0127\u045B\u0452", // ħћђ
  U"\u0259\u04D9\u044D", // əәэ
  U"\u00C6\u04D4", // ÆӔ
  U"\u00E6\u04D5", // æӕ
  // clang-format on
};

/// The letter under the accents, for the ranges that have them, and ? where there is none.
constexpr Range PLAIN_LATIN{0xC0, 0x17F};
constexpr std::u32string_view PLAIN_LATIN_LETTERS =
  U"AAAAAA\u00C6CEEEEIIIIDNOOOOO?OUUUUY\u00DE\u00DFaaaaaa\u00E6ceeeeiiii\u00F0nooooo?ouuuuy\u00FEy" // ÆÞßæðþ
  U"AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhH\u0127IiIiIiIiIiJjJjKkkLlLlLlLlLlNnNnNnnNnOoOoOo\u0152\u0153RrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYy"
  U"YZzZzZz\u017F"; // ħŒœſ
constexpr Range PLAIN_VIETNAMESE{0x1EA0, 0x1EF9};
constexpr std::u32string_view PLAIN_VIETNAMESE_LETTERS =
  U"AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEeEeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy";
static_assert(PLAIN_LATIN_LETTERS.size() == PLAIN_LATIN.last - PLAIN_LATIN.first + 1);
static_assert(PLAIN_VIETNAMESE_LETTERS.size() == PLAIN_VIETNAMESE.last - PLAIN_VIETNAMESE.first + 1);

constexpr std::uint32_t OPENS = 0x2039;  // ‹
constexpr std::uint32_t CLOSES = 0x203A; // ›
/// A line breaks inside a word only when the word is wider than the line. Beside a word of more letters than this, a
/// space at the end of a line could be taken for such a break, so it is written out.
constexpr std::size_t WORD_LETTER_COUNT_MAX = 20;

[[nodiscard]] bool IsIn(std::span<const Range> _ranges, std::uint32_t _codePoint) noexcept
{
  return std::ranges::any_of(_ranges,
                             [_codePoint](const Range& _range) { return _codePoint >= _range.first && _codePoint <= _range.last; });
}

[[nodiscard]] Alphabet AlphabetOf(std::uint32_t _codePoint) noexcept
{
  if ((_codePoint >= 'A' && _codePoint <= 'Z') || (_codePoint >= 'a' && _codePoint <= 'z') ||
      (_codePoint >= 0xC0 && _codePoint <= 0x24F && _codePoint != 0xD7 && _codePoint != 0xF7) ||
      (_codePoint >= 0x250 && _codePoint <= 0x2AF) || (_codePoint >= 0x1E00 && _codePoint <= 0x1EFF))
  {
    return Alphabet::Latin;
  }
  if ((_codePoint >= 0x370 && _codePoint <= 0x3FF && _codePoint != 0x37E && _codePoint != 0x387) ||
      (_codePoint >= 0x1F00 && _codePoint <= 0x1FFF))
  {
    return Alphabet::Greek;
  }
  if ((_codePoint >= 0x400 && _codePoint <= 0x52F) || (_codePoint >= 0x1C80 && _codePoint <= 0x1C8F))
  {
    return Alphabet::Cyrillic;
  }
  return Alphabet::None;
}

[[nodiscard]] std::string_view WordsOf(Alphabet _alphabet) noexcept
{
  switch (_alphabet)
  {
  case Alphabet::Latin:
    return "Latin";
  case Alphabet::Greek:
    return "Greek";
  case Alphabet::Cyrillic:
    return "Cyrillic";
  case Alphabet::None:
    break;
  }
  return {};
}

/// Whether it is written as itself in a word of its own alphabet.
[[nodiscard]] bool IsOwnLetter(std::uint32_t _codePoint) noexcept
{
  switch (AlphabetOf(_codePoint))
  {
  case Alphabet::Latin:
    return IsIn(LATIN_LETTERS, _codePoint);
  case Alphabet::Greek:
    return IsIn(GREEK_LETTERS, _codePoint);
  case Alphabet::Cyrillic:
    return IsIn(CYRILLIC_LETTERS, _codePoint);
  case Alphabet::None:
    break;
  }
  return false;
}

[[nodiscard]] std::uint32_t WithoutAccent(std::uint32_t _codePoint) noexcept
{
  if (_codePoint >= PLAIN_LATIN.first && _codePoint <= PLAIN_LATIN.last)
  {
    return PLAIN_LATIN_LETTERS[_codePoint - PLAIN_LATIN.first];
  }
  if (_codePoint >= PLAIN_VIETNAMESE.first && _codePoint <= PLAIN_VIETNAMESE.last)
  {
    return PLAIN_VIETNAMESE_LETTERS[_codePoint - PLAIN_VIETNAMESE.first];
  }
  switch (_codePoint)
  {
  case 0x1A0:
    return U'O';
  case 0x1A1:
    return U'o';
  case 0x1AF:
    return U'U';
  case 0x1B0:
    return U'u';
  case 0x218:
    return U'S';
  case 0x219:
    return U's';
  case 0x21A:
    return U'T';
  case 0x21B:
    return U't';
  case 0x18F:
  case 0x4D8:
    return 0x259; // ə, large and small alike
  case 0x1E9E:
    return 0xDF;
  default:
    return _codePoint;
  }
}

/// The first of the row it is in, or nothing.
[[nodiscard]] std::uint32_t FirstOfItsRow(std::uint32_t _codePoint) noexcept
{
  const auto row =
    std::ranges::find_if(ALIKE, [_codePoint](std::u32string_view _row) { return _row.contains(static_cast<char32_t>(_codePoint)); });
  return row == ALIKE.end() ? 0 : row->front();
}

/// Whether whoever sees it knows its alphabet.
[[nodiscard]] bool TellsItsAlphabet(std::uint32_t _codePoint) noexcept
{
  return FirstOfItsRow(WithoutAccent(_codePoint)) == 0;
}

/// The code points of a text. A byte that belongs to none is given as one past the last code point, plus the byte.
constexpr std::uint32_t LOOSE_BYTE = 0x110000;
[[nodiscard]] std::vector<std::uint32_t> CodePointsOf(std::string_view _text) noexcept
{
  std::vector<std::uint32_t> found;
  found.reserve(_text.size());
  for (std::size_t offset = 0; offset < _text.size();)
  {
    const Drawing::CodePoint next = Drawing::CodePointAt(_text, offset);
    found.push_back(next.byteCount == 0 ? LOOSE_BYTE + static_cast<std::uint8_t>(_text[offset]) : next.value);
    offset += std::max(next.byteCount, 1u);
  }
  return found;
}

void Add(std::string& _words, std::uint32_t _codePoint) noexcept
{
  const auto put = [&_words](std::uint32_t _byte) { _words += static_cast<char>(static_cast<std::uint8_t>(_byte)); };
  if (_codePoint < 0x80)
  {
    put(_codePoint);
  }
  else if (_codePoint < 0x800)
  {
    put(0xC0u | (_codePoint >> 6u));
    put(0x80u | (_codePoint & 0x3Fu));
  }
  else if (_codePoint < 0x10000)
  {
    put(0xE0u | (_codePoint >> 12u));
    put(0x80u | ((_codePoint >> 6u) & 0x3Fu));
    put(0x80u | (_codePoint & 0x3Fu));
  }
  else
  {
    put(0xF0u | (_codePoint >> 18u));
    put(0x80u | ((_codePoint >> 12u) & 0x3Fu));
    put(0x80u | ((_codePoint >> 6u) & 0x3Fu));
    put(0x80u | (_codePoint & 0x3Fu));
  }
}

void AddDigits(std::string& _words, std::uint32_t _number, std::uint32_t _digitCountMin) noexcept
{
  constexpr std::string_view DIGITS = "0123456789ABCDEF";
  std::uint32_t digitCount = _digitCountMin;
  while (digitCount < 8 && (_number >> (4 * digitCount)) != 0)
  {
    ++digitCount;
  }
  while (digitCount != 0)
  {
    --digitCount;
    _words += DIGITS[(_number >> (4 * digitCount)) & 0xFu];
  }
}

/// ‹Cyrillic а U+0430›, with the drawing only where it can be seen and can't be taken for a mark.
void AddSpelledOut(std::string& _words, std::uint32_t _codePoint, bool _withDrawing) noexcept
{
  Add(_words, OPENS);
  if (_codePoint >= LOOSE_BYTE)
  {
    _words += "byte ";
    AddDigits(_words, _codePoint - LOOSE_BYTE, 2);
    Add(_words, CLOSES);
    return;
  }
  if (_withDrawing)
  {
    if (const std::string_view alphabet = WordsOf(AlphabetOf(_codePoint)); !alphabet.empty())
    {
      _words += alphabet;
      _words += ' ';
    }
    const bool isMark = _codePoint == OPENS || _codePoint == CLOSES || _codePoint == 0x201C || _codePoint == 0x201D;
    if (HasDrawing(_codePoint) && !isMark)
    {
      Add(_words, _codePoint);
      _words += ' ';
    }
  }
  _words += "U+";
  AddDigits(_words, _codePoint, 4);
  Add(_words, CLOSES);
}

/// A run of letters, whatever alphabets they are of.
struct Word
{
  std::size_t first = 0;
  std::size_t end = 0;
  Alphabet alphabet = Alphabet::None; // that of most of its letters, and of the first one where two have as many
  bool isMixed = false;
  bool hasOwnLetter = false; // one that is written as itself
  bool tellsItsAlphabet = false;
};

[[nodiscard]] Word WordAt(std::span<const std::uint32_t> _name, std::size_t _first) noexcept
{
  Word word{.first = _first, .end = _first};
  std::array<std::size_t, 4> counts{};
  for (; word.end < _name.size() && AlphabetOf(_name[word.end]) != Alphabet::None; ++word.end)
  {
    ++counts[static_cast<std::size_t>(AlphabetOf(_name[word.end]))];
  }
  const std::size_t most = *std::ranges::max_element(counts);
  word.isMixed = most != word.end - word.first;
  for (const std::uint32_t letter : _name.subspan(word.first, word.end - word.first))
  {
    if (word.alphabet == Alphabet::None && counts[static_cast<std::size_t>(AlphabetOf(letter))] == most)
    {
      word.alphabet = AlphabetOf(letter);
    }
  }
  for (const std::uint32_t letter : _name.subspan(word.first, word.end - word.first))
  {
    const bool isOwn = AlphabetOf(letter) == word.alphabet && IsOwnLetter(letter);
    word.hasOwnLetter = word.hasOwnLetter || isOwn;
    word.tellsItsAlphabet = word.tellsItsAlphabet || (isOwn && TellsItsAlphabet(letter));
  }
  return word;
}

/// What the words around it are read in: the alphabet of the first word that tells its own.
[[nodiscard]] Alphabet MainAlphabetOf(std::span<const std::uint32_t> _name) noexcept
{
  for (std::size_t at = 0; at < _name.size();)
  {
    const Word word = WordAt(_name, at);
    if (word.tellsItsAlphabet)
    {
      return word.alphabet;
    }
    at = std::max(word.end, at + 1);
  }
  return Alphabet::Latin;
}

/// Whether a space there is seen, also where a line ends: one alone, between two words that are short enough.
[[nodiscard]] bool IsSpaceSeen(std::span<const std::uint32_t> _name, std::size_t _at) noexcept
{
  if (_at == 0 || _at + 1 == _name.size() || _name[_at - 1] == '-')
  {
    return false; // a line also breaks after a hyphen
  }
  // What is spelled out, such as ‹U+200B›, takes the room of several letters.
  const auto roomOf = [](std::uint32_t _codePoint) -> std::size_t
  {
    return IsOwnLetter(_codePoint) || (_codePoint > ' ' && _codePoint < 0x7F) || SIGNS.contains(static_cast<char32_t>(_codePoint)) ? 1 : 9;
  };
  std::size_t before = 0;
  for (std::size_t place = _at; place != 0 && _name[place - 1] != ' '; --place)
  {
    before += roomOf(_name[place - 1]);
  }
  std::size_t after = 0;
  for (std::size_t place = _at + 1; place < _name.size() && _name[place] != ' '; ++place)
  {
    after += roomOf(_name[place]);
  }
  return before != 0 && after != 0 && before <= WORD_LETTER_COUNT_MAX && after <= WORD_LETTER_COUNT_MAX;
}

/// A sign that is no letter, written as itself or spelled out.
void AddSign(std::string& _words, std::span<const std::uint32_t> _name, std::size_t _at) noexcept
{
  const std::uint32_t sign = _name[_at];
  if (sign == ' ')
  {
    if (IsSpaceSeen(_name, _at))
    {
      _words += ' ';
    }
    else
    {
      Add(_words, OPENS);
      _words += "space";
      Add(_words, CLOSES);
    }
    return;
  }
  const bool isPlain = (sign > ' ' && sign < 0x7F) || SIGNS.contains(static_cast<char32_t>(sign));
  // Two of ' are drawn like one ", so of these no two stand side by side, and two of ’ are drawn like one ”.
  const std::uint32_t before = _at == 0 ? 0 : _name[_at - 1];
  const bool isSecondQuote = ((sign == '\'' || sign == '"') && (before == '\'' || before == '"')) || (sign == 0x2019 && before == sign);
  if (isPlain && !isSecondQuote)
  {
    Add(_words, sign);
  }
  else
  {
    AddSpelledOut(_words, sign, true);
  }
}

} // namespace

bool HasDrawing(std::uint32_t _codePoint) noexcept
{
  return IsIn(DRAWN, _codePoint);
}

std::string Readable(std::string_view _name) noexcept
{
  std::string words;
  words.reserve(_name.size());
  for (const std::uint32_t codePoint : CodePointsOf(_name))
  {
    if (codePoint == ' ' || HasDrawing(codePoint))
    {
      Add(words, codePoint);
    }
    else
    {
      AddSpelledOut(words, codePoint, false);
    }
  }
  return words;
}

std::string Unmistakable(std::string_view _name) noexcept
{
  const std::vector<std::uint32_t> name = CodePointsOf(_name);
  const Alphabet main = MainAlphabetOf(name);
  std::string words;
  for (std::size_t at = 0; at < name.size();)
  {
    const Word word = WordAt(name, at);
    if (word.end == word.first)
    {
      AddSign(words, name, at);
      ++at;
      continue;
    }
    for (; at < word.end; ++at)
    {
      if (AlphabetOf(name[at]) == word.alphabet && IsOwnLetter(name[at]))
      {
        Add(words, name[at]);
      }
      else
      {
        AddSpelledOut(words, name[at], true);
      }
    }
    if (word.hasOwnLetter && !word.tellsItsAlphabet && word.alphabet != main)
    {
      Add(words, OPENS);
      words += WordsOf(word.alphabet);
      Add(words, CLOSES);
    }
  }
  return words;
}

bool MixesAlphabets(std::string_view _name) noexcept
{
  const std::vector<std::uint32_t> name = CodePointsOf(_name);
  for (std::size_t at = 0; at < name.size();)
  {
    const Word word = WordAt(name, at);
    if (word.end != word.first && word.isMixed)
    {
      return true;
    }
    at = std::max(word.end, at + 1);
  }
  return false;
}

std::string TraceOf(std::string_view _name) noexcept
{
  std::vector<std::uint32_t> kept;
  for (const std::uint32_t codePoint : CodePointsOf(_name))
  {
    std::uint32_t letter = WithoutAccent(codePoint);
    if (const std::uint32_t first = FirstOfItsRow(letter); first != 0)
    {
      letter = first;
    }
    const bool isDigit = letter >= '0' && letter <= '9';
    if (AlphabetOf(letter) == Alphabet::None && !isDigit && letter != '|' && (letter < 0x80 || HasDrawing(letter) || letter < 0x590))
    {
      continue; // a sign, an accent by itself or a space
    }
    if (letter >= 0x2000 && letter < 0x2070)
    {
      continue; // spaces, joiners and marks that nobody sees
    }
    if (letter == '0')
    {
      letter = 'o';
    }
    else if (letter == '1' || letter == '|' || letter == 'I' || letter == 'i')
    {
      letter = 'l';
    }
    else if ((letter >= 'A' && letter <= 'Z') || (letter >= 0x410 && letter <= 0x42F))
    {
      letter += 0x20;
    }
    // Two letters that are read as one.
    if (!kept.empty() && letter == 'n' && kept.back() == 'r')
    {
      kept.back() = 'm';
    }
    else if (!kept.empty() && letter == 'v' && kept.back() == 'v')
    {
      kept.back() = 'w';
    }
    else
    {
      kept.push_back(letter);
    }
  }
  std::string trace;
  for (const std::uint32_t letter : kept)
  {
    if (letter < LOOSE_BYTE)
    {
      Add(trace, letter);
    }
  }
  return trace;
}

std::size_t PageOf(std::string_view _written, std::size_t _letterCountMax) noexcept
{
  std::size_t cut = 0;
  std::size_t offset = 0;
  bool isSpelledOut = false;
  for (std::size_t count = 0; offset < _written.size(); ++count)
  {
    if (count >= _letterCountMax && (cut != 0 || !isSpelledOut))
    {
      return cut != 0 ? cut : offset;
    }
    const Drawing::CodePoint next = Drawing::CodePointAt(_written, offset);
    offset += std::max(next.byteCount, 1u);
    isSpelledOut = next.value == OPENS || (isSpelledOut && next.value != CLOSES);
    if (!isSpelledOut && (next.value == CLOSES || next.value == ' ' || next.value == '\n'))
    {
      cut = offset;
    }
  }
  return _written.size();
}

} // namespace Neuron::Views
