// Tools/Assembler/AssembleFault.cpp
#include "pch.h"
#include "Tools/Assembler/AssembleFault.h"

namespace Neuron::Assembler
{

std::string_view Describe(AssembleFault _fault) noexcept
{
  switch (_fault)
  {
  case AssembleFault::None:
    return "no fault";
  case AssembleFault::BadCharacter:
    return "a character that begins nothing the text form has";
  case AssembleFault::BadNumber:
    return "a number that is not written as one, or does not fit in 64 bits";
  case AssembleFault::BadString:
    return "a text or a character that does not end, or an escape there is none of";
  case AssembleFault::UnknownDirective:
    return "no such directive";
  case AssembleFault::UnknownInstruction:
    return "no such instruction";
  case AssembleFault::UnknownWord:
    return "a word that is not one of those that may stand here";
  case AssembleFault::UnexpectedToken:
    return "something that does not belong where it stands, or a line that ends too soon";
  case AssembleFault::WrongOperandCount:
    return "not as many fields as the instruction has";
  case AssembleFault::VersionNotFirst:
    return ".version must come first";
  case AssembleFault::DuplicateDirective:
    return "a directive that is given once is given again";
  case AssembleFault::Misplaced:
    return "a line that belongs in a function, an operation, an interface or data stands outside it";
  case AssembleFault::MissingEnd:
    return "a function or an interface is not ended";
  case AssembleFault::DuplicateName:
    return "the name is already taken";
  case AssembleFault::ReservedName:
    return "a name may not be written like a slot";
  case AssembleFault::UnknownName:
    return "nothing in the text has this name";
  case AssembleFault::AmbiguousName:
    return "more than one interface or operation has this name; say which by its number";
  case AssembleFault::WrongOperand:
    return "a slot where a number belongs, or a number where a slot belongs";
  case AssembleFault::NumberOutOfRange:
    return "the number does not fit the field it is for";
  case AssembleFault::InterfaceNamesItself:
    return "interfaces pass handles of each other in a circle, which no hash can describe";
  case AssembleFault::TooLarge:
    return "the text or the component is larger than the assembler takes";
  }
  return "a fault this assembler does not know";
}

} // namespace Neuron::Assembler
