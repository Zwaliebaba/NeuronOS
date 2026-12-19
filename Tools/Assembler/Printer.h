// Tools/Assembler/Printer.h
//
// Prints a component back in the text form (Design/Components.md, "The text form"). A component holds no names, so
// a function is printed as `f` and its number and a label as `L` and its instruction's index. For a component the
// verifier accepts, assembling what is printed gives the same bytes: a component has one spelling.
//
// The bytes come from anywhere, so nothing is taken from them unchecked. What is refused is what has no text form:
// a file whose sections are not where its header says, or an interface section that can't be read.
#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>

namespace Neuron::Assembler
{

enum class PrintFault : std::uint32_t
{
  None = 0,
  TooLarge,                // the file, or its text, is more than the assembler takes
  TooShort,                // shorter than a header
  BadMark,                 // does not begin with the mark
  HeaderZeroNotZero,       // the header's field that must be zero is not
  SizesOverflow,           // sizes that describe no file
  WrongFileSize,           // the file is not as long as its header says
  PaddingNotZero,          // a byte that only fills up to a multiple of 8 is not zero
  ReadOnlyExceedsImage,    // more read-only bytes than the memory image holds
  InterfaceSectionBad,     // the interface section can't be split into its entries
  InterfaceDescriptionBad, // an interface's description can't be read
  NamedInterfaceMissing,   // an interface names one that the file does not list
  WrongExportCount,        // not one export for each operation of each exported interface
  FunctionsNotInOrder,     // the functions do not follow one another through the whole of the code
  BadReturnsValue          // a function that neither returns a value nor returns none
};

/// Prints `_component` as text. Never more than ASSEMBLER_TEXT_BYTES_MAX bytes of it.
[[nodiscard]] std::expected<std::string, PrintFault> Print(std::span<const std::uint8_t> _component) noexcept;

/// What a fault is, in words.
[[nodiscard]] std::string_view Describe(PrintFault _fault) noexcept;

} // namespace Neuron::Assembler
