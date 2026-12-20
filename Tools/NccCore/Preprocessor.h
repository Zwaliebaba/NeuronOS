// Tools/NccCore/Preprocessor.h
//
// The C23 preprocessor (Design/Compiler.md, "The preprocessor"): translation phases 1 to 4 for one translation unit,
// with every file it includes found in the source set. It works on tokens, not on text, and every token keeps the
// place it was written at; a token a macro produced has the place where the macro was used.
//
// What is fixed here and not left to the machine ncc runs on: `__DATE__` and `__TIME__` are the same text in every
// build, `__FILE__` is the name a file has in the set and never a path, and nothing reads a clock or an environment.
// `#pragma once` is honored and every other `#pragma` is a fault, so that a misspelled one is not dropped unseen.
// `#warning` is read and has no effect, since ncc has no warnings. `#embed` and `__has_embed` are built (ADR-023).
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Source.h"
#include "Tools/NccCore/Token.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::NccCore
{

/// How deeply files may include each other, the first file counted as 1 (AGENTS.md R16).
inline constexpr std::uint32_t INCLUDE_DEPTH_MAX = 64;

/// The most tokens one translation unit may hold once it is preprocessed, End included.
inline constexpr std::size_t TRANSLATION_UNIT_TOKENS_MAX = std::size_t{4} * 1024 * 1024;

/// The most tokens one macro call may expand to, after every rescan.
inline constexpr std::size_t MACRO_EXPANSION_TOKENS_MAX = std::size_t{1} * 1024 * 1024;

/// The most bytes one `#embed` may bring in, after its `limit`. Each byte becomes a number and a comma, so this is as many bytes as
/// half of what one macro call may expand to: what `#embed` makes is held to the same ceiling (AGENTS.md R16).
inline constexpr std::size_t EMBED_BYTES_MAX = MACRO_EXPANSION_TOKENS_MAX / 2;

/// How deeply the expression of an `#if` may nest: above the 63 levels of parentheses C23 asks an implementation to take, and, like
/// NESTING_DEPTH_MAX, low enough that the recursion fits a thread's stack in a Debug build (ADR-012).
inline constexpr std::uint32_t CONDITION_DEPTH_MAX = 96;

/// The fixed texts of `__DATE__` and `__TIME__`, the same in every build (C23 6.10.10.1 lets an implementation
/// give a valid date and time when it has none).
inline constexpr std::string_view FIXED_DATE = "Jan  1 1970";
inline constexpr std::string_view FIXED_TIME = "00:00:00";

/// One translation unit, preprocessed. The tokens' texts point into the source set's bytes or into `spellings`,
/// which owns every spelling the preprocessor made: a stringized argument, a pasted token, `__LINE__`'s number.
/// A deque does not move what it holds, so moving a TokenList leaves every text where it was.
struct TokenList
{
  std::vector<Token> tokens; // the last is End, at the end of the translation unit's own file
  std::deque<std::string> spellings;
};

/// Preprocesses the file `_fileIndex` of `_sources` as a translation unit.
///
/// An `#include "name"` is looked for, in order: in the directory of the file that includes it, in each of
/// `_includeDirectories` in order, and as `name` itself. An `#include <name>` is looked for in each of
/// `_includeDirectories` and then as `name`. A directory is a prefix of names in the set, without a final `/`; the
/// empty string is the top of the set. A name is joined to a directory with `/`, and `.` and `..` segments are
/// resolved as a path's are; a `..` above the top of the set finds nothing.
///
/// An `#embed "name"` is looked for in the directory of the file that has it and then in each of `_embedDirectories`; an
/// `#embed <name>` in each of `_embedDirectories` only. Any file of the set may be embedded, a resource or not, and a
/// resource is a file that `#include` never finds. The same rules for names as above apply, and a name that is absolute finds nothing.
///
/// The predefined macros are those of C23 that ncc has, as Compiler.md gives them, and `__NCC__`, which is 1.
[[nodiscard]] std::expected<TokenList, CompileError> Preprocess(std::span<const SourceFile> _sources, std::uint32_t _fileIndex,
                                                                std::span<const std::string_view> _includeDirectories,
                                                                std::span<const std::string_view> _embedDirectories = {}) noexcept;

} // namespace Neuron::NccCore
