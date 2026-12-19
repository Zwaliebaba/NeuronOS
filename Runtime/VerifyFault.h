// Runtime/VerifyFault.h
//
// Why the verifier refused a component (Design/Components.md, "The component file" and "The instructions";
// ADR-004). Each is one rule, and RuntimeTests holds a component for each that breaks it and nothing else.
#pragma once

#include <cstdint>

namespace Neuron::Runtime
{

enum class VerifyFault : std::uint32_t
{
  None = 0,

  // The file.
  TooShort,           // shorter than a header
  BadMark,            // does not begin with the mark
  UnsupportedVersion, // built for another version of P-code
  HeaderZeroNotZero,  // the header's field that must be zero is not
  TooManyFunctions,   // more than 65,535
  SizesOverflow,      // sizes so large that a section's position does not fit in 64 bits
  WrongFileSize,      // the file does not end where its last section does
  PaddingNotZero,     // a byte that only fills up to a multiple of 8 is not zero

  // The memory.
  MemoryTooLarge,        // so large that the address after its last byte does not fit 64 bits
  CallAreaExceedsMemory, // a call area larger than the memory
  ImageExceedsMemory,    // an image larger than the memory less the call area
  ReadOnlyExceedsImage,  // a read-only part larger than the image
  ImageEndsInZero,       // a last byte of the image, past the read-only part, that is zero: the memory is zero there anyway

  // The interfaces.
  InterfaceSectionBad,       // the section does not split into entries; `detail` is the InterfaceSectionFault
  TooManyInterfaces,         // more than 65,536
  InterfaceDescriptionBad,   // a description the encoding does not allow; `detail` is the DescriptionFault
  NamedHashRepeated,         // an interface names the same interface twice
  NamedInterfaceMissing,     // an interface names one that is not in the list
  NamedInterfaceUnnamed,     // an entry that is only named, and nothing names it
  NamedInterfaceListedTwice, // an entry that is only named, and another entry is the same interface

  // The exports.
  WrongExportCount,     // not one for each operation of each exported interface
  ExportNoSuchFunction, // an export that names no function
  ExportWrongSignature, // a function that does not take the slots its operation passes, or returns nothing

  // The functions.
  FunctionEmpty,         // a function of no instructions
  FunctionNotInOrder,    // a function that does not begin where the one before it ends
  CodeNotCovered,        // the functions are not the whole code section
  BadSlotCount,          // a frame of no slots, or of more than 65,536
  ParametersExceedSlots, // more parameters than the frame has slots
  BadReturnsValue,       // neither 0 nor 1

  // The instructions.
  UnknownInstruction,   // a number that is not an instruction
  UnusedFieldNotZero,   // a field the instruction does not use is not zero
  SlotOutsideFrame,     // a slot the instruction reads or writes is not in the function's frame
  NoSuchFunction,       // a call of a function that is not in the table
  JumpOutsideFunction,  // a jump to no instruction of its function
  NoSuchConstant,       // an entry that is not in the constants section
  ConstantOutOfOrder,   // an entry loaded before one that stands ahead of it: the entries are in the order first loaded
  NoSuchInterface,      // a call across an interface that is not in the list
  InterfaceNotCallable, // a call across an interface the component exports
  NoSuchOperation,      // an operation the interface does not have
  WrongReturn,          // `ret` in a function that returns nothing, or `retv` in one that returns a value
  FunctionDoesNotEnd,   // a last instruction that is not `jmp`, `ret`, `retv`, `stop` or `end`

  // The constants section, once the whole code is read.
  ConstantUnused,  // an entry no instruction loads
  ConstantRepeated // an entry that holds the same number as one before it
};

/// A refusal, and where in the component it was found. A field that does not apply is zero.
struct VerifyError
{
  VerifyFault fault = VerifyFault::None;
  std::uint32_t functionNumber = 0;   // from 1: the function, for a fault in a function or in its code
  std::uint32_t instructionIndex = 0; // from 0, counted from the function's first instruction
  std::uint32_t interfaceIndex = 0;   // from 0: the interface's place in the list
  std::uint32_t exportIndex = 0;      // from 0: the export's place in the exports section
  std::uint32_t detail = 0;           // the fault a reader in PCode gave, as its number
  std::uint64_t constantIndex = 0;    // from 0: the entry of the constants section
};

} // namespace Neuron::Runtime
