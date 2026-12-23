// Drawing/FontFile.h
//
// Reads the letters of a font out of its file: the TrueType outlines and the measures of OpenType 1.9, and nothing that
// Drawing does not use. There are no hints, no kerning, no ligatures and no variations (ADR-132). Every number in the
// file is held to the file's size and to the bounds below before it is used, so a damaged file is refused.
#pragma once

#include "Drawing/FontSet.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>

namespace Neuron::Drawing
{

inline constexpr std::size_t FONT_FILE_BYTES_MAX = std::size_t{16} * 1024 * 1024;
/// All the letters of one file together. The largest of the fonts that were tried has 120,000.
inline constexpr std::size_t FACE_SEGMENT_COUNT_MAX = std::size_t{1024} * 1024;
/// A letter that is put together from others has no more parts than this.
inline constexpr std::size_t GLYPH_PART_COUNT_MAX = 16;

enum class FontFault : std::uint32_t
{
  None = 0,
  NotAFont,    // it does not begin as a font with TrueType outlines does
  Missing,     // a table that is needed is not there
  Truncated,   // something is said to be where the file has already ended
  Malformed,   // a value that no font can have
  Unsupported, // allowed in a font, and not read here: a part that is scaled, turned or itself put together
  TooLarge
};

/// What a face is asked for by. The caller says it, since files disagree with their own names about their weight.
struct FaceKind
{
  FontFamily family = FontFamily::Standard;
  std::uint32_t weight = 400;
  FontSlant slant = FontSlant::Upright;
};

/// A face with every code point of the file. FontSet::Make still has to check it, as it checks any other.
[[nodiscard]] std::expected<Face, FontFault> ReadFontFile(std::span<const std::uint8_t> _file, const FaceKind& _kind) noexcept;

} // namespace Neuron::Drawing
