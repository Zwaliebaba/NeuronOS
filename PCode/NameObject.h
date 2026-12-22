// PCode/NameObject.h
//
// The object of names and source lines that stands beside a component (Design/Components.md, "Names and source
// lines"; ADR-098): its layout, the one reader of it, and the way from the place a fault was reported at to a function,
// a file and a line. The object names its component by hash and is no part of it, so a component is the same bytes
// whether or not anything keeps its names.
//
// The reader takes bytes from storage or from another machine. It refuses whatever the layout does not allow, and
// writing what it accepted gives the same bytes again (Tools/ComponentWriter/NameWriter.h). A name it accepts holds no
// control character, so it can be printed as it is. It can't say that the names are true of the component: whoever
// looks a fault up compares `component` with the hash of the component that faulted.
//
// Everything is little-endian and nothing is padded:
//
//   header    the mark (8), version u32, zero u32, the component's hash (32), the number of files u32, of functions
//             u32, of data u32, zero u32
//   a file    size u32, its name
//   function  size u32, is an export entry u32, instructions u32, runs u32, its name, then each run: its first
//             instruction u32, its file u32, its line u32
//   datum     address u64, size u64, size of its name u32, its name
//
// Functions lie in the order of their numbers, from 1. A run covers the instructions from its first up to the next
// run's first, or to the function's end.
//
// What is read holds views of the bytes it was read from, which must outlive it.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string_view>
#include <vector>

namespace Neuron::PCode
{

inline constexpr std::array<std::uint8_t, 8> NAME_OBJECT_MARK{'N', 'C', 'N', 'A', 'M', 'E', 'S', 0};
inline constexpr std::uint32_t NAME_OBJECT_VERSION = 1;

/// The most bytes the reader takes, and so the most it allocates for (AGENTS.md R16).
inline constexpr std::size_t NAME_OBJECT_BYTES_MAX = std::size_t{256} * 1024 * 1024;

inline constexpr std::size_t NAME_OBJECT_HASH_BYTES = 32;

/// The file of a run that was written for no line of any source. Its line is zero.
inline constexpr std::uint32_t NO_SOURCE_FILE = 0xFFFFFFFFu;

/// Instructions that lie together and were written for one line.
struct LineRun
{
  std::uint32_t firstInstruction = 0; // from 0, counted from the function's first instruction
  std::uint32_t file = NO_SOURCE_FILE;
  std::uint32_t line = 0; // from 1
};

struct NamedFunction
{
  std::string_view name;
  bool isExportEntry = false; // the compiler made it for an exported operation, and `name` is the operation's
  std::uint32_t instructionCount = 0;
  std::vector<LineRun> runs;
};

/// The name of an object in the memory.
struct NamedData
{
  std::string_view name;
  std::uint64_t address = 0;
  std::uint64_t sizeBytes = 0;
};

struct NameObject
{
  std::array<std::uint8_t, NAME_OBJECT_HASH_BYTES> component{}; // HashOf(HashKind::Component, the component's file)
  std::vector<std::string_view> files;                          // UTF-8, as the compiler was given them
  std::vector<NamedFunction> functions;                         // function n is functions[n - 1]
  std::vector<NamedData> data;                                  // in the order of their addresses
};

enum class NameObjectFault : std::uint32_t
{
  None = 0,
  TooLarge,           // more bytes than NAME_OBJECT_BYTES_MAX
  NotANameObject,     // it does not begin with the mark
  UnsupportedVersion, // a layout this build does not know
  Truncated,          // it ends before what it says it holds
  NotZero,            // a field that is zero is not
  BadName,            // an empty name, or one with a control character
  BadRuns,            // runs that do not cover a function's instructions in order, each one once
  BadData,            // data out of the order of their addresses
  TrailingBytes       // it goes on past what it says it holds
};

/// Where in the source an instruction came from.
struct SourceLine
{
  std::string_view function;
  std::string_view file; // empty, and `line` zero, for an instruction written for no line
  std::uint32_t line = 0;
  bool isExportEntry = false;
};

[[nodiscard]] std::expected<NameObject, NameObjectFault> ReadNameObject(std::span<const std::uint8_t> _bytes) noexcept;

/// The place a fault is reported at: a function's number, from 1, and an instruction's index in it, from 0
/// (Runtime::FaultReport). False, with nothing written, when the object has no such function or instruction.
[[nodiscard]] bool FindSourceLine(const NameObject& _names, std::uint32_t _functionNumber, std::uint32_t _instructionIndex,
                                  SourceLine& _outLine) noexcept;

} // namespace Neuron::PCode
