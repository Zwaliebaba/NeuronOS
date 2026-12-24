// Views/NameWords.h
//
// How a name is written (ADR-133). A name is any plain text, and it can come from someone else. A Cyrillic а is the same
// drawing as a Latin a, and a letter that the font lacks is the same empty box as every other one.
//
// What isn't written as itself stands between ‹ and ›: its code point, and its alphabet where it is a letter. A name's
// own ‹, ›, “ and ” are written that way too, so nothing in a name passes for a mark or for the end of the name.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace Neuron::Views
{

/// Whether NeuronCore's letters have a drawing for it that can be seen and that stands by itself. A space has none.
[[nodiscard]] bool HasDrawing(std::uint32_t _codePoint) noexcept;

/// For wherever a name is shown: as it is, except that what has no drawing is its code point. A space stays a space.
[[nodiscard]] std::string Readable(std::string_view _name) noexcept;

/// For a question: two different names are never written the same, whatever is in them, not even to the eye.
///
/// Each word is read in the alphabet that most of its letters are of, and its other letters are written as code points.
/// A word that could be read in two alphabets says which one it is in, unless it is the name's main one.
[[nodiscard]] std::string Unmistakable(std::string_view _name) noexcept;

/// Whether one word of it has letters of two alphabets.
[[nodiscard]] bool MixesAlphabets(std::string_view _name) noexcept;

/// What is left of a name for a hasty eye: no accents, no case, no spaces and no signs, and one letter for all that look
/// like it. Two names with one trace are worth a warning. Empty when nothing is left.
[[nodiscard]] std::string TraceOf(std::string_view _name) noexcept;

/// How many bytes of a text that Unmistakable had a part in can go on one page: at most `_letterCountMax` letters, cut
/// where nothing is hidden by it, so never beside a space that a reader can't know of.
[[nodiscard]] std::size_t PageOf(std::string_view _written, std::size_t _letterCountMax) noexcept;

} // namespace Neuron::Views
