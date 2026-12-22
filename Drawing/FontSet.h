// Drawing/FontSet.h
//
// The fonts text is drawn with, as data: outlines and measures, whatever file they came from. A list asks for a family,
// a weight and a slant, and the host's set decides what it gets (ADR-121). There is no font in this tree yet.
#pragma once

#include "Drawing/DrawList.h"
#include "Drawing/Geometry.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace Neuron::Drawing
{

inline constexpr std::size_t FACE_COUNT_MAX = 256;
inline constexpr std::size_t GLYPH_COUNT_MAX = 65536;
inline constexpr std::size_t GLYPH_SEGMENT_COUNT_MAX = 1024;
inline constexpr std::int32_t DESIGN_UNITS_PER_EM_MIN = 16;
inline constexpr std::int32_t DESIGN_UNITS_PER_EM_MAX = 16384;
/// No measure and no point of an outline is further from zero than this many times the em.
inline constexpr std::int32_t DESIGN_EMS_MAX = 4;

/// The shape of one code point, in design units from the left end of the baseline. Y grows **upwards** here, as it does
/// in every font, and all contours are closed.
struct Glyph
{
  std::uint32_t codePoint = 0;
  std::int32_t advance = 0; // to where the next one begins
  Path outline;
};

struct Face
{
  FontFamily family = FontFamily::Standard;
  std::uint32_t weight = 400;
  FontSlant slant = FontSlant::Upright;
  std::int32_t unitsPerEm = 1000;
  std::int32_t ascent = 0;       // above the baseline
  std::int32_t descent = 0;      // below it, and positive
  std::int32_t lineGap = 0;      // between two lines, on top of both
  std::int32_t underlineTop = 0; // below the baseline
  std::int32_t strikeTop = 0;    // above the baseline
  std::int32_t lineThickness = 0;
  /// The first is what is drawn for a code point the face has nothing for, whatever its own number. The others are in
  /// ascending order of their code points.
  std::vector<Glyph> glyphs;
};

/// Which glyph of which face.
struct GlyphPlace
{
  std::uint16_t face = 0;
  std::uint32_t glyph = 0;
};

/// What a glyph's outline reaches, and how much work its edges are (Drawing/Scene.h), in design units.
struct GlyphExtent
{
  std::int32_t left = 0;
  std::int32_t bottom = 0;
  std::int32_t right = 0;
  std::int32_t top = 0;
  std::int64_t crossedHeight = 0; // the heights of its segments, each as often as a level line can cross it
};

class FontSet
{
public:
  /// Nothing when there is no face, or when a face breaks a rule above.
  [[nodiscard]] static std::optional<FontSet> Make(std::vector<Face> _faces) noexcept;

  /// The face that fits best: of the family if there is one, then of the slant, then the nearest weight, then the lighter.
  [[nodiscard]] std::uint16_t FaceFor(const TextStyle& _style) const noexcept;

  [[nodiscard]] GlyphPlace GlyphFor(std::uint16_t _face, std::uint32_t _codePoint) const noexcept;

  [[nodiscard]] const Face& FaceAt(std::uint16_t _face) const noexcept;
  [[nodiscard]] const Glyph& GlyphAt(GlyphPlace _place) const noexcept;
  [[nodiscard]] const GlyphExtent& ExtentAt(GlyphPlace _place) const noexcept;

private:
  FontSet() noexcept = default;

  std::vector<Face> m_faces;
  std::vector<std::vector<GlyphExtent>> m_extents; // beside the faces and their glyphs
};

} // namespace Neuron::Drawing
