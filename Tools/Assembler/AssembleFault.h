// Tools/Assembler/AssembleFault.h
//
// Why the assembler refused a text (Design/Components.md, "The text form"). The assembler writes what it is told,
// including a component the verifier will refuse, so these are faults of the text and never of the component.
#pragma once

#include <cstdint>
#include <string_view>

namespace Neuron::Assembler
{

enum class AssembleFault : std::uint32_t
{
  None = 0,

  // Reading a line.
  BadCharacter, // a character that begins nothing the text form has
  BadNumber,    // a number that is not written as one, or does not fit in 64 bits
  BadString,    // a text or a character that does not end, or an escape there is none of

  // What a line is.
  UnknownDirective,
  UnknownInstruction,
  UnknownWord,       // a word where one of a fixed few was expected: a kind, a role, a shape, a mode, a header field
  UnexpectedToken,   // something that does not belong where it stands, or a line that ends too soon
  WrongOperandCount, // not as many fields as the instruction's row has

  // Where a line stands.
  VersionNotFirst,    // `.version` is not the first thing in the text, or is not there
  DuplicateDirective, // a directive that is given once, given again
  Misplaced,          // a line that belongs in a function, an operation, an interface or data, outside it
  MissingEnd,         // a function or an interface that is not ended

  // Names.
  DuplicateName, // two things of one kind with one name
  ReservedName,  // a name that is written like a slot
  UnknownName,   // a name that nothing in the text has
  AmbiguousName, // a name that two interfaces or two operations have, used to say which

  // Values.
  WrongOperand,         // a slot where a number belongs, or the other way round
  NumberOutOfRange,     // a number that does not fit the field it is for
  InterfaceNamesItself, // interfaces that pass handles of each other in a circle, which no hash can describe
  TooLarge              // a text, a line or a component larger than the assembler's ceiling
};

struct AssembleError
{
  AssembleFault fault = AssembleFault::None;
  std::uint32_t line = 0; // from 1; zero for a fault that belongs to no line
};

/// What a fault is, in words for whoever wrote the text.
[[nodiscard]] std::string_view Describe(AssembleFault _fault) noexcept;

} // namespace Neuron::Assembler
