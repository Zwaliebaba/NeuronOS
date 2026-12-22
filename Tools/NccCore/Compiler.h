// Tools/NccCore/Compiler.h
//
// ncc's core as one function (Design/Compiler.md, "Where it lives"): every source file at once, in memory, to one
// component's bytes, in memory. It reads no file, no clock and nothing of the machine it runs on (AGENTS.md R13), and
// the same sources and options give the same bytes.
#pragma once

#include "Tools/NccCore/CompileFault.h"
#include "Tools/NccCore/Source.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::NccCore
{

/// The most files a set may hold, and the most bytes they may hold together (AGENTS.md R16).
inline constexpr std::size_t SOURCE_FILES_MAX = 65536;
inline constexpr std::size_t SOURCE_BYTES_MAX = std::size_t{256} * 1024 * 1024;

/// The most bytes a component ncc writes may hold, and the most its memory may be.
inline constexpr std::size_t COMPONENT_BYTES_MAX = std::size_t{256} * 1024 * 1024;
inline constexpr std::uint64_t MEMORY_BYTES_MAX = std::uint64_t{1} << 32u;

/// The defaults for what a build states and ncc can't work out (Design/Compiler.md, "The memory"). They are proposals,
/// for the owner to confirm, chosen before any program has been measured.
inline constexpr std::uint64_t STACK_BYTES_DEFAULT = std::uint64_t{256} * 1024;
inline constexpr std::uint64_t CALL_AREA_BYTES_DEFAULT = std::uint64_t{64} * 1024;
inline constexpr std::uint64_t FRAME_SLOT_COUNT_DEFAULT = 262144;

/// The heap a component has when it reaches the allocator and its build states none (ADR-017).
inline constexpr std::uint64_t HEAP_BYTES_DEFAULT = std::uint64_t{1} << 20u;

/// Memory is given out in units of this many bytes.
inline constexpr std::uint64_t MEMORY_GRANULE_BYTES = 4096;

/// What a build states because it can't be worked out. Zero means: work it out, or take the default.
struct CompileOptions
{
  std::span<const std::string_view> includeDirectories; // where `#include` looks, after the includer's directory
  std::span<const std::string_view> embedDirectories;   // where `#embed` looks, after the directory of the file that has it
  std::uint64_t stackBytes = 0;
  std::uint64_t heapBytes = 0; // zero: HEAP_BYTES_DEFAULT if the allocator is reached, and none if it is not
  std::uint64_t frameSlotCount = 0;
  std::uint64_t callAreaBytes = 0;
};

/// The name of a function ncc wrote, by its number. A function ncc made itself for an exported operation has the
/// operation's name and `isExportEntry`.
struct FunctionName
{
  std::uint32_t number = 0;
  std::string name;
  bool isExportEntry = false;
  std::vector<Place> places; // for each of its words, the place in the source it was written for
};

/// The name of an object, or of a string literal, in the memory, and its address.
struct DataName
{
  std::string name; // empty for a string literal
  std::uint64_t address = 0;
  std::uint64_t sizeBytes = 0;
};

/// Each function's name and each word's place, and each piece of data's name (Design/Compiler.md, "Names and lines").
/// A Place's file is the index of the file in the source set.
struct NameTable
{
  std::vector<FunctionName> functions;
  std::vector<DataName> data;
};

struct CompileOutput
{
  std::vector<std::uint8_t> component;
  std::vector<std::uint8_t> nameObject; // the names and source lines as the object beside the component (ADR-098)
  NameTable names;
  std::vector<CompileWarning> warnings; // in the order they were found (ADR-029)
  bool warningsTruncated = false;       // there were more than COMPILE_WARNINGS_MAX
};

/// Why a compile made no component: every error it found, in the order it found them (ADR-028).
struct CompileFailure
{
  std::vector<CompileError> errors;     // never empty, and no more than COMPILE_ERRORS_MAX
  bool isStopped = false;               // it stopped at one error more than COMPILE_ERRORS_MAX, and did not read on
  std::vector<CompileWarning> warnings; // those found as well (ADR-029)
  bool warningsTruncated = false;

  [[nodiscard]] const CompileError& First() const noexcept
  {
    return errors.front();
  }
};

/// Compiles every file of `_sources` whose `isCompiled` is set, as one component.
///
/// Each translation unit is read to its end, past an error, so that one compile reports what it can (ADR-028): an error
/// the preprocessor finds ends that unit, and one the parser finds ends the statement, the member or the declaration it
/// stands in. What comes after reading — joining the units, laying them out, the protocols, generating — runs only when
/// reading found no error, and stops at its first.
[[nodiscard]] std::expected<CompileOutput, CompileFailure> Compile(std::span<const SourceFile> _sources,
                                                                   const CompileOptions& _options) noexcept;

} // namespace Neuron::NccCore
