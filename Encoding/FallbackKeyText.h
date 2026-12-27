// Encoding/FallbackKeyText.h
//
// How the fallback key stands on paper (ADR-158): eight numbered lines of twelve signs. A line holds six of the key's
// 48 bytes (ADR-031) and checks itself, its place among the eight, and that it is a line of a fallback key. So a slip
// of the pen is found on the line where it is, and a recovery number (Encoding/RecoveryNumbers.h) that is typed where
// the fallback key is asked for is told by its name.
//
// What is written and read here is a secret. Nothing here keeps it: the caller hands in where it goes and wipes that.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace Neuron::Encoding
{

inline constexpr std::size_t FALLBACK_KEY_BYTES = 48;
inline constexpr std::size_t FALLBACK_LINE_COUNT = 8;
inline constexpr std::size_t FALLBACK_LINE_BYTES = 6;
/// Ten signs with the bytes and two bits that are zero, and two signs that check.
inline constexpr std::size_t FALLBACK_LINE_SIGNS = 12;
/// As written: three groups of four signs with a space between.
inline constexpr std::size_t FALLBACK_LINE_TEXT_BYTES = 14;
/// More than this is no line, whatever it holds.
inline constexpr std::size_t FALLBACK_LINE_TYPED_BYTES_MAX = 64;

static_assert(FALLBACK_LINE_COUNT * FALLBACK_LINE_BYTES == FALLBACK_KEY_BYTES);

/// Line `_line`, counted from zero, of a key of which these are the six bytes in that place. The signs are those of the
/// recovery numbers: the digits and the capitals without I, L, O and U.
void WriteFallbackKeyLine(std::span<const std::uint8_t, FALLBACK_LINE_BYTES> _bytes, std::size_t _line,
                          std::span<char, FALLBACK_LINE_TEXT_BYTES> _outText) noexcept;

enum class FallbackLineVerdict : std::uint8_t
{
  Good = 0,
  /// A sign that is none, or not twelve of them.
  NotALine = 1,
  /// Twelve signs that don't fit each other: one or two of them are wrong, or more.
  Slip = 2,
  /// A line of a fallback key, but another of the eight: `FallbackLineRead::line` says which.
  OtherLine = 3,
  /// A recovery number, which is no secret and no part of a fallback key.
  RecoveryNumber = 4,
};

struct FallbackLineRead
{
  FallbackLineVerdict verdict = FallbackLineVerdict::NotALine;
  /// With OtherLine, the line that it is, counted from zero. Otherwise the line that was asked for.
  std::size_t line = 0;
};

/// Reads what a person typed for line `_line`. Capitals don't matter, an I or L is read as 1 and an O as 0, and spaces
/// and dashes are passed over. Any one or two wrong signs are never taken for the line, so two signs that changed
/// places are not either. One wrong sign is always a Slip. Two can look like another of the eight lines, which is
/// refused as well. `_outBytes` holds the six bytes only with Good, and zeros otherwise.
[[nodiscard]] FallbackLineRead ReadFallbackKeyLine(std::string_view _text, std::size_t _line,
                                                   std::span<std::uint8_t, FALLBACK_LINE_BYTES> _outBytes) noexcept;

} // namespace Neuron::Encoding
