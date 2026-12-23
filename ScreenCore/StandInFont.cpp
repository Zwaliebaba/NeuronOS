// ScreenCore/StandInFont.cpp
#include "pch.h"
#include "ScreenCore/StandInFont.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::ScreenCore
{
namespace
{

using Drawing::Contour;
using Drawing::Point;
using Drawing::Segment;
using Drawing::SegmentKind;

/// Strokes are written on a grid of a hundred to the em, and the outlines have ten design units to each of its lines. A
/// capital reaches from 0 to 70, a small letter to 50, and a tail to -20.
constexpr std::int32_t UNITS_PER_LINE = 10;
constexpr std::int32_t UNITS_PER_EM = 100 * UNITS_PER_LINE;

/// How a letter is drawn, as a path is written in many programs: `M x y` puts the pen down, `L x y` draws a line,
/// `Q x y x y` draws a quarter of an ellipse to the second point, with the first for its corner, and `D x y` makes a dot.
struct Strokes
{
  char32_t codePoint;
  std::int32_t advance;
  std::string_view path;
};

constexpr std::array LETTERS{
  Strokes{U' ', 26, ""},
  Strokes{U'!', 24, "M 12 66 L 12 24 D 12 5"},
  Strokes{U'"', 32, "M 10 66 L 10 52 M 22 66 L 22 52"},
  Strokes{U'#', 62, "M 20 4 L 28 66 M 36 4 L 44 66 M 10 46 L 56 46 M 6 24 L 52 24"},
  Strokes{U'$', 58, "M 50 54 Q 43 64 29 64 Q 10 64 10 50 Q 10 38 29 35 Q 50 32 50 19 Q 50 6 29 6 Q 14 6 8 16 M 29 74 L 29 -4"},
  Strokes{U'%', 80,
          "M 21 66 Q 9 66 9 52 Q 9 38 21 38 Q 33 38 33 52 Q 33 66 21 66 M 59 32 Q 47 32 47 18 Q 47 4 59 4 Q 71 4 71 18 Q 71 32 59 32 "
          "M 60 66 L 20 4"},
  Strokes{U'&', 66, "M 58 4 L 19 47 Q 12 56 17 62 Q 20 66 28 66 Q 41 66 41 54 Q 41 43 24 36 Q 8 30 8 19 Q 8 4 26 4 Q 48 4 55 30"},
  Strokes{U'\'', 20, "M 10 66 L 10 52"},
  Strokes{U'(', 32, "M 24 74 Q 9 62 9 29 Q 9 -4 24 -16"},
  Strokes{U')', 32, "M 8 74 Q 23 62 23 29 Q 23 -4 8 -16"},
  Strokes{U'*', 44, "M 22 66 L 22 38 M 10 59 L 34 45 M 34 59 L 10 45"},
  Strokes{U'+', 56, "M 8 30 L 48 30 M 28 10 L 28 50"},
  Strokes{U',', 24, "M 13 5 L 8 -8"},
  Strokes{U'-', 38, "M 8 26 L 30 26"},
  Strokes{U'.', 24, "D 12 5"},
  Strokes{U'/', 42, "M 6 -6 L 36 72"},
  Strokes{U'0', 56, "M 28 66 Q 9 66 9 35 Q 9 4 28 4 Q 47 4 47 35 Q 47 66 28 66"},
  Strokes{U'1', 56, "M 13 54 L 30 66 L 30 4 M 14 4 L 46 4"},
  Strokes{U'2', 56, "M 9 51 Q 10 66 27 66 Q 45 66 45 49 Q 45 39 35 30 L 9 4 L 48 4"},
  Strokes{U'3', 56, "M 10 56 Q 15 66 28 66 Q 45 66 45 51 Q 45 36 26 36 M 26 36 Q 47 36 47 20 Q 47 4 28 4 Q 13 4 8 15"},
  Strokes{U'4', 56, "M 37 4 L 37 66 L 7 20 L 50 20"},
  Strokes{U'5', 56, "M 45 66 L 14 66 L 12 37 Q 18 43 28 43 Q 47 43 47 24 Q 47 4 28 4 Q 13 4 8 14"},
  Strokes{U'6', 56, "M 43 61 Q 38 66 31 66 Q 9 66 9 26 M 28 42 Q 9 42 9 23 Q 9 4 28 4 Q 47 4 47 23 Q 47 42 28 42"},
  Strokes{U'7', 56, "M 8 66 L 48 66 L 22 4"},
  Strokes{U'8', 56, "M 28 66 Q 12 66 12 51 Q 12 36 28 36 Q 44 36 44 51 Q 44 66 28 66 M 28 36 Q 8 36 8 20 Q 8 4 28 4 Q 48 4 48 20 Q 48 36 28 36"},
  Strokes{U'9', 56, "M 13 9 Q 18 4 25 4 Q 47 4 47 44 M 28 28 Q 47 28 47 47 Q 47 66 28 66 Q 9 66 9 47 Q 9 28 28 28"},
  Strokes{U':', 24, "D 12 5 D 12 41"},
  Strokes{U';', 24, "M 13 5 L 8 -8 D 12 41"},
  Strokes{U'<', 56, "M 46 50 L 10 30 L 46 10"},
  Strokes{U'=', 56, "M 8 39 L 48 39 M 8 21 L 48 21"},
  Strokes{U'>', 56, "M 10 50 L 46 30 L 10 10"},
  Strokes{U'?', 48, "M 8 54 Q 10 66 24 66 Q 40 66 40 51 Q 40 42 31 36 Q 24 31 24 22 D 24 5"},
  Strokes{U'@', 90,
          "M 45 47 Q 31 47 31 32 Q 31 17 45 17 Q 59 17 59 32 Q 59 47 45 47 M 59 47 L 59 26 Q 59 17 68 17 Q 81 17 81 36 Q 81 66 45 66 "
          "Q 9 66 9 29 Q 9 -8 45 -8 Q 59 -8 68 -2"},
  Strokes{U'A', 66, "M 6 4 L 33 66 L 60 4 M 15 24 L 51 24"},
  Strokes{U'B', 62, "M 11 4 L 11 66 L 34 66 Q 50 66 50 51 Q 50 36 34 36 L 11 36 M 34 36 Q 54 36 54 20 Q 54 4 34 4 L 11 4"},
  Strokes{U'C', 66, "M 59 54 Q 52 66 37 66 Q 9 66 9 35 Q 9 4 37 4 Q 52 4 59 16"},
  Strokes{U'D', 68, "M 11 4 L 11 66 L 30 66 Q 59 66 59 35 Q 59 4 30 4 L 11 4"},
  Strokes{U'E', 56, "M 49 66 L 11 66 L 11 4 L 49 4 M 11 36 L 45 36"},
  Strokes{U'F', 53, "M 48 66 L 11 66 L 11 4 M 11 35 L 43 35"},
  Strokes{U'G', 70, "M 59 54 Q 52 66 37 66 Q 9 66 9 35 Q 9 4 37 4 Q 54 4 60 13 L 60 33 L 40 33"},
  Strokes{U'H', 70, "M 11 4 L 11 66 M 59 4 L 59 66 M 11 36 L 59 36"},
  Strokes{U'I', 36, "M 18 4 L 18 66 M 8 66 L 28 66 M 8 4 L 28 4"},
  Strokes{U'J', 48, "M 38 66 L 38 21 Q 38 4 22 4 Q 8 4 7 18"},
  Strokes{U'K', 62, "M 11 4 L 11 66 M 55 66 L 11 26 M 25 39 L 57 4"},
  Strokes{U'L', 53, "M 11 66 L 11 4 L 48 4"},
  Strokes{U'M', 82, "M 11 4 L 11 66 L 41 20 L 71 66 L 71 4"},
  Strokes{U'N', 72, "M 11 4 L 11 66 L 61 4 L 61 66"},
  Strokes{U'O', 74, "M 37 66 Q 9 66 9 35 Q 9 4 37 4 Q 65 4 65 35 Q 65 66 37 66"},
  Strokes{U'P', 60, "M 11 4 L 11 66 L 34 66 Q 53 66 53 48 Q 53 30 34 30 L 11 30"},
  Strokes{U'Q', 74, "M 37 66 Q 9 66 9 35 Q 9 4 37 4 Q 65 4 65 35 Q 65 66 37 66 M 44 20 L 64 0"},
  Strokes{U'R', 63, "M 11 4 L 11 66 L 34 66 Q 53 66 53 48 Q 53 30 34 30 L 11 30 M 33 30 L 56 4"},
  Strokes{U'S', 58, "M 50 55 Q 44 66 29 66 Q 10 66 10 51 Q 10 38 29 36 Q 50 33 50 19 Q 50 4 29 4 Q 13 4 7 16"},
  Strokes{U'T', 58, "M 5 66 L 53 66 M 29 66 L 29 4"},
  Strokes{U'U', 70, "M 11 66 L 11 28 Q 11 4 35 4 Q 59 4 59 28 L 59 66"},
  Strokes{U'V', 64, "M 6 66 L 32 4 L 58 66"},
  Strokes{U'W', 92, "M 6 66 L 25 4 L 46 60 L 67 4 L 86 66"},
  Strokes{U'X', 62, "M 7 4 L 55 66 M 7 66 L 55 4"},
  Strokes{U'Y', 60, "M 5 66 L 30 34 L 55 66 M 30 34 L 30 4"},
  Strokes{U'Z', 60, "M 8 66 L 52 66 L 8 4 L 52 4"},
  Strokes{U'[', 32, "M 24 74 L 11 74 L 11 -14 L 24 -14"},
  Strokes{U'\\', 42, "M 6 72 L 36 -6"},
  Strokes{U']', 32, "M 8 74 L 21 74 L 21 -14 L 8 -14"},
  Strokes{U'^', 50, "M 10 42 L 25 66 L 40 42"},
  Strokes{U'_', 50, "M 2 -10 L 48 -10"},
  Strokes{U'`', 30, "M 9 66 L 19 56"},
  Strokes{U'a', 55, "M 44 46 L 44 4 M 44 25 Q 44 46 27 46 Q 9 46 9 25 Q 9 4 27 4 Q 44 4 44 25"},
  Strokes{U'b', 56, "M 11 66 L 11 4 M 11 25 Q 11 46 29 46 Q 47 46 47 25 Q 47 4 29 4 Q 11 4 11 25"},
  Strokes{U'c', 49, "M 43 37 Q 38 46 27 46 Q 9 46 9 25 Q 9 4 27 4 Q 38 4 43 13"},
  Strokes{U'd', 56, "M 45 66 L 45 4 M 45 25 Q 45 46 27 46 Q 9 46 9 25 Q 9 4 27 4 Q 45 4 45 25"},
  Strokes{U'e', 54, "M 9 25 L 45 25 Q 45 46 27 46 Q 9 46 9 25 Q 9 4 28 4 Q 39 4 44 12"},
  Strokes{U'f', 34, "M 32 66 Q 15 66 15 51 L 15 4 M 5 46 L 29 46"},
  Strokes{U'g', 56, "M 45 46 L 45 2 Q 45 -16 27 -16 Q 16 -16 11 -9 M 45 25 Q 45 46 27 46 Q 9 46 9 25 Q 9 4 27 4 Q 45 4 45 25"},
  Strokes{U'h', 54, "M 11 66 L 11 4 M 11 28 Q 11 46 27 46 Q 43 46 43 28 L 43 4"},
  Strokes{U'i', 22, "M 11 46 L 11 4 D 11 64"},
  Strokes{U'j', 24, "M 13 46 L 13 -4 Q 13 -16 2 -16 D 13 64"},
  Strokes{U'k', 49, "M 11 66 L 11 4 M 41 46 L 11 18 M 21 28 L 44 4"},
  Strokes{U'l', 27, "M 11 66 L 11 14 Q 11 4 21 4"},
  Strokes{U'm', 82, "M 11 46 L 11 4 M 11 29 Q 11 46 26 46 Q 41 46 41 29 L 41 4 M 41 29 Q 41 46 56 46 Q 71 46 71 29 L 71 4"},
  Strokes{U'n', 54, "M 11 46 L 11 4 M 11 28 Q 11 46 27 46 Q 43 46 43 28 L 43 4"},
  Strokes{U'o', 56, "M 28 46 Q 9 46 9 25 Q 9 4 28 4 Q 47 4 47 25 Q 47 46 28 46"},
  Strokes{U'p', 56, "M 11 46 L 11 -16 M 11 25 Q 11 46 29 46 Q 47 46 47 25 Q 47 4 29 4 Q 11 4 11 25"},
  Strokes{U'q', 56, "M 45 46 L 45 -16 M 45 25 Q 45 46 27 46 Q 9 46 9 25 Q 9 4 27 4 Q 45 4 45 25"},
  Strokes{U'r', 35, "M 11 46 L 11 4 M 11 26 Q 11 46 27 46 L 31 46"},
  Strokes{U's', 47, "M 39 38 Q 34 46 23 46 Q 9 46 9 36 Q 9 27 23 25 Q 40 23 40 14 Q 40 4 23 4 Q 12 4 7 12"},
  Strokes{U't', 34, "M 15 60 L 15 17 Q 15 4 27 4 L 30 4 M 5 46 L 28 46"},
  Strokes{U'u', 54, "M 11 46 L 11 22 Q 11 4 27 4 Q 43 4 43 22 M 43 46 L 43 4"},
  Strokes{U'v', 48, "M 5 46 L 24 4 L 43 46"},
  Strokes{U'w', 74, "M 5 46 L 20 4 L 37 44 L 54 4 L 69 46"},
  Strokes{U'x', 48, "M 6 4 L 42 46 M 6 46 L 42 4"},
  Strokes{U'y', 48, "M 5 46 L 25 4 M 43 46 L 23 -6 Q 19 -16 8 -16"},
  Strokes{U'z', 46, "M 7 46 L 39 46 L 7 4 L 39 4"},
  Strokes{U'{', 34, "M 26 74 Q 16 74 16 64 L 16 39 Q 16 29 7 29 Q 16 29 16 19 L 16 -4 Q 16 -14 26 -14"},
  Strokes{U'|', 24, "M 12 74 L 12 -14"},
  Strokes{U'}', 34, "M 8 74 Q 18 74 18 64 L 18 39 Q 18 29 27 29 Q 18 29 18 19 L 18 -4 Q 18 -14 8 -14"},
  Strokes{U'~', 56, "M 8 26 Q 8 35 18 35 L 38 25 Q 48 25 48 34"},
  Strokes{U'\u00A1', 24, "M 12 46 L 12 -14 D 12 64"},
  Strokes{U'\u00B0', 36, "M 18 68 Q 8 68 8 58 Q 8 48 18 48 Q 28 48 28 58 Q 28 68 18 68"},
  Strokes{U'\u00B7', 24, "D 12 26"},
  Strokes{U'\u00BF', 48, "M 40 -4 Q 38 -16 24 -16 Q 8 -16 8 -1 Q 8 8 17 14 Q 24 19 24 28 D 24 45"},
  Strokes{U'\u00C6', 88, "M 6 4 L 40 66 L 80 66 M 44 66 L 44 4 L 81 4 M 44 36 L 76 36 M 17 24 L 44 24"},
  Strokes{U'\u00D7', 50, "M 10 15 L 40 45 M 10 45 L 40 15"},
  Strokes{U'\u00D8', 74, "M 37 66 Q 9 66 9 35 Q 9 4 37 4 Q 65 4 65 35 Q 65 66 37 66 M 14 2 L 60 68"},
  Strokes{U'\u00DF', 56, "M 11 4 L 11 48 Q 11 66 28 66 Q 44 66 44 52 Q 44 40 28 38 Q 48 36 48 20 Q 48 4 28 4 L 24 4"},
  Strokes{U'\u00E6', 86, "M 41 25 L 77 25 Q 77 46 59 46 Q 41 46 41 25 Q 41 4 60 4 Q 71 4 76 12 M 41 25 Q 41 46 25 46 Q 9 46 9 25 Q 9 4 25 4 Q 41 4 41 25"},
  Strokes{U'\u00F8', 56, "M 28 46 Q 9 46 9 25 Q 9 4 28 4 Q 47 4 47 25 Q 47 46 28 46 M 10 0 L 46 50"},
  Strokes{U'\u0131', 22, "M 11 46 L 11 4"},
  Strokes{U'\u0152', 96, "M 86 66 L 37 66 Q 9 66 9 35 Q 9 4 37 4 L 87 4 M 52 66 L 52 4 M 52 36 L 82 36"},
  Strokes{U'\u0153', 90, "M 45 25 L 81 25 Q 81 46 63 46 Q 45 46 45 25 Q 45 4 64 4 Q 75 4 80 12 M 27 46 Q 9 46 9 25 Q 9 4 27 4 Q 45 4 45 25 Q 45 46 27 46"},
  Strokes{U'\u2013', 50, "M 6 26 L 44 26"},
  Strokes{U'\u2014', 88, "M 6 26 L 82 26"},
  Strokes{U'\u2018', 22, "M 13 67 L 8 54"},
  Strokes{U'\u2019', 22, "M 13 67 L 8 54"},
  Strokes{U'\u201C', 36, "M 13 67 L 8 54 M 27 67 L 22 54"},
  Strokes{U'\u201D', 36, "M 13 67 L 8 54 M 27 67 L 22 54"},
  Strokes{U'\u2022', 34, "M 14 28 L 20 28 M 14 25 L 20 25 M 14 31 L 20 31"},
  Strokes{U'\u2026', 72, "D 12 5 D 36 5 D 60 5"},
  Strokes{U'\u20AC', 62, "M 55 55 Q 49 66 37 66 Q 15 66 15 35 Q 15 4 37 4 Q 49 4 55 15 M 5 42 L 42 42 M 5 28 L 40 28"},
  Strokes{U'\u2190', 70, "M 60 28 L 10 28 M 28 46 L 10 28 L 28 10"},
  Strokes{U'\u2192', 70, "M 10 28 L 60 28 M 42 46 L 60 28 L 42 10"},
  Strokes{U'\u2713', 60, "M 9 28 L 23 10 L 51 56"},
};

/// The mark that goes over a letter, or under it, written for a small letter whose middle is at 0.
struct Mark
{
  char kind;
  std::string_view path;
};
constexpr std::array MARKS{
  Mark{'`', "M -7 67 L 4 57"},          Mark{'\'', "M 7 67 L -4 57"},
  Mark{'^', "M -10 57 L 0 67 L 10 57"}, Mark{':', "D -9 63 D 9 63"},
  Mark{'~', "M -12 59 L -4 65 L 4 59 L 12 65"},
  Mark{'o', "M 0 71 Q -7 71 -7 64 Q -7 57 0 57 Q 7 57 7 64 Q 7 71 0 71"},
  Mark{',', "M 0 4 L 0 -4 Q 8 -4 8 -10 Q 8 -17 -4 -16"},
};
/// How much higher the mark of a capital is.
constexpr std::int32_t CAPITAL_LINES = 18;

struct Marked
{
  char32_t codePoint;
  char32_t letter;
  char mark;
};
constexpr std::array MARKED_LETTERS{
  Marked{U'\u00C0', U'A', '`'},  Marked{U'\u00C1', U'A', '\''}, Marked{U'\u00C2', U'A', '^'},       Marked{U'\u00C3', U'A', '~'},
  Marked{U'\u00C4', U'A', ':'},  Marked{U'\u00C5', U'A', 'o'},  Marked{U'\u00C7', U'C', ','},       Marked{U'\u00C8', U'E', '`'},
  Marked{U'\u00C9', U'E', '\''}, Marked{U'\u00CA', U'E', '^'},  Marked{U'\u00CB', U'E', ':'},       Marked{U'\u00CC', U'I', '`'},
  Marked{U'\u00CD', U'I', '\''}, Marked{U'\u00CE', U'I', '^'},  Marked{U'\u00CF', U'I', ':'},       Marked{U'\u00D1', U'N', '~'},
  Marked{U'\u00D2', U'O', '`'},  Marked{U'\u00D3', U'O', '\''}, Marked{U'\u00D4', U'O', '^'},       Marked{U'\u00D5', U'O', '~'},
  Marked{U'\u00D6', U'O', ':'},  Marked{U'\u00D9', U'U', '`'},  Marked{U'\u00DA', U'U', '\''},      Marked{U'\u00DB', U'U', '^'},
  Marked{U'\u00DC', U'U', ':'},  Marked{U'\u00DD', U'Y', '\''}, Marked{U'\u00E0', U'a', '`'},       Marked{U'\u00E1', U'a', '\''},
  Marked{U'\u00E2', U'a', '^'},  Marked{U'\u00E3', U'a', '~'},  Marked{U'\u00E4', U'a', ':'},       Marked{U'\u00E5', U'a', 'o'},
  Marked{U'\u00E7', U'c', ','},  Marked{U'\u00E8', U'e', '`'},  Marked{U'\u00E9', U'e', '\''},      Marked{U'\u00EA', U'e', '^'},
  Marked{U'\u00EB', U'e', ':'},  Marked{U'\u00EC', U'\u0131', '`'}, Marked{U'\u00ED', U'\u0131', '\''}, Marked{U'\u00EE', U'\u0131', '^'},
  Marked{U'\u00EF', U'\u0131', ':'}, Marked{U'\u00F1', U'n', '~'}, Marked{U'\u00F2', U'o', '`'},     Marked{U'\u00F3', U'o', '\''},
  Marked{U'\u00F4', U'o', '^'},  Marked{U'\u00F5', U'o', '~'},  Marked{U'\u00F6', U'o', ':'},       Marked{U'\u00F9', U'u', '`'},
  Marked{U'\u00FA', U'u', '\''}, Marked{U'\u00FB', U'u', '^'},  Marked{U'\u00FC', U'u', ':'},       Marked{U'\u00FD', U'y', '\''},
  Marked{U'\u00FF', U'y', ':'},
};

/// The sines of 0, 15, 30, 45, 60, 75 and 90 degrees, in thousandths: a quarter of an ellipse in six lines.
constexpr std::array<std::int32_t, 7> SINES{0, 259, 500, 707, 866, 966, 1000};

/// A pen with a round tip, which leaves an outline behind it. Every contour runs clockwise as it is seen, so that what
/// overlaps is filled once.
class Pen
{
public:
  Pen(std::int32_t _halfWidth, Point _offset) noexcept
    : m_halfWidth(_halfWidth),
      m_offset(_offset)
  {
  }

  void Draw(std::string_view _path) noexcept
  {
    while (const char command = TakeCommand(_path))
    {
      const Point first = TakePoint(_path);
      switch (command)
      {
      case 'M':
        m_at = first;
        m_isDown = false;
        break;
      case 'L':
        LineTo(first);
        break;
      case 'Q':
        QuarterTo(first, TakePoint(_path));
        break;
      default:
        Dot(first, m_halfWidth + m_halfWidth / 4);
        break;
      }
    }
  }

  [[nodiscard]] Drawing::Path Take() noexcept
  {
    return std::move(m_outline);
  }

private:
  [[nodiscard]] static char TakeCommand(std::string_view& _path) noexcept
  {
    _path.remove_prefix(std::min(_path.find_first_not_of(' '), _path.size()));
    if (_path.empty())
    {
      return '\0';
    }
    const char command = _path.front();
    _path.remove_prefix(1);
    return command;
  }

  [[nodiscard]] static std::int32_t TakeNumber(std::string_view& _path) noexcept
  {
    _path.remove_prefix(std::min(_path.find_first_not_of(' '), _path.size()));
    const bool isNegative = _path.starts_with('-');
    _path.remove_prefix(isNegative ? 1 : 0);
    std::int32_t number = 0;
    while (!_path.empty() && _path.front() >= '0' && _path.front() <= '9')
    {
      number = number * 10 + (_path.front() - '0');
      _path.remove_prefix(1);
    }
    return (isNegative ? -number : number) * UNITS_PER_LINE;
  }

  [[nodiscard]] Point TakePoint(std::string_view& _path) const noexcept
  {
    const std::int32_t x = TakeNumber(_path);
    return {.x = x + m_offset.x, .y = TakeNumber(_path) + m_offset.y};
  }

  void LineTo(Point _end) noexcept
  {
    if (!m_isDown)
    {
      Dot(m_at, m_halfWidth);
      m_isDown = true;
    }
    const std::int64_t across = _end.x - m_at.x;
    const std::int64_t up = _end.y - m_at.y;
    const std::int64_t length = RootOf(across * across + up * up);
    if (length != 0)
    {
      // A quarter turn from the way the line goes, half as long as the pen is wide.
      const auto sideX = static_cast<std::int32_t>(-up * m_halfWidth / length);
      const auto sideY = static_cast<std::int32_t>(across * m_halfWidth / length);
      const auto line = [](std::int32_t _x, std::int32_t _y)
      { return Segment{.kind = SegmentKind::Line, .first = {}, .second = {}, .end = {.x = _x, .y = _y}}; };
      m_outline.push_back({.start = {.x = m_at.x + sideX, .y = m_at.y + sideY},
                           .isClosed = true,
                           .segments = {line(_end.x + sideX, _end.y + sideY), line(_end.x - sideX, _end.y - sideY),
                                        line(m_at.x - sideX, m_at.y - sideY)}});
    }
    Dot(_end, m_halfWidth);
    m_at = _end;
  }

  void QuarterTo(Point _corner, Point _end) noexcept
  {
    const Point start = m_at;
    for (std::size_t step = 1; step < SINES.size(); ++step)
    {
      const std::int32_t fromStart = SINES.back() - SINES[step];
      const std::int32_t fromEnd = SINES.back() - SINES[SINES.size() - 1 - step];
      LineTo({.x = _corner.x + ((start.x - _corner.x) * fromStart + (_end.x - _corner.x) * fromEnd) / SINES.back(),
              .y = _corner.y + ((start.y - _corner.y) * fromStart + (_end.y - _corner.y) * fromEnd) / SINES.back()});
    }
  }

  void Dot(Point _middle, std::int32_t _radius) noexcept
  {
    const auto curve = [](Point _towards, Point _to)
    { return Segment{.kind = SegmentKind::Quadratic, .first = _towards, .second = {}, .end = _to}; };
    // Eight bends make it round where four would make it square.
    const std::int32_t slant = _radius * 707 / 1000;
    const std::int32_t reach = _radius * 414 / 1000;
    const auto at = [_middle](std::int32_t _x, std::int32_t _y) { return Point{.x = _middle.x + _x, .y = _middle.y + _y}; };
    m_outline.push_back({.start = at(0, _radius),
                         .isClosed = true,
                         .segments = {curve(at(reach, _radius), at(slant, slant)), curve(at(_radius, reach), at(_radius, 0)),
                                      curve(at(_radius, -reach), at(slant, -slant)), curve(at(reach, -_radius), at(0, -_radius)),
                                      curve(at(-reach, -_radius), at(-slant, -slant)), curve(at(-_radius, -reach), at(-_radius, 0)),
                                      curve(at(-_radius, reach), at(-slant, slant)), curve(at(-reach, _radius), at(0, _radius))}});
  }

  /// The whole part of a square root.
  [[nodiscard]] static std::int64_t RootOf(std::int64_t _square) noexcept
  {
    std::int64_t root = 0;
    for (std::int64_t bit = std::int64_t{1} << 20u; bit != 0; bit /= 2)
    {
      if ((root + bit) * (root + bit) <= _square)
      {
        root += bit;
      }
    }
    return root;
  }

  std::int32_t m_halfWidth;
  Point m_offset;
  Drawing::Path m_outline;
  Point m_at;
  bool m_isDown = false;
};

[[nodiscard]] Drawing::Face MakeFace(std::uint32_t _weight, std::int32_t _halfWidth) noexcept
{
  Drawing::Face face{.family = Drawing::FontFamily::Standard,
                     .weight = _weight,
                     .slant = Drawing::FontSlant::Upright,
                     .unitsPerEm = UNITS_PER_EM,
                     .ascent = 920,
                     .descent = 230,
                     .lineGap = 60,
                     .underlineTop = 80,
                     .strikeTop = 290,
                     .lineThickness = 2 * _halfWidth,
                     .glyphs = {}};
  const auto add = [&face](char32_t _codePoint, std::int32_t _advance, Pen& _pen)
  {
    face.glyphs.push_back(
      {.codePoint = static_cast<std::uint32_t>(_codePoint), .advance = _advance * UNITS_PER_LINE, .outline = _pen.Take()});
  };
  Pen missing(_halfWidth / 2, {});
  missing.Draw("M 8 4 L 8 66 L 42 66 L 42 4 L 8 4");
  add(0, 50, missing);
  for (const Strokes& letter : LETTERS)
  {
    Pen pen(_halfWidth, {});
    pen.Draw(letter.path);
    add(letter.codePoint, letter.advance, pen);
  }
  for (const Marked& marked : MARKED_LETTERS)
  {
    const auto letter = std::ranges::find(LETTERS, marked.letter, &Strokes::codePoint);
    const auto mark = std::ranges::find(MARKS, marked.mark, &Mark::kind);
    if (letter == LETTERS.end() || mark == MARKS.end())
    {
      continue; // the tables above name none that is missing, which a test holds them to
    }
    const bool isRaised = marked.letter < U'a' && marked.mark != ',';
    Pen pen(_halfWidth, {});
    pen.Draw(letter->path);
    Pen marking(_halfWidth, {.x = letter->advance * UNITS_PER_LINE / 2, .y = isRaised ? CAPITAL_LINES * UNITS_PER_LINE : 0});
    marking.Draw(mark->path);
    face.glyphs.push_back({.codePoint = static_cast<std::uint32_t>(marked.codePoint),
                           .advance = letter->advance * UNITS_PER_LINE,
                           .outline = pen.Take()});
    std::ranges::move(marking.Take(), std::back_inserter(face.glyphs.back().outline));
  }
  std::ranges::sort(face.glyphs, {}, &Drawing::Glyph::codePoint);
  return face;
}

} // namespace

Drawing::FontSet MakeStandInFonts() noexcept
{
  auto fonts = Drawing::FontSet::Make({MakeFace(400, 37), MakeFace(700, 58)});
  if (!fonts)
  {
    std::abort(); // the tables are part of the program, and a test draws with every letter of them
  }
  return *std::move(fonts);
}

} // namespace Neuron::ScreenCore
