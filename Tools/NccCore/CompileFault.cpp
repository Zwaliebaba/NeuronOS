// Tools/NccCore/CompileFault.cpp
#include "pch.h"
#include "Tools/NccCore/CompileFault.h"

namespace Neuron::NccCore
{

std::string_view Describe(CompileFault _fault) noexcept
{
  switch (_fault)
  {
  case CompileFault::None:
    return "no fault";
  case CompileFault::NoSource:
    return "no file of the set is to be compiled";
  case CompileFault::DuplicateFileName:
    return "two files of the set have one name";
  case CompileFault::BadEncoding:
    return "bytes that are not UTF-8";
  case CompileFault::SourceTooLarge:
    return "a file, or the files together, larger than ncc reads";
  case CompileFault::UnterminatedComment:
    return "a comment that does not end";
  case CompileFault::UnterminatedCharacter:
    return "a character constant that does not end on its line";
  case CompileFault::UnterminatedString:
    return "a string literal or a header name that does not end on its line";
  case CompileFault::StrayCharacter:
    return "a character that begins no token";
  case CompileFault::EmptyCharacter:
    return "a character constant with no character in it";
  case CompileFault::UnknownDirective:
    return "no such directive";
  case CompileFault::BadDirective:
    return "a directive that is not written as its grammar says";
  case CompileFault::IncludeNotFound:
    return "no file of the set has that name";
  case CompileFault::IncludeTooDeep:
    return "files that include each other too deeply";
  case CompileFault::ConditionalUnbalanced:
    return "an #else, #elif or #endif without its #if, or an #if that does not end";
  case CompileFault::BadCondition:
    return "the condition of an #if or an #elif is not an expression the preprocessor can work out";
  case CompileFault::ConditionDividesByZero:
    return "a division by zero in the condition of an #if";
  case CompileFault::ErrorDirective:
    return "#error";
  case CompileFault::UnknownPragma:
    return "a #pragma ncc does not know";
  case CompileFault::BadLineDirective:
    return "a #line that is not written as its grammar says";
  case CompileFault::MacroRedefined:
    return "a macro defined again, and not the same as before";
  case CompileFault::BadMacroDefinition:
    return "a macro definition that is not written as its grammar says";
  case CompileFault::BadMacroCall:
    return "a macro called with too many or too few arguments, or a call that does not end";
  case CompileFault::BadStringize:
    return "a # in a macro that is not followed by a parameter";
  case CompileFault::BadPaste:
    return "a ## that does not make one token";
  case CompileFault::BadVaOpt:
    return "__VA_OPT__ where it may not stand, or not written as __VA_OPT__( ... )";
  case CompileFault::ExpansionTooLarge:
    return "more tokens than ncc takes from one translation unit or one macro";
  case CompileFault::BadNumber:
    return "a number that is not a constant of C, or does not fit any type it may have";
  case CompileFault::BadEscape:
    return "an escape sequence there is none of, or one whose value does not fit";
  case CompileFault::BadCharacter:
    return "a character constant of more than one character, or one whose value does not fit";
  case CompileFault::StringsDoNotJoin:
    return "adjacent string literals with prefixes that differ";
  case CompileFault::UnexpectedToken:
    return "something that does not belong where it stands";
  case CompileFault::ExpectedToken:
    return "something that must stand here is missing";
  case CompileFault::BadDeclarationSpecifiers:
    return "declaration specifiers that can't go together, or none where one is needed";
  case CompileFault::UnknownType:
    return "a name that is not a type, where a type is needed";
  case CompileFault::Redeclared:
    return "declared again, and not as before";
  case CompileFault::Redefined:
    return "defined twice";
  case CompileFault::IncompleteType:
    return "a type whose size is not known, where its size is needed";
  case CompileFault::BadArraySize:
    return "an array's size that is not a positive integer constant, or not constant where C requires one";
  case CompileFault::BadBitField:
    return "a bit-field that is not written as C allows";
  case CompileFault::BadInitializer:
    return "an initializer that does not fit what it initializes";
  case CompileFault::BadAttribute:
    return "an attribute ncc does not know, or one written wrongly or where it can't stand";
  case CompileFault::StaticAssertFailed:
    return "a static assertion that does not hold";
  case CompileFault::UndeclaredName:
    return "a name nothing declares";
  case CompileFault::NotAnLvalue:
    return "not an object, where one is needed";
  case CompileFault::NotModifiable:
    return "written to, and it can't be";
  case CompileFault::IncompatibleTypes:
    return "types that C does not let go together here";
  case CompileFault::NotConstant:
    return "not a constant expression, where C needs one";
  case CompileFault::ConstantDividesByZero:
    return "a division by zero in a constant expression";
  case CompileFault::BadCall:
    return "not a function, or not as many arguments as it takes";
  case CompileFault::BadMember:
    return "no member of that name, or not a struct or a union";
  case CompileFault::BadJump:
    return "a break, continue, case, default or goto with nothing to go to, or one that jumps into the scope of a variably modified type";
  case CompileFault::DuplicateCase:
    return "two cases of one value, or two defaults, in one switch";
  case CompileFault::ResultDiscarded:
    return "the result of a call that must be looked at is dropped";
  case CompileFault::ReturnMismatch:
    return "a return that does not match what the function returns";
  case CompileFault::UndefinedName:
    return "a name that is used and defined nowhere";
  case CompileFault::ConflictingDeclarations:
    return "two files declare one name with types that do not agree";
  case CompileFault::BadInterface:
    return "an interface that is not written as the design says";
  case CompileFault::TypeCannotCross:
    return "a type that may not cross an interface";
  case CompileFault::PartlyDefined:
    return "some of an interface's operations defined here and not all";
  case CompileFault::NotImported:
    return "an interface this component does not import";
  case CompileFault::CallOutOfOrder:
    return "a call that its handle's protocol never allows where it stands";
  case CompileFault::BadRetry:
    return "a retry or a lookup of what is not a call of an imported write on a splittable interface";
  case CompileFault::BadBuiltIn:
    return "a built-in function ncc does not know, or a call of one it can't make";
  case CompileFault::FollowsAnError:
    return "what an earlier error left undeclared";
  case CompileFault::NotSupportedYet:
    return "something this stage of ncc does not build yet";
  case CompileFault::NestedTooDeeply:
    return "nested more deeply than ncc takes";
  case CompileFault::TooManySlots:
    return "a function that needs more than 65,536 slots";
  case CompileFault::TooManyFunctions:
    return "more than 65,535 functions";
  case CompileFault::OutOfRange:
    return "a number that the component can't hold where it goes";
  case CompileFault::ComponentTooLarge:
    return "a component, or its memory, larger than its ceiling";
  }
  return "a fault this build of ncc does not know";
}

std::string_view Describe(CompileWarningKind _kind) noexcept
{
  switch (_kind)
  {
  case CompileWarningKind::UnusedVariable:
    return "a local variable nothing uses";
  case CompileWarningKind::UnusedParameter:
    return "a parameter the function never uses";
  case CompileWarningKind::ConversionLosesValue:
    return "an implicit conversion that may change the value";
  case CompileWarningKind::ImplicitFallthrough:
    return "a label the statement before it falls into, with no [[fallthrough]]";
  case CompileWarningKind::SignedUnsignedCompared:
    return "a comparison that converts a signed value to unsigned";
  }
  return "a warning this build of ncc does not know";
}

void WarningList::Add(const CompileWarning& _warning)
{
  if (m_warnings.size() == COMPILE_WARNINGS_MAX)
  {
    m_isTruncated = true;
    return;
  }
  m_warnings.push_back(_warning);
}

bool ErrorList::Add(const CompileError& _error)
{
  if (m_isStopped)
  {
    return false;
  }
  if (_error.fault == CompileFault::FollowsAnError)
  {
    return true;
  }
  if (!m_errors.empty() && m_errors.back().fault == _error.fault && m_errors.back().place.file == _error.place.file &&
      m_errors.back().place.line == _error.place.line && m_errors.back().place.column == _error.place.column)
  {
    return true;
  }
  if (m_errors.size() == COMPILE_ERRORS_MAX)
  {
    m_isStopped = true;
    return false;
  }
  m_errors.push_back(_error);
  return true;
}

} // namespace Neuron::NccCore
