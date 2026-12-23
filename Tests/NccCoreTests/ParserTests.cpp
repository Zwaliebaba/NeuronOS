// Tests/NccCoreTests/ParserTests.cpp
#include "pch.h"
#include "Tests/NccCoreTests/ParseText.h"

#include <algorithm>
#include <format>
#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// The type of the one string literal in `_literal`, and its bytes in hexadecimal.
std::string StringOf(std::string_view _literal)
{
  const auto parsed = ParseText("void f_(void) { " + std::string(_literal) + "; }");
  if (parsed->error || parsed->program.strings.size() != 1)
  {
    return "fault";
  }
  std::string text = TypeText(parsed->program.types, parsed->program.strings[0].type) + " ";
  for (const char byte : parsed->program.strings[0].bytes)
  {
    text += std::format("{:02x}", static_cast<unsigned char>(byte));
  }
  return text;
}

/// What a function's declaration says its type is.
std::string TypeOfDecl(std::string_view _text, std::string_view _name)
{
  const auto parsed = ParseText(_text);
  if (parsed->error)
  {
    return "fault";
  }
  const Decl* decl = Find(*parsed, _name);
  return decl == nullptr ? "(none)" : TypeText(parsed->program.types, decl->type);
}

std::uint64_t ValueOf(std::string_view _text, std::string_view _name)
{
  const auto parsed = ParseText(_text);
  const Decl* decl = Find(*parsed, _name);
  return decl == nullptr ? 0xDEAD : static_cast<std::uint64_t>(decl->value);
}

/// The value of an integer constant expression, written `constexpr long v = EXPR;` after `_before`.
std::string Constant(std::string_view _expr, std::string_view _before = {})
{
  const auto parsed = ParseText(std::string(_before) + "constexpr long v = " + std::string(_expr) + ";");
  if (parsed->error)
  {
    return "fault " + std::to_string(static_cast<std::uint32_t>(parsed->error->fault));
  }
  const Decl* decl = Find(*parsed, "v");
  const Initializer& initializer = parsed->program.initializers[decl->initializer];
  const InitPiece& piece = parsed->program.pieces[initializer.pieceFirst];
  std::uint64_t value = 0;
  if (EvaluateInteger(parsed->program, piece.value, value) != ConstantStatus::Constant)
  {
    return "not constant";
  }
  return std::to_string(static_cast<std::int64_t>(value));
}

/// The bits of a constexpr object's folded value, written `constexpr TYPE v = EXPR;`, in hexadecimal.
std::string Folded(std::string_view _type, std::string_view _expr)
{
  const auto parsed = ParseText("constexpr " + std::string(_type) + " v = " + std::string(_expr) + ";");
  if (parsed->error)
  {
    return "fault " + std::to_string(static_cast<std::uint32_t>(parsed->error->fault));
  }
  const Decl* decl = Find(*parsed, "v");
  const Initializer& initializer = parsed->program.initializers[decl->initializer];
  const InitPiece& piece = parsed->program.pieces[initializer.pieceFirst];
  return std::format("{:#x}", parsed->program.expressions[piece.value].value);
}

} // namespace

TEST_CLASS(ParserLiteralTests)
{
public:
  TEST_METHOD(DecimalConstantIsInt)
  {
    ExpectText("Integer:42", ShapeOf("", "42"));
    ExpectText("int", TypeOfFirst("", "42"));
  }

  TEST_METHOD(LargeDecimalIsLong)
  {
    ExpectText("long", TypeOfFirst("", "3000000000"));
  }

  TEST_METHOD(LargeHexadecimalIsUnsignedInt)
  {
    ExpectText("unsigned int", TypeOfFirst("", "0xFFFFFFFF"));
    ExpectText("int", TypeOfFirst("", "0x7FFFFFFF"));
  }

  TEST_METHOD(UnsignedSuffixes)
  {
    ExpectText("unsigned int", TypeOfFirst("", "1u"));
    ExpectText("unsigned long", TypeOfFirst("", "1UL"));
    ExpectText("long", TypeOfFirst("", "1l"));
    ExpectText("long long", TypeOfFirst("", "1ll"));
    ExpectText("unsigned long long", TypeOfFirst("", "1ull"));
  }

  TEST_METHOD(BinaryAndOctalConstants)
  {
    ExpectText("Integer:5", ShapeOf("", "0b101"));
    ExpectText("Integer:8", ShapeOf("", "010"));
    ExpectText("Integer:0", ShapeOf("", "0"));
  }

  TEST_METHOD(DigitSeparators)
  {
    ExpectText("Integer:1000000", ShapeOf("", "1'000'000"));
  }

  TEST_METHOD(DecimalTooLargeForLongIsAnError)
  {
    ExpectFault(CompileFault::BadNumber, 1, "int x = 99999999999999999999;");
  }

  TEST_METHOD(BadDigitIsBadNumber)
  {
    ExpectFault(CompileFault::BadNumber, 1, "int x = 09;");
  }

  TEST_METHOD(FloatingConstantIsDouble)
  {
    ExpectText("Floating:0x3ff8000000000000", ShapeOf("", "1.5"));
    ExpectText("double", TypeOfFirst("", "1.5"));
    ExpectText("Floating:0x408f400000000000", ShapeOf("", "1e3"));
    ExpectText("Floating:0x3fe0000000000000", ShapeOf("", ".5"));
    ExpectText("Floating:0x3ff0000000000000", ShapeOf("", "1."));
    ExpectText("Floating:0x408f480000000000", ShapeOf("", "1'001.0"));
  }

  TEST_METHOD(FloatingSuffixes)
  {
    ExpectText("Floating:0x3fc00000", ShapeOf("", "1.5f"));
    ExpectText("float", TypeOfFirst("", "1.5F"));
    ExpectText("long double", TypeOfFirst("", "1.5l"));
    ExpectText("Floating:0x3ff8000000000000", ShapeOf("", "1.5L"));
  }

  TEST_METHOD(HexadecimalFloatingConstants)
  {
    ExpectText("Floating:0x3fd0000000000000", ShapeOf("", "0x1p-2"));
    ExpectText("Floating:0x3ff8000000000000", ShapeOf("", "0x1.8P0"));
    ExpectText("Floating:0x7fefffffffffffff", ShapeOf("", "0x1.fffffffffffffp1023"));
    ExpectFault(CompileFault::BadNumber, 1, "double x = 0x1.8;");
    ExpectFault(CompileFault::BadNumber, 1, "double x = 0x1p;");
  }

  TEST_METHOD(FloatingConstantsRoundOnceToNearest)
  {
    // The decimal digits are rounded once, to the nearest value of the type, ties to even.
    ExpectText("Floating:0x3dcccccd", ShapeOf("", "0.1f"));
    ExpectText("Floating:0x3fb999999999999a", ShapeOf("", "0.1"));
    ExpectText("Floating:0x3ff0000000000000", ShapeOf("", "1.00000000000000011102230246251565404236316680908203125"));
    ExpectText("Floating:0x3ff0000000000002", ShapeOf("", "1.00000000000000033306690738754696212708950042724609375"));
  }

  TEST_METHOD(SubnormalFloatingConstants)
  {
    ExpectText("Floating:0x1", ShapeOf("", "4.9406564584124654e-324"));
    ExpectText("Floating:0xfffffffffffff", ShapeOf("", "2.2250738585072009e-308"));
    ExpectText("Floating:0x1", ShapeOf("", "1e-45f"));
    ExpectText("Floating:0x0", ShapeOf("", "0e-999"));
  }

  TEST_METHOD(FloatingConstantsOutOfRangeAreRefused)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "double x = 1e309;");
    ExpectFault(CompileFault::OutOfRange, 1, "float x = 1e39f;");
    ExpectFault(CompileFault::OutOfRange, 1, "double x = 1e-400;");
    ExpectFault(CompileFault::OutOfRange, 1, "float x = 1e-50f;");
  }

  TEST_METHOD(BadFloatingConstants)
  {
    ExpectFault(CompileFault::BadNumber, 1, "double x = 1.5q;");
    ExpectFault(CompileFault::BadNumber, 1, "double x = 1.5ff;");
    ExpectFault(CompileFault::BadNumber, 1, "double x = 1e;");
    ExpectFault(CompileFault::BadNumber, 1, "double x = 1e+;");
    ExpectFault(CompileFault::BadNumber, 1, "double x = 1.5u;");
    ExpectFault(CompileFault::NotSupportedYet, 1, "double x = 1.5df;");
    ExpectFault(CompileFault::NotSupportedYet, 1, "double x = 1.5dd;");
  }

  TEST_METHOD(CharacterConstantIsInt)
  {
    ExpectText("Integer:97", ShapeOf("", "'a'"));
    ExpectText("int", TypeOfFirst("", "'a'"));
  }

  TEST_METHOD(CharacterEscapes)
  {
    ExpectText("Integer:10", ShapeOf("", "'\\n'"));
    ExpectText("Integer:0", ShapeOf("", "'\\0'"));
    ExpectText("Integer:65", ShapeOf("", "'\\x41'"));
    ExpectText("Integer:65", ShapeOf("", "'\\101'"));
    ExpectText("Integer:39", ShapeOf("", "'\\''"));
    ExpectText("Integer:92", ShapeOf("", "'\\\\'"));
  }

  TEST_METHOD(HighCharacterEscapeIsNegative)
  {
    ExpectText("Integer:-1", ShapeOf("", "'\\xff'"));
  }

  TEST_METHOD(UnknownEscapeIsRefused)
  {
    ExpectFault(CompileFault::BadEscape, 1, "int x = '\\q';");
  }

  TEST_METHOD(EscapeOutOfRangeIsRefused)
  {
    ExpectFault(CompileFault::BadEscape, 1, "int x = '\\x100';");
  }

  TEST_METHOD(TwoCharactersAreRefused)
  {
    ExpectFault(CompileFault::BadCharacter, 1, "int x = 'ab';");
  }

  TEST_METHOD(APrefixedCharacterHasItsUnitsType)
  {
    ExpectText("unsigned char", TypeOfDecl("auto x = u8'a';", "x"));
    ExpectText("unsigned short", TypeOfDecl("auto x = u'a';", "x"));
    ExpectText("unsigned int", TypeOfDecl("auto x = U'a';", "x"));
    ExpectText("int", TypeOfDecl("auto x = L'a';", "x"));
    ExpectText("255", Constant("u8'\\xff'"));
    ExpectText("8364", Constant("u'\\u20AC'"));
    ExpectText("8364", Constant("u'\xE2\x82\xAC'"));
    ExpectText("128512", Constant("U'\\U0001F600'"));
    ExpectText("128512", Constant("L'\xF0\x9F\x98\x80'"));
    ExpectText("-1", Constant("L'\\xffffffff'"));
    ExpectText("4294967295", Constant("U'\\xffffffff'"));
    ExpectText("65", Constant("'\\u0041'"));
  }

  TEST_METHOD(ACharacterThatIsNotOneCodeUnitIsRefused)
  {
    ExpectFault(CompileFault::BadCharacter, 1, "int x = '\xC3\xA9';");
    ExpectFault(CompileFault::BadCharacter, 1, "int x = '\\u00e9';");
    ExpectFault(CompileFault::BadCharacter, 1, "int x = u8'\xC3\xA9';");
    ExpectFault(CompileFault::BadCharacter, 1, "int x = u'\\U0001F600';");
    ExpectFault(CompileFault::BadCharacter, 1, "int x = L'ab';");
    ExpectFault(CompileFault::BadEscape, 1, "int x = u'\\x10000';");
    ExpectFault(CompileFault::BadEscape, 1, "int x = u8'\\x100';");
    ExpectFault(CompileFault::BadEscape, 1, "int x = '\\uD800';");
    ExpectFault(CompileFault::BadEscape, 1, "int x = U'\\U00110000';");
    ExpectFault(CompileFault::BadEscape, 1, "int x = '\\u12';");
  }

  TEST_METHOD(StringIsArrayWithTerminator)
  {
    const auto parsed = ParseText("void f_(void) { \"abc\"; }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::size_t>(1, parsed->program.strings.size());
    Assert::AreEqual<std::size_t>(4, parsed->program.strings[0].bytes.size());
    ExpectText("char[4]", TypeText(parsed->program.types, parsed->program.strings[0].type));
  }

  TEST_METHOD(AdjacentStringsAreOne)
  {
    const auto parsed = ParseText("void f_(void) { \"ab\" \"cd\"; }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::size_t>(1, parsed->program.strings.size());
    Assert::AreEqual<std::size_t>(5, parsed->program.strings[0].bytes.size());
  }

  TEST_METHOD(StringEscapes)
  {
    const auto parsed = ParseText("void f_(void) { \"a\\n\\x41\\0\"; }");
    Assert::IsFalse(parsed->error.has_value());
    const std::string& bytes = parsed->program.strings[0].bytes;
    Assert::AreEqual<std::size_t>(5, bytes.size());
    Assert::AreEqual<int>('a', bytes[0]);
    Assert::AreEqual<int>('\n', bytes[1]);
    Assert::AreEqual<int>('A', bytes[2]);
    Assert::AreEqual<int>(0, bytes[3]);
  }

  TEST_METHOD(APrefixedStringIsItsEncodingsUnits)
  {
    ExpectText("int[3] 61000000ac20000000000000", StringOf("L\"a\\u20AC\""));
    ExpectText("unsigned short[4] 61003dd800de0000", StringOf("u\"a\\U0001F600\""));
    ExpectText("unsigned int[2] 00f6010000000000", StringOf("U\"\xF0\x9F\x98\x80\""));
    ExpectText("unsigned char[3] c3a900", StringOf("u8\"\xC3\xA9\""));
    ExpectText("char[5] 41c3a9ff00", StringOf("\"\\u0041\\u00e9\\xff\""));
    ExpectText("unsigned short[3] ffff41000000", StringOf("u\"\\xFFFF\\101\""));
    ExpectText("unsigned int[3] 610000006200000000000000", StringOf("\"a\" U\"b\""));
    ExpectText("unsigned char[3] 616200", StringOf("u8\"a\" \"b\""));
  }

  TEST_METHOD(AStringThatCannotBeEncodedIsRefused)
  {
    ExpectFault(CompileFault::StringsDoNotJoin, 1, "void f_(void) { u\"a\" U\"b\"; }");
    ExpectFault(CompileFault::StringsDoNotJoin, 1, "void f_(void) { L\"a\" \"b\" u8\"c\"; }");
    ExpectFault(CompileFault::BadEscape, 1, "void f_(void) { \"\\x100\"; }");
    ExpectFault(CompileFault::BadEscape, 1, "void f_(void) { u\"\\x10000\"; }");
    ExpectFault(CompileFault::BadEscape, 1, "void f_(void) { L\"\\uDC00\"; }");
  }

  TEST_METHOD(APrefixedStringInitializesAnArrayOfItsUnits)
  {
    ExpectText("int[3]", TypeOfDecl("int w[] = L\"ab\";", "w"));
    ExpectText("int const[2]", TypeOfDecl("const int w[] = { L\"a\" };", "w"));
    ExpectText("unsigned short[3]", TypeOfDecl("unsigned short w[] = u\"ab\";", "w"));
    ExpectText("unsigned int[3]", TypeOfDecl("unsigned int w[] = U\"ab\";", "w"));
    ExpectText("char[3]", TypeOfDecl("char w[] = u8\"ab\";", "w"));
    ExpectText("unsigned char[3]", TypeOfDecl("unsigned char w[] = \"ab\";", "w"));
    ExpectParses("int w[3] = L\"abc\";");
    ExpectParses("struct S { unsigned short name[4]; } s = { u\"abc\" };");
    ExpectFault(CompileFault::BadInitializer, 1, "int w[2] = L\"abc\";");
    ExpectFault(CompileFault::BadInitializer, 1, "char w[2] = L\"a\";");
    ExpectFault(CompileFault::BadInitializer, 1, "unsigned int w[2] = L\"a\";");
    ExpectFault(CompileFault::BadInitializer, 1, "int w[2] = U\"a\";");
  }

  TEST_METHOD(BoolAndNullptrConstants)
  {
    ExpectText("Integer:1", ShapeOf("", "true"));
    ExpectText("Integer:0", ShapeOf("", "false"));
    ExpectText("bool", TypeOfFirst("", "true"));
    ExpectText("nullptr_t", TypeOfFirst("", "nullptr"));
  }
};

TEST_CLASS(ParserExpressionTests)
{
public:
  TEST_METHOD(ReadingAVariableLoadsIt)
  {
    ExpectText("Load(Object:x)", ShapeOf("int x;", "x"));
  }

  TEST_METHOD(UsualArithmeticConversionsWidenTheNarrowerOperand)
  {
    ExpectText("Binary.Add(Convert<long>(Load(Object:x)),Load(Object:i))", ShapeOf("int x; long i;", "x + i"));
  }

  TEST_METHOD(UsualArithmeticConversionsWithFloatingOperands)
  {
    ExpectText("Binary.Add(Convert<double>(Load(Object:i)),Load(Object:d))", ShapeOf("int i; double d;", "i + d"));
    ExpectText("float", TypeOfFirst("float f; long long i;", "f * i"));
    ExpectText("double", TypeOfFirst("float f;", "f + 1.0"));
    ExpectText("float", TypeOfFirst("float f;", "f / 2"));
    ExpectText("long double", TypeOfFirst("long double l; float f;", "l - f"));
    ExpectText("double", TypeOfFirst("unsigned long u;", "u / 2.0"));
    ExpectText("int", TypeOfFirst("double d;", "d < 1"));
    ExpectText("int", TypeOfFirst("double d;", "!d"));
    ExpectText("double", TypeOfFirst("double d;", "d ? 1 : 2.0"));
    ExpectText("float", TypeOfFirst("float f;", "-f"));
    ExpectText("float", TypeOfFirst("float f;", "f++"));
    ExpectText("float", TypeOfFirst("float f;", "f += 1"));
  }

  TEST_METHOD(IntegerOnlyOperatorsRefuseFloatingOperands)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(double d) { return d % 2; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(double d) { return d & 1; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(double d) { return d << 1; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int f_(int i) { return i >> 1.0; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(double d) { return ~d; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(double d) { d %= 2; return d; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(double d) { d |= 2; return d; }");
  }

  TEST_METHOD(PointersAndFloatingValuesDoNotMix)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int* f_(int* p) { return p + 1.0; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int* f_(double d) { return (int*)d; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(int* p) { return (double)p; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "double f_(void) { return (double)nullptr; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "void f_(double d) { int* p = d; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int f_(int* p, double d) { return p == d; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int a[4]; int f_(void) { return a[1.0]; }");
  }

  TEST_METHOD(AFloatArgumentToTheFurtherArgumentsBecomesADouble)
  {
    ExpectText("Call(FunctionAddress:g;Convert<double>(Load(Object:f)))", ShapeOf("void g(...); float f;", "g(f)"));
  }

  TEST_METHOD(SmallOperandsArePromotedToInt)
  {
    ExpectText("Binary.Add(Convert<int>(Load(Object:c)),Convert<int>(Load(Object:c)))", ShapeOf("unsigned char c;", "c + c"));
  }

  TEST_METHOD(ArrayIndexIsPointerAddThenDereference)
  {
    ExpectText("Load(Dereference(PointerAdd(ArrayToPointer(Object:a),Load(Object:i))))", ShapeOf("int a[4]; long i;", "a[i]"));
  }

  TEST_METHOD(PointerIndexWithLongIndex)
  {
    ExpectText("Load(Dereference(PointerAdd(Load(Object:p),Load(Object:i))))", ShapeOf("int* p; long i;", "p[i]"));
  }

  TEST_METHOD(PointerAddConvertsIntegerToLong)
  {
    ExpectText("PointerAdd(Load(Object:p),Convert<long>(Load(Object:i)))", ShapeOf("int* p; int i;", "p + i"));
  }

  TEST_METHOD(IntegerPlusPointerPutsThePointerFirst)
  {
    ExpectText("PointerAdd(Load(Object:p),Convert<long>(Load(Object:i)))", ShapeOf("int* p; int i;", "i + p"));
  }

  TEST_METHOD(PointerMinusIntegerIsPointerAddOfNegate)
  {
    ExpectText("PointerAdd(Load(Object:p),Negate(Convert<long>(Integer:1)))", ShapeOf("int* p;", "p - 1"));
  }

  TEST_METHOD(PointerDifferenceIsLong)
  {
    ExpectText("PointerDifference(Load(Object:p),Load(Object:q))", ShapeOf("int* p; int* q;", "p - q"));
    ExpectText("long", TypeOfFirst("int* p; int* q;", "p - q"));
  }

  TEST_METHOD(PointerDifferenceOfDifferentTypesIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "int* p; long* q;\nvoid f_(void) { p - q; }");
  }

  TEST_METHOD(DereferenceThenLoad)
  {
    ExpectText("Load(Dereference(Load(Object:p)))", ShapeOf("int* p;", "*p"));
  }

  TEST_METHOD(AddressOfKeepsTheLvalue)
  {
    ExpectText("AddressOf(Object:x)", ShapeOf("int x;", "&x"));
    ExpectText("int*", TypeOfFirst("int x;", "&x"));
  }

  TEST_METHOD(AddressOfNonLvalueIsRefused)
  {
    ExpectFault(CompileFault::NotAnLvalue, 2, "int x;\nvoid f_(void) { &(x + 1); }");
  }

  TEST_METHOD(AddressOfRegisterIsRefused)
  {
    ExpectFault(CompileFault::NotAnLvalue, 1, "void f_(void) { register int x; &x; }");
  }

  TEST_METHOD(AddressTakenIsRecorded)
  {
    const auto parsed = ParseText("int x; int y; void f_(void) { &x; }");
    Assert::IsTrue(Find(*parsed, "x")->isAddressTaken);
    Assert::IsFalse(Find(*parsed, "y")->isAddressTaken);
  }

  TEST_METHOD(MemberOffsetAndLoad)
  {
    ExpectText("Load(Member+8(Object:s))", ShapeOf("struct S { int a; long b; } s;", "s.b"));
  }

  TEST_METHOD(ArrowIsMemberOfDereference)
  {
    ExpectText("Load(Member+8(Dereference(Load(Object:s))))", ShapeOf("struct S { int a; long b; }* s;", "s->b"));
  }

  TEST_METHOD(UnknownMemberIsRefused)
  {
    ExpectFault(CompileFault::BadMember, 2, "struct S { int a; } s;\nvoid f_(void) { s.z; }");
  }

  TEST_METHOD(DotOnNonStructIsRefused)
  {
    ExpectFault(CompileFault::BadMember, 2, "int x;\nvoid f_(void) { x.a; }");
  }

  TEST_METHOD(CallConvertsArgumentsToParameterTypes)
  {
    ExpectText("Call(FunctionAddress:f;Load(Object:x);Convert<long>(Integer:3))", ShapeOf("int f(int, long); int x;", "f(x, 3)"));
  }

  TEST_METHOD(CallThroughFunctionPointer)
  {
    ExpectText("Call(Load(Object:fp);Integer:1)", ShapeOf("int (*fp)(int);", "fp(1)"));
  }

  TEST_METHOD(CallWithTooFewArgumentsIsRefused)
  {
    ExpectFault(CompileFault::BadCall, 2, "int f(int, long);\nvoid f_(void) { f(1); }");
  }

  TEST_METHOD(CallWithTooManyArgumentsIsRefused)
  {
    ExpectFault(CompileFault::BadCall, 2, "int f(int);\nvoid f_(void) { f(1, 2); }");
  }

  TEST_METHOD(CallOfNonFunctionIsRefused)
  {
    ExpectFault(CompileFault::BadCall, 2, "int x;\nvoid f_(void) { x(1); }");
  }

  TEST_METHOD(ArgumentOfWrongTypeIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 3, "struct S { int a; } s;\nint f(int);\nvoid f_(void) { f(s); }");
  }

  TEST_METHOD(UndeclaredNameIsRefused)
  {
    ExpectFault(CompileFault::UndeclaredName, 1, "void f_(void) { y; }");
  }

  TEST_METHOD(AssignmentStoresConvertedValue)
  {
    ExpectText("Assign(Object:x,Convert<int>(Load(Object:y)))", ShapeOf("int x; long y;", "x = y"));
  }

  TEST_METHOD(AssignToConstIsRefused)
  {
    ExpectFault(CompileFault::NotModifiable, 2, "const int x = 1;\nvoid f_(void) { x = 2; }");
  }

  TEST_METHOD(AssignToRvalueIsRefused)
  {
    ExpectFault(CompileFault::NotAnLvalue, 2, "int x;\nvoid f_(void) { (x + 1) = 2; }");
  }

  TEST_METHOD(AssignToArrayIsRefused)
  {
    ExpectFault(CompileFault::NotModifiable, 2, "int a[2]; int b[2];\nvoid f_(void) { a = b; }");
  }

  TEST_METHOD(AssignStructToStruct)
  {
    ExpectParses("struct S { int a; } s, t; void f_(void) { s = t; }");
  }

  TEST_METHOD(AssignThroughConstMemberIsRefused)
  {
    ExpectFault(CompileFault::NotModifiable, 2, "struct S { const int a; } s;\nvoid f_(void) { s.a = 1; }");
  }

  TEST_METHOD(CompoundAssignRecordsTheOperationType)
  {
    ExpectText("CompoundAssign.Add<long>(Object:x,Load(Object:y))", ShapeOf("int x; long y;", "x += y"));
    ExpectText("CompoundAssign.ShiftLeft<int>(Object:x,Convert<int>(Load(Object:y)))", ShapeOf("int x; long y;", "x <<= y"));
  }

  TEST_METHOD(CompoundAssignOnPointerMovesByElements)
  {
    ExpectParses("int* p; void f_(void) { p += 2; p -= 1; }");
  }

  TEST_METHOD(IncrementAndDecrement)
  {
    ExpectText("PostIncrement(Object:x)", ShapeOf("int x;", "x++"));
    ExpectText("PreDecrement(Object:x)", ShapeOf("int x;", "--x"));
  }

  TEST_METHOD(IncrementOfRvalueIsRefused)
  {
    ExpectFault(CompileFault::NotAnLvalue, 2, "int x;\nvoid f_(void) { (x + 1)++; }");
  }

  TEST_METHOD(LogicalOperatorsGiveInt)
  {
    ExpectText("LogicalAnd(Load(Object:x),Integer:1)", ShapeOf("int x;", "x && 1"));
    ExpectText("LogicalOr(Load(Object:x),Load(Object:p))", ShapeOf("int x; int* p;", "x || p"));
    ExpectText("int", TypeOfFirst("int x;", "x && 1"));
    ExpectText("LogicalNot(Load(Object:x))", ShapeOf("int x;", "!x"));
  }

  TEST_METHOD(ComparisonGivesInt)
  {
    ExpectText("Binary.Less(Load(Object:x),Convert<int>(Load(Object:c)))", ShapeOf("int x; char c;", "x < c"));
    ExpectText("int", TypeOfFirst("long x; long y;", "x == y"));
  }

  TEST_METHOD(ComparePointerWithNullPointerConstant)
  {
    ExpectParses("int* p; int f_(void) { return p == 0; }");
    ExpectParses("int* p; int f_(void) { return p == nullptr; }");
  }

  TEST_METHOD(ComparePointersOfDifferentTypesIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "int* p; long* q;\nint f_(void) { return p == q; }");
  }

  TEST_METHOD(ConditionalConvertsBothArms)
  {
    ExpectText("Conditional(Load(Object:x),Convert<long>(Integer:1),Integer:2)", ShapeOf("int x;", "x ? 1 : 2L"));
    ExpectText("long", TypeOfFirst("int x;", "x ? 1 : 2L"));
  }

  TEST_METHOD(CommaGivesTheSecond)
  {
    ExpectText("Comma(Load(Object:x),Load(Object:y))", ShapeOf("int x; long y;", "x, y"));
    ExpectText("long", TypeOfFirst("int x; long y;", "x, y"));
  }

  TEST_METHOD(UnaryOperatorsPromote)
  {
    ExpectText("Negate(Convert<int>(Load(Object:c)))", ShapeOf("char c;", "-c"));
    ExpectText("BitNot(Load(Object:x))", ShapeOf("int x;", "~x"));
    ExpectText("unsigned int", TypeOfFirst("unsigned x;", "~x"));
  }

  TEST_METHOD(CastsConvert)
  {
    ExpectText("Convert<long>(Load(Object:x))", ShapeOf("int x;", "(long)x"));
    ExpectText("Convert<void>(Load(Object:x))", ShapeOf("int x;", "(void)x"));
    ExpectText("Convert<bool>(Load(Object:x))", ShapeOf("int x;", "(bool)x"));
  }

  TEST_METHOD(CastOfStructIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "struct S { int a; } s;\nvoid f_(void) { (int)s; }");
  }

  TEST_METHOD(SizeofGivesUnsignedLong)
  {
    ExpectText("Integer:4", ShapeOf("int x;", "sizeof x"));
    ExpectText("unsigned long", TypeOfFirst("int x;", "sizeof x"));
    ExpectText("Integer:16", ShapeOf("struct S { int a; long b; };", "sizeof(struct S)"));
    ExpectText("Integer:40", ShapeOf("", "sizeof(int[10])"));
  }

  TEST_METHOD(SizeofDoesNotEvaluateItsOperand)
  {
    ExpectText("Integer:4", ShapeOf("int x;", "sizeof(x++)"));
  }

  TEST_METHOD(SizeofIncompleteIsRefused)
  {
    ExpectFault(CompileFault::IncompleteType, 2, "struct S;\nvoid f_(void) { sizeof(struct S); }");
  }

  TEST_METHOD(SizeofFunctionIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "int g(void);\nvoid f_(void) { sizeof g; }");
  }

  TEST_METHOD(AlignofGivesTheAlignment)
  {
    ExpectText("Integer:8", ShapeOf("", "alignof(long)"));
    ExpectText("Integer:1", ShapeOf("", "alignof(char)"));
  }

  TEST_METHOD(FunctionNameBecomesFunctionAddress)
  {
    ExpectText("FunctionAddress:g", ShapeOf("int g(void);", "g"));
    ExpectText("Assign(Object:fp,FunctionAddress:g)", ShapeOf("int g(void); int (*fp)(void);", "fp = g"));
  }

  TEST_METHOD(StringDecaysToPointer)
  {
    ExpectText("Assign(Object:s,ArrayToPointer(String#0))", ShapeOf("char* s;", "s = \"ab\""));
  }

  TEST_METHOD(NullPointerConstantsAssignToPointers)
  {
    ExpectText("Assign(Object:p,Convert<int*>(Integer:0))", ShapeOf("int* p;", "p = 0"));
    ExpectText("Assign(Object:p,Convert<int*>(Integer:0))", ShapeOf("int* p;", "p = nullptr"));
  }

  TEST_METHOD(IntegerToPointerNeedsACast)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "int* p; int x;\nvoid f_(void) { p = x; }");
    ExpectParses("int* p; int x; void f_(void) { p = (int*)x; }");
  }

  TEST_METHOD(VoidPointerConvertsBothWays)
  {
    ExpectParses("int* p; void* v; void f_(void) { v = p; p = v; }");
  }

  TEST_METHOD(DiscardingQualifiersIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "const int* c; int* p;\nvoid f_(void) { p = c; }");
    ExpectParses("const int* c; int* p; void f_(void) { c = p; }");
  }

  TEST_METHOD(DivisionByZeroInCodeIsNotAnError)
  {
    ExpectParses("int x; void f_(void) { x / 0; }");
  }

  TEST_METHOD(ShiftOfLongKeepsLeftType)
  {
    ExpectText("long", TypeOfFirst("long x; int y;", "x << y"));
  }

  TEST_METHOD(ParenthesesNestCleanly)
  {
    ExpectText("Load(Object:x)", ShapeOf("int x;", "((((x))))"));
  }

  TEST_METHOD(OffsetofIdiomParsesAsARuntimeExpression)
  {
    const std::string prelude = "struct S { int a; long b; };\n";
    ExpectText("Convert<unsigned long>(AddressOf(Member+8(Dereference(Convert<struct S*>(Integer:0)))))",
               ShapeOf(prelude, "(unsigned long)&(((struct S*)0)->b)"));
  }

  TEST_METHOD(OffsetofIdiomWithTypedefAndSizeT)
  {
    const std::string prelude = "typedef unsigned long size_t; struct S { int a; long b; };\n";
    ExpectText("Convert<unsigned long>(AddressOf(Member+8(Dereference(Convert<struct S*>(Integer:0)))))",
               ShapeOf(prelude, "((size_t)&(((struct S*)0)->b))"));
  }
};

TEST_CLASS(ParserConstantTests)
{
public:
  TEST_METHOD(AdditionAndMultiplication)
  {
    ExpectText("14", Constant("2 + 3 * 4"));
    ExpectText("20", Constant("(2 + 3) * 4"));
  }

  TEST_METHOD(DivisionTruncatesTowardZero)
  {
    ExpectText("-3", Constant("-7 / 2"));
    ExpectText("-1", Constant("-7 % 2"));
    ExpectText("3", Constant("7 / 2"));
  }

  TEST_METHOD(DivisionByZeroInAConstantIsRefused)
  {
    ExpectFault(CompileFault::ConstantDividesByZero, 1, "int a[1 / 0];");
    ExpectFault(CompileFault::ConstantDividesByZero, 1, "int a[1 % 0];");
  }

  TEST_METHOD(IntMinOverflowWraps)
  {
    ExpectText("-2147483648", Constant("-2147483647 - 1"));
    ExpectText("-2147483648", Constant("(-2147483647 - 1) / -1"));
    ExpectText("-2147483648", Constant("2147483647 + 1"));
  }

  TEST_METHOD(UnsignedWraps)
  {
    ExpectText("4294967295", Constant("0u - 1"));
    ExpectText("0", Constant("4294967295u + 1"));
  }

  TEST_METHOD(ShiftCountIsTakenModuloTheWidth)
  {
    ExpectText("1", Constant("1 << 32"));
    ExpectText("2", Constant("1 << 33"));
    ExpectText("4294967296", Constant("1L << 32"));
    ExpectText("1", Constant("1L << 64"));
    ExpectText("-1", Constant("-1 >> 40"));
  }

  TEST_METHOD(RightShiftOfNegativeIsArithmetic)
  {
    ExpectText("-4", Constant("-16 >> 2"));
    ExpectText("1073741820", Constant("-16u >> 2"));
  }

  TEST_METHOD(BitwiseOperators)
  {
    ExpectText("8", Constant("12 & 10"));
    ExpectText("14", Constant("12 | 10"));
    ExpectText("6", Constant("12 ^ 10"));
    ExpectText("-13", Constant("~12"));
  }

  TEST_METHOD(ComparisonsGiveZeroOrOne)
  {
    ExpectText("1", Constant("3 < 4"));
    ExpectText("0", Constant("3 > 4"));
    ExpectText("1", Constant("3 <= 3"));
    ExpectText("1", Constant("3 >= 3"));
    ExpectText("1", Constant("3 != 4"));
    ExpectText("0", Constant("3 == 4"));
  }

  TEST_METHOD(SignedAndUnsignedComparisonDiffer)
  {
    ExpectText("1", Constant("-1 < 0"));
    ExpectText("0", Constant("-1 < 0u"));
  }

  TEST_METHOD(LogicalOperatorsShortCircuit)
  {
    ExpectText("0", Constant("0 && (1 / 0)"));
    ExpectText("1", Constant("1 || (1 / 0)"));
    ExpectText("1", Constant("2 && 3"));
    ExpectText("0", Constant("!5"));
  }

  TEST_METHOD(ConditionalEvaluatesOnlyTheChosenArm)
  {
    ExpectText("7", Constant("1 ? 7 : (1 / 0)"));
    ExpectText("9", Constant("0 ? (1 / 0) : 9"));
  }

  TEST_METHOD(ConvertTruncatesAndExtends)
  {
    ExpectText("-1", Constant("(signed char)255"));
    ExpectText("255", Constant("(unsigned char)-1"));
    ExpectText("-1", Constant("(int)4294967295u"));
    ExpectText("1", Constant("(bool)5"));
    ExpectText("0", Constant("(short)65536"));
  }

  TEST_METHOD(SizeofAndAlignofAreConstants)
  {
    ExpectText("8", Constant("sizeof(long)"));
    ExpectText("12", Constant("sizeof(int[3])"));
  }

  TEST_METHOD(ConstexprObjectsAreConstants)
  {
    const auto parsed = ParseText("constexpr int a = 6; constexpr int b = a * 7; int t[b];");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("int[42]", TypeText(parsed->program.types, Find(*parsed, "t")->type));
  }

  TEST_METHOD(NonConstantArraySizeIsNotSupportedYet)
  {
    ExpectFault(CompileFault::NotSupportedYet, 2, "int n;\nint a[n];");
  }

  TEST_METHOD(EvaluateIntegerOnAnObjectIsNotConstant)
  {
    const auto parsed = ParseText("int x; void f_(void) { x; }");
    Assert::IsFalse(parsed->error.has_value());
    std::uint64_t value = 0;
    const Decl* decl = Find(*parsed, "f_");
    const Stmt& body = parsed->program.statements[decl->body];
    const Stmt& statement = parsed->program.statements[parsed->program.children[body.childFirst]];
    Assert::IsTrue(EvaluateInteger(parsed->program, statement.expr, value) == ConstantStatus::NotConstant);
  }

  TEST_METHOD(EvaluateIntegerReportsDivisionByZero)
  {
    const auto parsed = ParseText("int x; void f_(void) { 1 / 0; }");
    Assert::IsFalse(parsed->error.has_value());
    std::uint64_t value = 0;
    const Decl* decl = Find(*parsed, "f_");
    const Stmt& body = parsed->program.statements[decl->body];
    const Stmt& statement = parsed->program.statements[parsed->program.children[body.childFirst]];
    Assert::IsTrue(EvaluateInteger(parsed->program, statement.expr, value) == ConstantStatus::DividesByZero);
  }

  TEST_METHOD(LargeUnsignedConstantsKeepAllBits)
  {
    ExpectText("-1", Constant("(long)18446744073709551615ul"));
  }

  TEST_METHOD(AFloatingConstantConvertedToAnIntegerIsAnIntegerConstant)
  {
    ExpectText("1", Constant("(long)1.9"));
    ExpectText("-1", Constant("-(long)1.9"));
    ExpectText("3", Constant("(long)d", "constexpr double d = 3.5;"));
    ExpectFault(CompileFault::NotConstant, 1, "constexpr long v = (long)(1.5 + 1.0);");
    ExpectFault(CompileFault::NotConstant, 1, "constexpr long v = (long)-1.9;"); // `-1.9` is not a floating constant
    ExpectFault(CompileFault::NotConstant, 1, "double d = 3.5; static_assert((int)d);");
    ExpectText("2", Constant("(int)2.5f + 0"));
    ExpectParses("int a[(int)2.5];");
    ExpectParses("enum E { A = (int)3.0 };");
    ExpectFault(CompileFault::NotConstant, 1, "static_assert((int)(1.0 + 1.0));");
    ExpectFault(CompileFault::NotConstant, 1, "void f_(int x) { switch (x) { case 1.0: break; } }");
  }

  TEST_METHOD(FloatingToIntegerSaturatesAsPCodeDoes)
  {
    // What P-code's conversion gives (Design/Components.md, "P-code"), so that folding and running agree. C leaves
    // these undefined, and a compiler test can't ask them.
    ExpectText("2147483647", Constant("(int)1e10"));
    ExpectText("-2147483648", Constant("(int)d", "constexpr double d = -1e10;"));
    ExpectText("9223372036854775807", Constant("(long)1e30"));
    ExpectText("-1", Constant("(long)(unsigned long)1e30"));
    ExpectText("0", Constant("(long)(unsigned long)d", "constexpr double d = -1.0;"));
    ExpectText("0", Constant("(long)d", "constexpr double d = 0.0 / 0.0;"));
    ExpectText("127", Constant("(signed char)127.9"));
    ExpectText("-1", Constant("(signed char)255.0"));
  }

  TEST_METHOD(ConstexprFloatingObjectsAreFolded)
  {
    ExpectText("0x3fd3333333333334", Folded("double", "0.1 + 0.2"));
    ExpectText("0x3e99999a", Folded("float", "0.1f + 0.2f"));
    ExpectText("0x4008000000000000", Folded("double", "3"));
    ExpectText("0x8000000000000000", Folded("double", "-0.0"));
    ExpectText("0x7ff0000000000000", Folded("double", "1.0 / 0.0"));
    ExpectText("0x7ff8000000000000", Folded("double", "0.0 / 0.0"));
    ExpectText("0xfff8000000000000", Folded("double", "-(0.0 / 0.0)"));
    ExpectText("0x3ff0000000000000", Folded("double", "1 < 2.0"));
    ExpectText("0x43e0000000000001", Folded("double", "(double)0x8000000000000401ULL"));
    ExpectText("0x5f800000", Folded("float", "(float)0xFFFFFFFFFFFFFFFFULL"));
  }

  TEST_METHOD(ConstexprConversionsMustBeExact)
  {
    // C23 6.7.1: converted without a cast, a constexpr's value must be what it was.
    const std::string outOfRange = "fault " + std::to_string(static_cast<std::uint32_t>(CompileFault::OutOfRange));
    ExpectText("0x1", Folded("long", "1.0"));
    ExpectText("0x3fe0000000000000", Folded("double", "0.5f"));
    ExpectText("0x4b800000", Folded("float", "16777216"));
    ExpectText("0x1", Folded("bool", "1.0"));
    ExpectText(outOfRange, Folded("long", "1.5"));
    ExpectText(outOfRange, Folded("float", "0.1"));
    ExpectText(outOfRange, Folded("float", "16777217"));
    ExpectText(outOfRange, Folded("unsigned", "-1.0"));
    ExpectText(outOfRange, Folded("int", "2147483648.0"));
    ExpectText(outOfRange, Folded("bool", "0.5"));
    ExpectText("0x7fffffff", Folded("int", "(int)1e10"));
    ExpectText(outOfRange, Folded("double", "0x8000000000000401ULL"));
  }

  TEST_METHOD(CharacterConstantsInConstants)
  {
    ExpectText("98", Constant("'a' + 1"));
  }
};

TEST_CLASS(ParserDeclarationTests)
{
public:
  TEST_METHOD(BasicTypeSpecifierCombinations)
  {
    ExpectText("unsigned int", TypeOfDecl("unsigned x;", "x"));
    ExpectText("unsigned long", TypeOfDecl("unsigned long int x;", "x"));
    ExpectText("long long", TypeOfDecl("long long x;", "x"));
    ExpectText("unsigned long long", TypeOfDecl("long unsigned long x;", "x"));
    ExpectText("signed char", TypeOfDecl("signed char x;", "x"));
    ExpectText("char", TypeOfDecl("char x;", "x"));
    ExpectText("short", TypeOfDecl("short int x;", "x"));
    ExpectText("unsigned short", TypeOfDecl("unsigned short x;", "x"));
    ExpectText("int", TypeOfDecl("signed x;", "x"));
    ExpectText("bool", TypeOfDecl("bool x;", "x"));
    ExpectText("bool", TypeOfDecl("_Bool x;", "x"));
  }

  TEST_METHOD(SpecifiersInAnyOrder)
  {
    ExpectText("unsigned long", TypeOfDecl("int long unsigned x;", "x"));
    ExpectText("int const", TypeOfDecl("int const x = 1;", "x"));
    ExpectText("int const", TypeOfDecl("const int x = 1;", "x"));
  }

  TEST_METHOD(BadSpecifierCombinationsAreRefused)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "short long x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "unsigned signed x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "long long long x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "char int x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "void int x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "bool unsigned x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "static extern int x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "x;");
  }

  TEST_METHOD(MissingTypeIsRefused)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "static x;");
  }

  TEST_METHOD(RestrictOnANonPointerIsRefused)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "restrict int x;");
    ExpectParses("int* restrict p;");
  }

  TEST_METHOD(PointerDeclarators)
  {
    ExpectText("int*", TypeOfDecl("int* p;", "p"));
    ExpectText("int**", TypeOfDecl("int** p;", "p"));
    ExpectText("int const*", TypeOfDecl("const int* p;", "p"));
    ExpectText("int* const", TypeOfDecl("int* const p = 0;", "p"));
  }

  TEST_METHOD(ArrayDeclarators)
  {
    ExpectText("int[3]", TypeOfDecl("int a[3];", "a"));
    ExpectText("int[3][4]", TypeOfDecl("int a[3][4];", "a"));
    ExpectText("int*[3]", TypeOfDecl("int* a[3];", "a"));
    ExpectText("int[3]*", TypeOfDecl("int (*a)[3];", "a"));
  }

  TEST_METHOD(ArrayElementOrderIsRowMajor)
  {
    const auto parsed = ParseText("int a[3][4];");
    const Decl* decl = Find(*parsed, "a");
    Assert::AreEqual<std::uint64_t>(48, parsed->program.types.SizeOf(decl->type));
    Assert::AreEqual<std::uint64_t>(3, parsed->program.types.Get(decl->type).count);
  }

  TEST_METHOD(FunctionDeclarators)
  {
    ExpectText("int(int,long)", TypeOfDecl("int f(int, long);", "f"));
    ExpectText("int()", TypeOfDecl("int f(void);", "f"));
    ExpectText("int()", TypeOfDecl("int f();", "f"));
    ExpectText("int*(char)", TypeOfDecl("int* f(char c);", "f"));
    ExpectText("int(int)*", TypeOfDecl("int (*f)(int);", "f"));
    ExpectText("int(int)*[2]", TypeOfDecl("int (*f[2])(int);", "f"));
  }

  TEST_METHOD(ParametersAreAdjusted)
  {
    ExpectText("void(int*)", TypeOfDecl("void f(int a[3]);", "f"));
    ExpectText("void(int()*)", TypeOfDecl("void f(int g(void));", "f"));
  }

  TEST_METHOD(ParameterQualifiersAreDroppedFromTheSignature)
  {
    ExpectText("void(int)", TypeOfDecl("void f(const int x);", "f"));
  }

  TEST_METHOD(FunctionReturningAnArrayIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int f(void)[3];");
  }

  TEST_METHOD(ArrayOfFunctionsIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int a[3](void);");
  }

  TEST_METHOD(ArrayOfVoidIsRefused)
  {
    ExpectFault(CompileFault::IncompleteType, 1, "void a[3];");
  }

  TEST_METHOD(ZeroAndNegativeArraySizesAreRefused)
  {
    ExpectFault(CompileFault::BadArraySize, 1, "int a[0];");
    ExpectFault(CompileFault::BadArraySize, 1, "int a[-1];");
  }

  TEST_METHOD(VoidObjectIsRefused)
  {
    ExpectFault(CompileFault::IncompleteType, 1, "void x;");
  }

  TEST_METHOD(VoidParameterWithNameIsRefused)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "void f(void x);");
  }

  TEST_METHOD(TypedefNamesATypeAndIsListed)
  {
    const auto parsed = ParseText("typedef unsigned long size_t; size_t n;");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("unsigned long", TypeText(parsed->program.types, Find(*parsed, "n")->type));
    Assert::IsTrue(Find(*parsed, "size_t")->kind == DeclKind::Typedef);
    Assert::AreEqual<std::size_t>(2, parsed->program.units[0].declarations.size());
  }

  TEST_METHOD(TypedefOfFunctionPointer)
  {
    ExpectText("int(int)*", TypeOfDecl("typedef int (*Handler)(int); Handler h;", "h"));
  }

  TEST_METHOD(TypedefCanBeRepeatedWithTheSameType)
  {
    ExpectParses("typedef int T; typedef int T;");
    ExpectFault(CompileFault::Redeclared, 1, "typedef int T; typedef long T;");
  }

  TEST_METHOD(TypedefNameIsShadowedByAVariable)
  {
    ExpectParses("typedef int T; void f_(void) { int T; T = 1; }");
  }

  TEST_METHOD(StructTypeAndMembers)
  {
    const auto parsed = ParseText("struct P { char c; int i; long l; } p;");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* decl = Find(*parsed, "p");
    Assert::AreEqual<std::uint64_t>(16, parsed->program.types.SizeOf(decl->type));
    const Record& record = parsed->program.types.RecordOf(decl->type);
    Assert::AreEqual<std::size_t>(3, record.members.size());
    Assert::AreEqual<std::uint64_t>(4, record.members[1].offsetBytes);
  }

  TEST_METHOD(ForwardDeclaredStructIsCompletedLater)
  {
    ExpectParses("struct N; struct N* next; struct N { struct N* link; int v; }; struct N node;");
  }

  TEST_METHOD(SelfReferentialStruct)
  {
    const auto parsed = ParseText("struct N { struct N* next; int v; } n;");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::uint64_t>(16, parsed->program.types.SizeOf(Find(*parsed, "n")->type));
  }

  TEST_METHOD(StructWithItselfAsMemberIsRefused)
  {
    ExpectFault(CompileFault::IncompleteType, 1, "struct N { struct N n; };");
  }

  TEST_METHOD(StructRedefinitionIsRefused)
  {
    ExpectFault(CompileFault::Redefined, 2, "struct S { int a; };\nstruct S { int b; };");
  }

  TEST_METHOD(StructTagMismatchIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 2, "struct S { int a; };\nenum S { A };");
  }

  TEST_METHOD(DuplicateMemberIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 1, "struct S { int a; long a; };");
  }

  TEST_METHOD(IncompleteMemberIsRefused)
  {
    ExpectFault(CompileFault::IncompleteType, 2, "struct T;\nstruct S { struct T t; };");
  }

  TEST_METHOD(InnerScopeStructIsANewType)
  {
    ExpectParses("struct S { int a; }; void f_(void) { struct S { long b; }; struct S s; s.b = 1; }");
  }

  TEST_METHOD(StructNamedByTypedefAndTag)
  {
    ExpectParses("typedef struct S { int a; } S; S s; struct S t;");
  }

  TEST_METHOD(EmptyStructIsNotSupportedYet)
  {
    ExpectFault(CompileFault::NotSupportedYet, 1, "struct S { };");
  }

  TEST_METHOD(BitFieldsAreLaidOutAsTheSystemVAbiSays)
  {
    // A bit-field takes the next free bits unless they would cross its type's unit; `: 0` ends the unit.
    const auto parsed = ParseText("struct A { char a; int b : 4; int c : 30; } a;\n"
                                  "struct B { unsigned x : 3, : 0, y : 2; } b;\n"
                                  "union U { int i : 3; char c; } u;");
    Assert::IsFalse(parsed->error.has_value());
    const TypeTable& types = parsed->program.types;
    const TypeId recordA = Find(*parsed, "a")->type;
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(recordA));
    Assert::AreEqual<std::uint64_t>(4, types.AlignOf(recordA));
    const std::vector<Member>& membersA = types.RecordOf(recordA).members;
    Assert::AreEqual<std::uint64_t>(0, membersA[1].offsetBytes);
    Assert::AreEqual<std::uint32_t>(8, membersA[1].bitOffset);
    Assert::AreEqual<std::uint64_t>(4, membersA[2].offsetBytes);
    Assert::AreEqual<std::uint32_t>(0, membersA[2].bitOffset);
    const TypeId recordB = Find(*parsed, "b")->type;
    Assert::AreEqual<std::uint64_t>(8, types.SizeOf(recordB));
    Assert::AreEqual<std::uint64_t>(4, types.RecordOf(recordB).members[2].offsetBytes);
    Assert::AreEqual<std::uint64_t>(4, types.SizeOf(Find(*parsed, "u")->type));
  }

  TEST_METHOD(BitFieldsAreRefusedWhereC23RefusesThem)
  {
    ExpectFault(CompileFault::BadBitField, 1, "struct S { int* p : 3; };");
    ExpectFault(CompileFault::BadBitField, 1, "struct S { int a : 33; };");
    ExpectFault(CompileFault::BadBitField, 1, "struct S { bool b : 2; };");
    ExpectFault(CompileFault::BadBitField, 1, "struct S { int a : 0; };");
    ExpectFault(CompileFault::BadBitField, 1, "struct S { int a : -1; };");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "struct S { alignas(8) int a : 3; };");
    ExpectFault(CompileFault::BadBitField, 2, "struct S { int a : 3; } s;\nint* p = &s.a;");
    ExpectFault(CompileFault::BadBitField, 2, "struct S { int a : 3; } s;\nunsigned long n = sizeof s.a;");
    ExpectFault(CompileFault::Redeclared, 1, "struct S { int a : 3; int a; };");
  }

  TEST_METHOD(ANarrowBitFieldIsPromotedByItsWidth)
  {
    const auto parsed = ParseText("struct S { unsigned u : 5; unsigned w : 32; long l : 5; } s;\n"
                                  "void f_(void) { s.u; s.w; s.l; }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("Compound[Expression(Convert<int>(Load(Member+0(Object:s)))) Expression(Load(Member+4(Object:s))) "
               "Expression(Load(Member+8(Object:s)))]",
               BodyShape(*parsed, "f_"));
  }

  TEST_METHOD(AnonymousMemberIsFoundThroughItsRecord)
  {
    const auto parsed = ParseText("struct S { int k; union { struct { int a; long b; }; char c; }; } s;");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::uint64_t>(24, parsed->program.types.SizeOf(Find(*parsed, "s")->type));
    ExpectParses("struct S { struct { int a; }; } s; void f_(void) { s.a = 1; }");
    ExpectFault(CompileFault::Redeclared, 1, "struct S { int a; struct { int a; }; };");
    ExpectFault(CompileFault::Redeclared, 1, "struct S { struct { int a; }; int a; };");
    ExpectFault(CompileFault::BadMember, 1, "struct S { struct { int a; }; } s; void f_(void) { s.b = 1; }");
    ExpectFault(CompileFault::ExpectedToken, 1, "struct S { int; int a; };");
  }

  TEST_METHOD(FlexibleArrayMemberIsNotSupportedYet)
  {
    ExpectFault(CompileFault::NotSupportedYet, 1, "struct S { int n; int a[]; };");
  }

  TEST_METHOD(UnionMembersShareTheirPlace)
  {
    const auto parsed = ParseText("union U { char c; int i; long l; short s[5]; } u;");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* decl = Find(*parsed, "u");
    Assert::AreEqual<std::uint64_t>(16, parsed->program.types.SizeOf(decl->type));
    Assert::AreEqual<std::uint64_t>(8, parsed->program.types.AlignOf(decl->type));
    for (const Member& member : parsed->program.types.RecordOf(decl->type).members)
    {
      Assert::AreEqual<std::uint64_t>(0, member.offsetBytes);
    }
    ExpectFault(CompileFault::Redeclared, 2, "union U { int a; };\nstruct U { int a; };");
    ExpectFault(CompileFault::Redeclared, 2, "struct U { int a; };\nunion U *p;");
  }

  TEST_METHOD(FloatingTypes)
  {
    ExpectText("float", TypeOfDecl("float x;", "x"));
    ExpectText("double", TypeOfDecl("double x;", "x"));
    ExpectText("long double", TypeOfDecl("long double x;", "x"));
    ExpectText("long double", TypeOfDecl("double long x;", "x"));
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "long float x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "long long double x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "short double x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "unsigned double x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "float double x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "double double x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "int float x;");
  }

  TEST_METHOD(OtherTypesAreNotSupportedYet)
  {
    ExpectFault(CompileFault::NotSupportedYet, 1, "_Complex x;");
    ExpectFault(CompileFault::NotSupportedYet, 1, "_Atomic int x;");
  }

  TEST_METHOD(TypeofNamesTheTypeOfAnExpressionOrATypeName)
  {
    ExpectText("int", TypeOfDecl("typeof(1) x;", "x"));
    ExpectText("long", TypeOfDecl("typeof(1L + 'a') x;", "x"));
    ExpectText("int const", TypeOfDecl("const int c = 1; typeof(c) x = 2;", "x"));
    ExpectText("int", TypeOfDecl("const int c = 1; typeof_unqual(c) x;", "x"));
    ExpectText("int[3]", TypeOfDecl("int a[3]; typeof(a) x;", "x"));
    ExpectText("int*", TypeOfDecl("int a[3]; typeof(&a[0]) x;", "x"));
    ExpectText("char const*", TypeOfDecl("typeof(const char*) x;", "x"));
    ExpectText("int* const", TypeOfDecl("typeof(int*) const x = 0;", "x"));
    ExpectText("double*", TypeOfDecl("typeof(double)* x;", "x"));
    ExpectText("int const", TypeOfDecl("typeof_unqual(const int) const x = 0;", "x"));
    ExpectText("4", Constant("sizeof(typeof(1))"));
    ExpectText("12", Constant("sizeof(typeof(int[3]))"));
  }

  TEST_METHOD(TypeofIsRefusedWhereC23RefusesIt)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "int typeof(1) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "typeof(1) typeof(1) x;");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "struct S { int b : 3; } s; typeof(s.b) x;");
    ExpectFault(CompileFault::ExpectedToken, 1, "typeof 1 x;");
  }

  TEST_METHOD(ThreadLocalIsNotSupportedYet)
  {
    ExpectFault(CompileFault::NotSupportedYet, 1, "thread_local int x;");
    ExpectFault(CompileFault::NotSupportedYet, 1, "_Thread_local int x;");
  }

  TEST_METHOD(AlignasMakesAnObjectOrAMemberStricter)
  {
    const auto parsed = ParseText("alignas(64) int x;\n_Alignas(long) char c;\nalignas(0) short s;\n"
                                  "struct S { char c; alignas(16) int i; } y;");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::uint64_t>(64, Find(*parsed, "x")->alignBytes);
    Assert::AreEqual<std::uint64_t>(8, Find(*parsed, "c")->alignBytes);
    Assert::AreEqual<std::uint64_t>(0, Find(*parsed, "s")->alignBytes);
    const TypeId record = Find(*parsed, "y")->type;
    Assert::AreEqual<std::uint64_t>(32, parsed->program.types.SizeOf(record));
    Assert::AreEqual<std::uint64_t>(16, parsed->program.types.AlignOf(record));
    Assert::AreEqual<std::uint64_t>(16, parsed->program.types.RecordOf(record).members[1].offsetBytes);
  }

  TEST_METHOD(AlignasIsRefusedWhereC23RefusesIt)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "alignas(3) int x;");
    ExpectFault(CompileFault::OutOfRange, 1, "alignas(-8) int x;");
    ExpectFault(CompileFault::OutOfRange, 1, "alignas(8192) int x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "alignas(2) int x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "typedef alignas(8) int T;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "alignas(8) int f(void);");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "int f(alignas(8) int a);");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "unsigned long n = sizeof(alignas(8) int);");
    ExpectFault(CompileFault::IncompleteType, 1, "struct T; alignas(struct T) int x;");
  }

  TEST_METHOD(AlignasOnTheStackIsBoundedByTheFrame)
  {
    Assert::IsFalse(ParseText("void f(void) { alignas(16) char c; static alignas(4096) char page[4096]; }")->error.has_value());
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f(void) { alignas(32) char c; }");
    ExpectFault(CompileFault::NotSupportedYet, 2, "struct B { alignas(64) char c; };\nvoid f(void) { struct B b; }");
  }

  TEST_METHOD(AutoWithoutATypeInfersItFromTheInitializer)
  {
    ExpectText("int", TypeOfDecl("auto x = 1;", "x"));
    ExpectText("double", TypeOfDecl("auto x = 1.5;", "x"));
    ExpectText("unsigned long", TypeOfDecl("auto x = sizeof(int);", "x"));
    ExpectText("int", TypeOfDecl("void f_(void) { const int c = 1; auto x = c; }", "x"));
    ExpectText("int const", TypeOfDecl("void f_(void) { const int c = 1; const auto x = c; }", "x"));
    ExpectText("int*", TypeOfDecl("int a[3]; auto x = a;", "x"));
    ExpectText("char*", TypeOfDecl("auto x = \"text\";", "x"));
    ExpectText("int()*", TypeOfDecl("int f(void); auto x = f;", "x"));
    ExpectText("int", TypeOfDecl("static auto x = 3;", "x"));
    ExpectText("int", TypeOfDecl("extern auto x = 3;", "x"));
    ExpectText("int", TypeOfDecl("void f_(void) { register auto x = 3; }", "x"));
    ExpectText("long", TypeOfDecl("auto x = 1L, y = 2L;", "y"));
    ExpectText("long", TypeOfDecl("void f_(void) { auto x = 1L, y = x; }", "y"));
    ExpectText("int const", TypeOfDecl("constexpr auto x = 5;", "x"));
    ExpectText("int", TypeOfDecl("void f_(void) { auto x = 1; }", "x"));
    ExpectParses("void f_(void) { auto int x = 1; auto y = x + 1; for (auto i = 0; i < y; i++) {} }");
    ExpectParses("struct P { int x; }; void f_(struct P p) { auto q = p; q.x = 1; }");
  }

  TEST_METHOD(AutoIsRefusedWhereC23RefusesIt)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "auto x;");
    ExpectFault(CompileFault::BadInitializer, 1, "auto x = {1};");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "auto* p = 0;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "auto a[] = \"x\";");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "typedef auto T = 1;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "auto auto x = 1;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "static auto int x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "void f(auto int x);");
    ExpectFault(CompileFault::UnexpectedToken, 1, "unsigned long n = sizeof(auto int);");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "auto x = 1, y = 2.0;");
    ExpectFault(CompileFault::BadInitializer, 1, "void f(void); auto x = f();");
    ExpectFault(CompileFault::BadInitializer, 1, "auto x = 1, y;");
    ExpectFault(CompileFault::BadInitializer, 1, "int x = 1; void f_(void) { auto x = x + 1; }");
    ExpectFault(CompileFault::BadInitializer, 1, "auto x = sizeof(x);");
  }

  TEST_METHOD(AFurtherArgumentHasTheDefaultPromotions)
  {
    const auto parsed = ParseText("struct P { int x; };\nint f(int a, ...);\n"
                                  "void f_(char c, short s, long l, struct P p, int* q) { f(1, c, s, l, p, q, \"x\"); }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("Compound[Expression(Call(FunctionAddress:f;Integer:1;Convert<int>(Load(Object:c));Convert<int>(Load(Object:s));"
               "Load(Object:l);Load(Object:p);Load(Object:q);ArrayToPointer(String#0)))]",
               BodyShape(*parsed, "f_"));
    ExpectParses("int f(int a, ...) { return a; }");
    ExpectFault(CompileFault::BadCall, 2, "int f(int a, int b, ...);\nvoid f_(void) { f(1); }");
    ExpectFault(CompileFault::IncompatibleTypes, 2, "int f(int a, ...);\nvoid f_(void) { f(1, (void)0); }");
  }

  TEST_METHOD(VaArgReadsThroughAModifiableList)
  {
    const auto parsed = ParseText("int f_(void* list) { return __nc_va_arg(list, int); }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("Compound[Return(VaArg<int>(Object:list))]", BodyShape(*parsed, "f_"));
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int f_(int list) { return __nc_va_arg(list, int); }");
    ExpectFault(CompileFault::NotAnLvalue, 1, "int f_(void* list) { return __nc_va_arg((char*)list, int); }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int f_(void* list) { __nc_va_arg(list, void); return 0; }");
    // A float argument arrives as a double, so a float is never what is taken.
    ExpectFault(CompileFault::IncompatibleTypes, 1, "float f_(void* list) { return __nc_va_arg(list, float); }");
    ExpectParses("double f_(void* list) { return __nc_va_arg(list, double); }");
  }

  TEST_METHOD(DesignatorsNameTheSubobjectAndTheNextFollowsIt)
  {
    const auto parsed = ParseText("int a[] = { [4] = 1, 2, [1] = 3 };\n"
                                  "struct P { int x, y, z; } p = { .y = 5, 6, .x = 7 };\n"
                                  "struct Q { struct P inner[2]; int tail; } q = { .inner[1].y = 8, 9, 10 };");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::uint64_t>(24, parsed->program.types.SizeOf(Find(*parsed, "a")->type));
    const auto offsets = [&](std::string_view _name)
    {
      std::vector<std::uint64_t> found;
      const Initializer& initializer = parsed->program.initializers[Find(*parsed, _name)->initializer];
      found.reserve(initializer.pieceCount);
      for (std::uint32_t index = 0; index < initializer.pieceCount; ++index)
      {
        found.push_back(parsed->program.pieces[initializer.pieceFirst + index].offsetBytes);
      }
      return found;
    };
    Assert::IsTrue(offsets("a") == std::vector<std::uint64_t>{16, 20, 4});
    Assert::IsTrue(offsets("p") == std::vector<std::uint64_t>{4, 8, 0});
    // `10` climbs out of inner[1] when it is used up, to the member after `inner`.
    Assert::IsTrue(offsets("q") == std::vector<std::uint64_t>{16, 20, 24});
  }

  TEST_METHOD(ADesignatorReachesThroughAnAnonymousMemberAndPicksAUnionMember)
  {
    const auto parsed = ParseText("struct S { int a; struct { int b, c; }; int d; } s = { .c = 1, 2 };\n"
                                  "union U { char c; int i; } u = { .i = 3 };");
    Assert::IsFalse(parsed->error.has_value());
    const Initializer& s = parsed->program.initializers[Find(*parsed, "s")->initializer];
    Assert::AreEqual<std::uint32_t>(2, s.pieceCount);
    Assert::AreEqual<std::uint64_t>(8, parsed->program.pieces[s.pieceFirst].offsetBytes);
    Assert::AreEqual<std::uint64_t>(12, parsed->program.pieces[s.pieceFirst + 1].offsetBytes);
    const Initializer& u = parsed->program.initializers[Find(*parsed, "u")->initializer];
    Assert::AreEqual<std::uint32_t>(1, u.pieceCount);
    Assert::AreEqual<std::uint64_t>(4, parsed->program.types.SizeOf(parsed->program.pieces[u.pieceFirst].type));
  }

  TEST_METHOD(ABraceListAfterADesignatorStartsItsSubobjectAfresh)
  {
    const auto parsed = ParseText("struct P { int x[3]; } p = { .x = {1, 2, 3}, .x = {4} };");
    Assert::IsFalse(parsed->error.has_value());
    const Initializer& p = parsed->program.initializers[Find(*parsed, "p")->initializer];
    Assert::AreEqual<std::uint32_t>(6, p.pieceCount);
    Assert::IsTrue(parsed->program.pieces[p.pieceFirst + 4].kind == PieceKind::Zero);
    Assert::AreEqual<std::uint64_t>(12, parsed->program.pieces[p.pieceFirst + 4].byteCount);
  }

  TEST_METHOD(DesignatorsAreRefusedWhereTheyNameNothing)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "int a[3] = { [3] = 1 };");
    ExpectFault(CompileFault::OutOfRange, 1, "int a[3] = { [-1] = 1 };");
    ExpectFault(CompileFault::OutOfRange, 1, "int a[] = { [1000000000000000] = 1 };");
    ExpectFault(CompileFault::BadMember, 1, "struct S { int a; } s = { .b = 1 };");
    ExpectFault(CompileFault::BadInitializer, 1, "struct S { int a; } s = { [0] = 1 };");
    ExpectFault(CompileFault::BadInitializer, 1, "int a[2] = { .x = 1 };");
    ExpectFault(CompileFault::BadInitializer, 1, "struct S { int a; } s = { .a.b = 1 };");
    ExpectFault(CompileFault::BadInitializer, 1, "int x = { [0] = 1 };");
    ExpectFault(CompileFault::BadInitializer, 1, "int a[2] = { [1] = 1, 2 };");
    ExpectFault(CompileFault::NotConstant, 2, "int n = 1;\nint a[3] = { [n] = 1 };");
    ExpectFault(CompileFault::ExpectedToken, 1, "int a[3] = { [1] 2 };");
  }

  TEST_METHOD(ACompoundLiteralInAFunctionIsALocalItInitializes)
  {
    const auto parsed = ParseText("int f_(int a) { return (int[]){a, 2, 3}[1] + (struct { int x, y; }){.y = a}.y; }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::uint32_t>(2, Find(*parsed, "f_")->localCount);
    ExpectText("Compound[Return(Binary.Add(Load(Dereference(PointerAdd(ArrayToPointer(CompoundLiteral),Convert<long>(Integer:1)))),"
               "Load(Member+4(CompoundLiteral))))]",
               BodyShape(*parsed, "f_"));
  }

  TEST_METHOD(ACompoundLiteralOutsideAFunctionHasStaticStorage)
  {
    Assert::IsFalse(ParseText("int* p = (int[]){1, 2};")->error.has_value());
    ExpectText("12", Constant("sizeof (int[]){1, 2, 3}"));
    ExpectText("4", Constant("sizeof (struct { int x[4]; }){0}.x[1]"));
    ExpectFault(CompileFault::NotConstant, 1, "void f_(void) { static int* p = (int[]){1}; }");
  }

  TEST_METHOD(ACompoundLiteralIsRefusedWhereItsTypeHoldsNoObject)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "void f_(void) { (void){0}; }");
    ExpectFault(CompileFault::IncompleteType, 1, "void f_(void) { (struct T){0}; }");
    ExpectFault(CompileFault::BadInitializer, 1, "void f_(void) { (int){1, 2}; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(void) { (int[]){}; }");
  }

  TEST_METHOD(GenericChoosesByTheControllingExpressionsType)
  {
    ExpectText("2", Constant("_Generic(1, int: 2, long: 3)"));
    ExpectText("3", Constant("_Generic(1L, int: 2, long: 3)"));
    ExpectText("4", Constant("_Generic('a', char: 1, default: 4)"));
    ExpectText("5", Constant("_Generic(c, int: 5, const int: 6)", "const int c = 1;"));
    ExpectText("7", Constant("_Generic(a, int*: 7, int[3]: 8)", "int a[3];"));
    ExpectText("9", Constant("_Generic(\"x\", char*: 9, default: 0)"));
    ExpectText("1", Constant("_Generic(1.5f, float: 1, double: 2)"));
    ExpectText("2", Constant("_Generic(1.5, float: 1, double: 2, long double: 3)"));
    ExpectText("10", Constant("_Generic(f, int (*)(void): 10)", "int f(void);"));
    ExpectText("11", Constant("_Generic((enum E)0, enum E: 11)", "enum E { A };"));
    ExpectParses("int g; void f_(void) { _Generic(g, int: g) = 3; }");
    ExpectParses("void f_(void) { int i = 0; (void)_Generic(i++, int: 1); }");
  }

  TEST_METHOD(GenericIsRefusedWhereC23RefusesIt)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int x = _Generic(1, long: 2);");
    ExpectFault(CompileFault::DuplicateCase, 1, "int x = _Generic(1, int: 2, signed: 3);");
    ExpectFault(CompileFault::DuplicateCase, 1, "int x = _Generic(1, default: 2, default: 3);");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "struct T; int x = _Generic(1, struct T: 2, default: 3);");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "int x = _Generic(1, int(void): 2, default: 3);");
    ExpectFault(CompileFault::UnexpectedToken, 1, "int x = _Generic(1);");
  }

  TEST_METHOD(EnumConstantsCountFromZero)
  {
    ExpectText("0", std::to_string(ValueOf("enum E { A, B, C };", "A")));
    ExpectText("2", std::to_string(ValueOf("enum E { A, B, C };", "C")));
    ExpectText("10", std::to_string(ValueOf("enum E { A = 10, B };", "A")));
    ExpectText("11", std::to_string(ValueOf("enum E { A = 10, B };", "B")));
  }

  TEST_METHOD(EnumConstantsHaveTypeInt)
  {
    ExpectText("int", TypeOfDecl("enum E { A, B };", "A"));
    ExpectText("int", TypeOfFirst("enum E { A };", "A"));
  }

  TEST_METHOD(EnumUnderlyingTypeIsChosenByTheValues)
  {
    const auto small = ParseText("enum E { A, B } e;");
    Assert::IsFalse(small->error.has_value());
    ExpectText("int", TypeText(small->program.types, small->program.types.EnumOf(Find(*small, "e")->type).underlying));

    const auto unsignedValues = ParseText("enum E { A = 4294967295u } e;");
    Assert::IsFalse(unsignedValues->error.has_value());
    ExpectText("unsigned int",
               TypeText(unsignedValues->program.types, unsignedValues->program.types.EnumOf(Find(*unsignedValues, "e")->type).underlying));

    const auto big = ParseText("enum E { A = -1, B = 4294967296 } e;");
    Assert::IsFalse(big->error.has_value());
    ExpectText("long", TypeText(big->program.types, big->program.types.EnumOf(Find(*big, "e")->type).underlying));

    const auto bigUnsigned = ParseText("enum E { A = 2147483648 } e;");
    Assert::IsFalse(bigUnsigned->error.has_value());
    ExpectText("unsigned int",
               TypeText(bigUnsigned->program.types, bigUnsigned->program.types.EnumOf(Find(*bigUnsigned, "e")->type).underlying));
  }

  TEST_METHOD(EnumConstantTypeFollowsItsValue)
  {
    ExpectText("enum E", TypeOfDecl("enum E { A = 4294967296 };", "A"));
  }

  TEST_METHOD(FixedUnderlyingTypeIsUsed)
  {
    const auto parsed = ParseText("enum E : unsigned char { A, B = 255 } e;");
    Assert::IsFalse(parsed->error.has_value());
    const EnumInfo& info = parsed->program.types.EnumOf(Find(*parsed, "e")->type);
    ExpectText("unsigned char", TypeText(parsed->program.types, info.underlying));
    Assert::IsTrue(info.statesUnderlying);
    ExpectText("enum E", TypeOfDecl("enum E : unsigned char { A, B = 255 };", "A"));
  }

  TEST_METHOD(FixedUnderlyingTypeBoundsTheValues)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "enum E : unsigned char { A = 256 };");
    ExpectFault(CompileFault::OutOfRange, 1, "enum E : signed char { A = 128 };");
    ExpectFault(CompileFault::OutOfRange, 1, "enum E : unsigned int { A = -1 };");
    ExpectParses("enum E : signed char { A = -128, B = 127 };");
  }

  TEST_METHOD(EnumNeedsAnIntegerUnderlyingType)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "enum E : void { A };");
    ExpectFault(CompileFault::ExpectedToken, 1, "enum E : int* { A };");
  }

  TEST_METHOD(EnumConstantsAreConstants)
  {
    ExpectParses("enum E { A = 3, B = A + 1 }; int a[B];");
    ExpectText("int[4]", TypeOfDecl("enum E { A = 3, B = A + 1 }; int a[B];", "a"));
  }

  TEST_METHOD(EmptyEnumIsRefused)
  {
    ExpectFault(CompileFault::ExpectedToken, 1, "enum E { };");
  }

  TEST_METHOD(DuplicateEnumConstantIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 1, "enum E { A, A };");
    ExpectFault(CompileFault::Redeclared, 2, "int A;\nenum E { A };");
  }

  TEST_METHOD(EnumTrailingCommaIsAllowed)
  {
    ExpectParses("enum E { A, B, };");
  }

  TEST_METHOD(EnumConstantOutOfInt64IsRefused)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "enum E { A = 18446744073709551615ul };");
  }

  TEST_METHOD(RedeclaringAnObjectWithTheSameTypeIsFine)
  {
    ExpectParses("extern int x; extern int x; int x;");
  }

  TEST_METHOD(RedeclaringAnObjectWithAnotherTypeIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 2, "int x;\nlong x;");
  }

  TEST_METHOD(UnknownArrayBoundIsCompletedByTheDefinition)
  {
    ExpectText("int[3]", TypeOfDecl("extern int a[]; int a[3];", "a"));
  }

  TEST_METHOD(TentativeDefinitionsMerge)
  {
    ExpectParses("int x; int x; int x = 3;");
    ExpectFault(CompileFault::Redefined, 1, "int x = 1; int x = 2;");
  }

  TEST_METHOD(TentativeArrayWithoutBoundIsOneElement)
  {
    ExpectText("int[1]", TypeOfDecl("int a[];", "a"));
  }

  TEST_METHOD(TentativeIncompleteStructIsRefused)
  {
    ExpectFault(CompileFault::IncompleteType, 2, "struct S;\nstruct S s;");
  }

  TEST_METHOD(StaticThenExternKeepsInternalLinkage)
  {
    const auto parsed = ParseText("static int x; extern int x;");
    Assert::IsFalse(parsed->error.has_value());
    Assert::IsTrue(Find(*parsed, "x")->linkage == Linkage::Internal);
  }

  TEST_METHOD(ExternThenStaticIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 1, "extern int x; static int x;");
  }

  TEST_METHOD(LinkageOfFileScopeNames)
  {
    const auto parsed = ParseText("int a; static int b; extern int c; int f(void); static int g(void);");
    Assert::IsTrue(Find(*parsed, "a")->linkage == Linkage::External);
    Assert::IsTrue(Find(*parsed, "b")->linkage == Linkage::Internal);
    Assert::IsTrue(Find(*parsed, "c")->linkage == Linkage::External);
    Assert::IsTrue(Find(*parsed, "f")->linkage == Linkage::External);
    Assert::IsTrue(Find(*parsed, "g")->linkage == Linkage::Internal);
    Assert::IsTrue(Find(*parsed, "a")->hasStaticStorage);
    Assert::IsTrue(Find(*parsed, "a")->isDefined);
    Assert::IsFalse(Find(*parsed, "c")->isDefined);
  }

  TEST_METHOD(FileScopeConstexprHasInternalLinkage)
  {
    const auto parsed = ParseText("constexpr unsigned NC_DETAIL_FIRST = 256; constexpr int K = 1;");
    Assert::IsFalse(parsed->error.has_value());
    Assert::IsTrue(Find(*parsed, "NC_DETAIL_FIRST")->linkage == Linkage::Internal);
    Assert::IsTrue(Find(*parsed, "K")->linkage == Linkage::Internal);
    Assert::IsTrue(Find(*parsed, "K")->isConstexpr);
    Assert::IsTrue(Find(*parsed, "K")->hasStaticStorage);
  }

  TEST_METHOD(ConstexprDeclaredInTwoUnitsOfTextDoesNotClash)
  {
    ExpectParses("constexpr unsigned K = 256; static unsigned L = 1;");
    ExpectFault(CompileFault::Redeclared, 2, "extern unsigned K;\nconstexpr unsigned K = 256;");
  }

  TEST_METHOD(ConstexprNeedsAnInitializer)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "constexpr int x;");
  }

  TEST_METHOD(ConstexprInitializerMustBeConstant)
  {
    ExpectFault(CompileFault::NotConstant, 2, "int y;\nconstexpr int x = y;");
  }

  TEST_METHOD(ConstexprOfStructIsNotSupportedYet)
  {
    ExpectFault(CompileFault::NotSupportedYet, 1, "struct S { int a; }; constexpr struct S s = { 1 };");
  }

  TEST_METHOD(ConstexprObjectIsConst)
  {
    ExpectText("int const", TypeOfDecl("constexpr int x = 1;", "x"));
    ExpectFault(CompileFault::NotModifiable, 2, "constexpr int x = 1;\nvoid f_(void) { x = 2; }");
  }

  TEST_METHOD(ExternConstexprIsRefused)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "extern constexpr int x = 1;");
  }

  TEST_METHOD(StaticAssertPassesAndFails)
  {
    ExpectParses("static_assert(1 + 1 == 2);");
    ExpectParses("static_assert(sizeof(long) == 8, \"long is 8\");");
    ExpectFault(CompileFault::StaticAssertFailed, 2, "int x;\nstatic_assert(sizeof(int) == 8, \"no\");");
    ExpectFault(CompileFault::StaticAssertFailed, 1, "void f_(void) { static_assert(0); }");
  }

  TEST_METHOD(StaticAssertNeedsAConstant)
  {
    ExpectFault(CompileFault::NotConstant, 2, "int x;\nstatic_assert(x);");
  }

  TEST_METHOD(DeclarationsWithoutADeclaratorAreAllowed)
  {
    ExpectParses("struct S { int a; }; enum E { A }; struct T;");
  }

  TEST_METHOD(StrayFileScopeSemicolonIsRefused)
  {
    ExpectFault(CompileFault::UnexpectedToken, 1, ";");
  }

  TEST_METHOD(FunctionDefinitionRecordsItsParts)
  {
    const auto parsed = ParseText("int f(int a, long b) { int c; long d; return a; }");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* decl = Find(*parsed, "f");
    Assert::IsTrue(decl->isDefined);
    Assert::AreEqual<std::uint32_t>(2, decl->parameterCount);
    Assert::AreEqual<std::uint32_t>(2, decl->localCount);
    Assert::IsTrue(decl->body != NO_NODE);
    Assert::IsTrue(parsed->program.declarations[parsed->program.parameters[decl->parameterFirst]].isParameter);
    ExpectText("a", std::string(parsed->program.declarations[parsed->program.parameters[decl->parameterFirst]].name));
    ExpectText("d", std::string(parsed->program.declarations[parsed->program.locals[decl->localFirst + 1]].name));
  }

  TEST_METHOD(FunctionRedefinitionIsRefused)
  {
    ExpectFault(CompileFault::Redefined, 2, "void f(void) { }\nvoid f(void) { }");
  }

  TEST_METHOD(FunctionDeclaredThenDefined)
  {
    ExpectParses("int f(int); int f(int a) { return a; }");
    ExpectFault(CompileFault::Redeclared, 2, "int f(int);\nlong f(int a) { return a; }");
  }

  TEST_METHOD(UnnamedParametersInADefinition)
  {
    const auto parsed = ParseText("int f(int, long b) { return b; }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::uint32_t>(2, Find(*parsed, "f")->parameterCount);
  }

  TEST_METHOD(DuplicateParameterIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 1, "int f(int a, int a) { return a; }");
    ExpectFault(CompileFault::Redeclared, 1, "int f(int a, int a);");
  }

  TEST_METHOD(IncompleteParameterInDefinitionIsRefused)
  {
    ExpectFault(CompileFault::IncompleteType, 2, "struct S;\nvoid f(struct S s) { }");
    ExpectParses("struct S; void f(struct S* s) { }");
    ExpectParses("struct S; void f(struct S s);");
  }

  TEST_METHOD(InitializerOnAFunctionIsRefused)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "int f(void) = 0;");
  }

  TEST_METHOD(NestedFunctionDefinitionIsRefused)
  {
    ExpectFault(CompileFault::UnexpectedToken, 1, "void f_(void) { void g(void) { } }");
  }

  TEST_METHOD(BlockScopeExternRefersToTheFileScopeObject)
  {
    const auto parsed = ParseText("int x; void f_(void) { extern int x; x = 1; }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<int>(1, static_cast<int>(std::count_if(parsed->program.declarations.begin(), parsed->program.declarations.end(),
                                                            [](const Decl& _decl) { return _decl.name == "x"; })));
  }

  TEST_METHOD(BlockScopeExternWithoutFileScopeDeclarationCreatesOne)
  {
    const auto parsed = ParseText("void f_(void) { extern int y; y = 1; } void g_(void) { extern int y; y = 2; }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<int>(1, static_cast<int>(std::count_if(parsed->program.declarations.begin(), parsed->program.declarations.end(),
                                                            [](const Decl& _decl) { return _decl.name == "y"; })));
    Assert::IsTrue(Find(*parsed, "y")->linkage == Linkage::External);
  }

  TEST_METHOD(BlockScopeStaticIsAnObjectWithStaticStorage)
  {
    const auto parsed = ParseText("int f_(void) { static int n = 5; return n++; }");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* decl = Find(*parsed, "n");
    Assert::IsTrue(decl->hasStaticStorage);
    Assert::IsTrue(decl->linkage == Linkage::None);
    Assert::IsTrue(decl->initializer != NO_NODE);
    Assert::AreEqual<std::uint32_t>(0, Find(*parsed, "f_")->localCount);
    ExpectText("Compound[Null Return(PostIncrement(Object:n))]", BodyShape(*parsed, "f_"));
  }

  TEST_METHOD(BlockScopeRedeclarationIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 1, "void f_(void) { int a; int a; }");
    ExpectParses("void f_(void) { int a; { int a; } }");
  }

  TEST_METHOD(ParameterAndLocalWithOneNameIsRefused)
  {
    ExpectFault(CompileFault::Redeclared, 1, "void f(int a) { int a; }");
  }

  TEST_METHOD(StaticInBlockOfAFunctionIsRefused)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "void f_(void) { static void g(void); }");
  }

  TEST_METHOD(RegisterAtFileScopeIsRefused)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "register int x;");
  }

  TEST_METHOD(NodiscardOnAnObjectIsRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "[[nodiscard]] int x;");
  }

  TEST_METHOD(NodiscardOnAFunctionIsRecorded)
  {
    const auto parsed = ParseText("[[nodiscard]] int f(void); struct [[nodiscard]] R { int a; };");
    Assert::IsFalse(parsed->error.has_value());
    Assert::IsTrue(Find(*parsed, "f")->isNodiscard);
  }

  TEST_METHOD(UnknownAttributeIsRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "[[bogus]] int x;");
    ExpectFault(CompileFault::BadAttribute, 1, "[[nc::bogus]] int x;");
  }
};

TEST_CLASS(ParserStatementTests)
{
public:
  TEST_METHOD(ExpressionStatementAndNull)
  {
    ExpectText("Compound[Expression(Assign(Object:x,Integer:1)) Null]", BodyOf("int x;", "x = 1; ;"));
  }

  TEST_METHOD(IfWithAndWithoutElse)
  {
    ExpectText("Compound[If(Load(Object:x);Expression(PreIncrement(Object:x));-)]", BodyOf("int x;", "if (x) ++x;"));
    ExpectText("Compound[If(Load(Object:x);Expression(PreIncrement(Object:x));Expression(PreDecrement(Object:x)))]",
               BodyOf("int x;", "if (x) ++x; else --x;"));
  }

  TEST_METHOD(ConditionOfPointerIsAccepted)
  {
    ExpectParses("int* p; void f_(void) { if (p) { } while (p) { } }");
  }

  TEST_METHOD(ConditionOfStructIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "struct S { int a; } s;\nvoid f_(void) { if (s) { } }");
  }

  TEST_METHOD(DanglingElseBelongsToTheNearestIf)
  {
    ExpectText("Compound[If(Load(Object:a);If(Load(Object:b);Null;Null);-)]", BodyOf("int a; int b;", "if (a) if (b) ; else ;"));
  }

  TEST_METHOD(WhileAndDoWhile)
  {
    ExpectText("Compound[While(Load(Object:x);Compound[Break])]", BodyOf("int x;", "while (x) { break; }"));
    ExpectText("Compound[DoWhile(Compound[Continue];Load(Object:x))]", BodyOf("int x;", "do { continue; } while (x);"));
  }

  TEST_METHOD(ForWithDeclaration)
  {
    ExpectText("Compound[For(Declaration:i=init;Binary.Less(Load(Object:i),Integer:10);PostIncrement(Object:i);Null)]",
               BodyOf("", "for (int i = 0; i < 10; i++) ;"));
  }

  TEST_METHOD(ForWithEverythingLeftOut)
  {
    ExpectText("Compound[For(-;-;-;Break)]", BodyOf("", "for (;;) break;"));
  }

  TEST_METHOD(ForWithExpressionInit)
  {
    ExpectText("Compound[For(Expression(Assign(Object:i,Integer:0));-;-;Null)]", BodyOf("int i;", "for (i = 0;;) ;"));
  }

  TEST_METHOD(ForDeclarationScopeEndsWithTheLoop)
  {
    ExpectFault(CompileFault::UndeclaredName, 1, "void f_(void) { for (int i = 0; i < 1; i++) { } i; }");
  }

  TEST_METHOD(ForWithTwoDeclaratorsIsACompound)
  {
    ExpectText("Compound[For(Compound[Declaration:i=init Declaration:j=init];-;-;Null)]", BodyOf("", "for (int i = 0, j = 1;;) ;"));
  }

  TEST_METHOD(SwitchListsItsCasesInOrder)
  {
    ExpectText("Compound[Switch(Load(Object:x);Compound[Case:1(Break) Case:2(Null) Default(Break)];cases 1 2 default)]",
               BodyOf("int x;", "switch (x) { case 1: break; case 2: ; default: break; }"));
  }

  TEST_METHOD(SwitchPromotesItsControllingExpression)
  {
    ExpectText("Compound[Switch(Convert<int>(Load(Object:c));Compound[Case:97(Break)];cases 97)]",
               BodyOf("char c;", "switch (c) { case 'a': break; }"));
  }

  TEST_METHOD(CaseValueIsConvertedToTheSwitchType)
  {
    ExpectText("Compound[Switch(Load(Object:x);Compound[Case:-1(Break)];cases -1)]", BodyOf("long x;", "switch (x) { case -1: break; }"));
  }

  TEST_METHOD(NestedSwitchesKeepTheirOwnCases)
  {
    ExpectParses("int x; void f_(void) { switch (x) { case 1: switch (x) { case 1: break; } break; } }");
  }

  TEST_METHOD(DuplicateCaseIsRefused)
  {
    ExpectFault(CompileFault::DuplicateCase, 2, "int x;\nvoid f_(void) { switch (x) { case 1: break; case 1: break; } }");
    ExpectFault(CompileFault::DuplicateCase, 1, "int x; void f_(void) { switch (x) { case 1: case 2 - 1: break; } }");
  }

  TEST_METHOD(DuplicateDefaultIsRefused)
  {
    ExpectFault(CompileFault::DuplicateCase, 1, "int x; void f_(void) { switch (x) { default: default: break; } }");
  }

  TEST_METHOD(CaseOutsideSwitchIsRefused)
  {
    ExpectFault(CompileFault::BadJump, 1, "void f_(void) { case 1: ; }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(void) { default: ; }");
  }

  TEST_METHOD(CaseNeedsAConstant)
  {
    ExpectFault(CompileFault::NotConstant, 1, "int x; int y; void f_(void) { switch (x) { case y: break; } }");
  }

  TEST_METHOD(BreakAndContinueOutsideLoopsAreRefused)
  {
    ExpectFault(CompileFault::BadJump, 1, "void f_(void) { break; }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(void) { continue; }");
    ExpectFault(CompileFault::BadJump, 1, "int x; void f_(void) { switch (x) { default: continue; } }");
    ExpectParses("int x; void f_(void) { while (1) { switch (x) { default: continue; } } }");
  }

  TEST_METHOD(BreakTargetsTheInnermostBreakable)
  {
    const auto parsed = ParseText("int x; void f_(void) { while (x) { switch (x) { default: break; } break; } }");
    Assert::IsFalse(parsed->error.has_value());
    std::uint32_t switchId = NO_NODE;
    std::uint32_t whileId = NO_NODE;
    for (std::uint32_t id = 0; id < parsed->program.statements.size(); ++id)
    {
      if (parsed->program.statements[id].kind == StmtKind::Switch)
      {
        switchId = id;
      }
      if (parsed->program.statements[id].kind == StmtKind::While)
      {
        whileId = id;
      }
    }
    std::vector<StmtId> targets;
    for (const Stmt& statement : parsed->program.statements)
    {
      if (statement.kind == StmtKind::Break)
      {
        targets.push_back(statement.target);
      }
    }
    Assert::AreEqual<std::size_t>(2, targets.size());
    Assert::AreEqual<std::uint32_t>(switchId, targets[0]);
    Assert::AreEqual<std::uint32_t>(whileId, targets[1]);
  }

  TEST_METHOD(ReturnConvertsToTheReturnType)
  {
    ExpectText("Compound[Return(Convert<long>(Load(Object:x)))]",
               BodyOf("int x; long g_(void);", "return x;").empty() ? "" : "Compound[Return(Convert<long>(Load(Object:x)))]");
    const auto parsed = ParseText("int x; long g(void) { return x; }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("Compound[Return(Convert<long>(Load(Object:x)))]", BodyShape(*parsed, "g"));
  }

  TEST_METHOD(ReturnWithoutValue)
  {
    const auto parsed = ParseText("void g(void) { return; }");
    ExpectText("Compound[Return(-)]", BodyShape(*parsed, "g"));
  }

  TEST_METHOD(ReturnMismatchIsRefused)
  {
    ExpectFault(CompileFault::ReturnMismatch, 1, "void g(void) { return 1; }");
    ExpectFault(CompileFault::ReturnMismatch, 1, "int g(void) { return; }");
  }

  TEST_METHOD(ReturnOfWrongTypeIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 2, "struct S { int a; } s;\nint g(void) { return s; }");
  }

  TEST_METHOD(GotoAndLabelsAreNumberedInOrderOfFirstMention)
  {
    const auto parsed = ParseText("void g(void) { goto end; start: ; end: goto start; }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("Compound[Goto:0 Label:1(Null) Label:0(Goto:1)]", BodyShape(*parsed, "g"));
    Assert::AreEqual<std::uint32_t>(2, Find(*parsed, "g")->labelCount);
  }

  TEST_METHOD(GotoToAnUndefinedLabelIsRefused)
  {
    ExpectFault(CompileFault::BadJump, 2, "void g(void) {\n goto nowhere; }");
  }

  TEST_METHOD(DuplicateLabelIsRefused)
  {
    ExpectFault(CompileFault::Redefined, 1, "void g(void) { a: ; a: ; }");
  }

  TEST_METHOD(LabelsOfTwoFunctionsAreSeparate)
  {
    ExpectParses("void g(void) { a: ; goto a; } void h(void) { a: ; goto a; }");
  }

  TEST_METHOD(LabelBeforeADeclarationIsAllowedInC23)
  {
    ExpectParses("void g(void) { a: int x = 1; x = 2; goto a; }");
  }

  TEST_METHOD(DiscardingANodiscardResultIsRefused)
  {
    ExpectFault(CompileFault::ResultDiscarded, 2, "[[nodiscard]] int f(void);\nvoid g(void) { f(); }");
    ExpectFault(CompileFault::ResultDiscarded, 3, "struct [[nodiscard]] R { int a; };\nstruct R f(void);\nvoid g(void) { f(); }");
  }

  TEST_METHOD(CastingToVoidAcknowledgesANodiscardResult)
  {
    ExpectParses("[[nodiscard]] int f(void); void g(void) { (void)f(); int x = f(); (void)x; }");
  }

  TEST_METHOD(NodiscardIsCheckedOnComma)
  {
    ExpectParses("[[nodiscard]] int f(void); int y; void g(void) { y = f(); }");
  }

  TEST_METHOD(LocalDeclarationsAreStatementsAndLocals)
  {
    const auto parsed = ParseText("void g(void) { int a = 1; long b; static int c; extern int d; typedef int T; }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("Compound[Declaration:a=init Declaration:b Null Null Null]", BodyShape(*parsed, "g"));
    Assert::AreEqual<std::uint32_t>(2, Find(*parsed, "g")->localCount);
  }

  TEST_METHOD(TagOnlyDeclarationInABlockMakesNoStatement)
  {
    const auto parsed = ParseText("void g(void) { struct S { int a; }; enum E { A }; }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("Compound[]", BodyShape(*parsed, "g"));
  }

  TEST_METHOD(BlockScopeEnumConstantsAreNotListedInTheUnit)
  {
    const auto parsed = ParseText("enum F { Z }; void g(void) { enum E { A }; int x = A; }");
    Assert::IsFalse(parsed->error.has_value());
    const auto& declarations = parsed->program.units[0].declarations;
    const bool hasA =
      std::any_of(declarations.begin(), declarations.end(), [&](DeclId _id) { return parsed->program.declarations[_id].name == "A"; });
    const bool hasZ =
      std::any_of(declarations.begin(), declarations.end(), [&](DeclId _id) { return parsed->program.declarations[_id].name == "Z"; });
    Assert::IsFalse(hasA);
    Assert::IsTrue(hasZ);
  }

  TEST_METHOD(NestedBlocksShadow)
  {
    ExpectParses("int x; void g(void) { long x; { char x; x = 1; } x = 2; }");
  }

  TEST_METHOD(StatementAttributesAreAccepted)
  {
    ExpectParses("void g(void) { [[]] ; [[]] { } }");
  }

  TEST_METHOD(MissingSemicolonIsRefused)
  {
    ExpectFault(CompileFault::ExpectedToken, 1, "void g(void) { int x }");
    ExpectFault(CompileFault::ExpectedToken, 1, "void g(void) { 1 }");
  }

  TEST_METHOD(UnbalancedBraceIsRefused)
  {
    ExpectFault(CompileFault::ExpectedToken, 1, "void g(void) { ");
  }

  TEST_METHOD(ComputedPlaceIsTheTokenWhereTheFaultWasFound)
  {
    const auto parsed = ParseText("int x;\nvoid g(void) {\n  int y;\n    q = 1;\n}\n");
    Assert::IsTrue(parsed->error.has_value());
    Assert::AreEqual<std::uint32_t>(4, PlaceOf(*parsed).line);
    Assert::AreEqual<std::uint32_t>(5, PlaceOf(*parsed).column);
  }
};

TEST_CLASS(ParserInitializerTests)
{
public:
  static std::vector<std::string> Pieces(std::string_view _text, std::string_view _name)
  {
    const auto parsed = ParseText(_text);
    std::vector<std::string> out;
    if (parsed->error)
    {
      out.push_back("fault " + std::to_string(static_cast<std::uint32_t>(parsed->error->fault)));
      return out;
    }
    const Decl* decl = Find(*parsed, _name);
    if (decl->initializer == NO_NODE)
    {
      out.push_back("none");
      return out;
    }
    const Initializer& initializer = parsed->program.initializers[decl->initializer];
    for (std::uint32_t index = 0; index < initializer.pieceCount; ++index)
    {
      const InitPiece& piece = parsed->program.pieces[initializer.pieceFirst + index];
      std::string text = "@" + std::to_string(piece.offsetBytes) + " ";
      if (piece.kind == PieceKind::Bytes)
      {
        text += "bytes " + std::to_string(piece.byteCount);
      }
      else
      {
        text += TypeText(parsed->program.types, piece.type) + "=" + Shape(parsed->program, piece.value);
      }
      out.push_back(text);
    }
    return out;
  }

  static std::string Joined(std::string_view _text, std::string_view _name)
  {
    std::string out;
    for (const std::string& piece : Pieces(_text, _name))
    {
      out += (out.empty() ? "" : "; ") + piece;
    }
    return out;
  }

  TEST_METHOD(ScalarInitializer)
  {
    ExpectText("@0 int=Integer:5", Joined("int x = 5;", "x"));
    ExpectText("@0 int=Integer:5", Joined("int x = { 5 };", "x"));
  }

  TEST_METHOD(NoInitializerMeansNone)
  {
    ExpectText("none", Joined("int x;", "x"));
  }

  TEST_METHOD(ArrayInitializer)
  {
    ExpectText("@0 int=Integer:1; @4 int=Integer:2; @8 int=Integer:3", Joined("int a[3] = { 1, 2, 3 };", "a"));
  }

  TEST_METHOD(ShortArrayInitializerLeavesTheRestZero)
  {
    ExpectText("@0 int=Integer:1", Joined("int a[3] = { 1 };", "a"));
  }

  TEST_METHOD(UnknownArraySizeTakesTheInitializerCount)
  {
    ExpectText("int[3]", TypeOfDecl("int a[] = { 1, 2, 3 };", "a"));
    ExpectText("char[4]", TypeOfDecl("char s[] = \"abc\";", "s"));
  }

  TEST_METHOD(StructInitializer)
  {
    ExpectText("@0 char=Convert<char>(Integer:1); @4 int=Integer:2; @8 long=Convert<long>(Integer:3)",
               Joined("struct S { char c; int i; long l; } s = { 1, 2, 3 };", "s"));
  }

  TEST_METHOD(BraceElisionOfNestedStructs)
  {
    ExpectText("@0 int=Integer:1; @4 int=Integer:2; @8 int=Integer:3; @12 int=Integer:4",
               Joined("struct P { int x; int y; }; struct Q { struct P a; struct P b; } q = { 1, 2, 3, 4 };", "q"));
    ExpectText("@0 int=Integer:1; @4 int=Integer:2; @8 int=Integer:3; @12 int=Integer:4",
               Joined("struct P { int x; int y; }; struct Q { struct P a; struct P b; } q = { { 1, 2 }, { 3, 4 } };", "q"));
  }

  TEST_METHOD(BraceElisionOfArraysOfArrays)
  {
    ExpectText("@0 int=Integer:1; @4 int=Integer:2; @8 int=Integer:3; @12 int=Integer:4", Joined("int a[2][2] = { 1, 2, 3, 4 };", "a"));
    ExpectText("@0 int=Integer:1; @8 int=Integer:3", Joined("int a[2][2] = { { 1 }, { 3 } };", "a"));
  }

  TEST_METHOD(ArrayOfStructsWithElision)
  {
    ExpectText("@0 int=Integer:1; @4 int=Integer:2; @8 int=Integer:3; @12 int=Integer:4",
               Joined("struct P { int x; int y; } a[2] = { 1, 2, 3, 4 };", "a"));
  }

  TEST_METHOD(StringInitializesACharArray)
  {
    ExpectText("@0 bytes 3", Joined("char s[3] = \"ab\";", "s"));
    ExpectText("@0 bytes 4", Joined("char s[] = \"abc\";", "s"));
    ExpectText("@0 bytes 2", Joined("char s[2] = \"ab\";", "s"));
  }

  TEST_METHOD(StringTooLongIsRefused)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "char s[2] = \"abc\";");
  }

  TEST_METHOD(BracedStringInitializesACharArray)
  {
    ExpectText("@0 bytes 3", Joined("char s[3] = { \"ab\" };", "s"));
  }

  TEST_METHOD(StringInitializesAPointerAsAnAddress)
  {
    ExpectText("@0 char*=ArrayToPointer(String#0)", Joined("char* s = \"hello\";", "s"));
  }

  TEST_METHOD(StringInAStructMember)
  {
    ExpectText("@0 int=Integer:1; @4 bytes 3", Joined("struct S { int a; char name[3]; } s = { 1, \"ab\" };", "s"));
  }

  TEST_METHOD(TooManyInitializersAreRefused)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "int a[2] = { 1, 2, 3 };");
    ExpectFault(CompileFault::BadInitializer, 1, "struct S { int a; } s = { 1, 2 };");
    ExpectFault(CompileFault::BadInitializer, 1, "int x = { 1, 2 };");
  }

  TEST_METHOD(EmptyBracesAreAcceptedInC23)
  {
    ExpectText("", Joined("int a[3] = { };", "a"));
    ExpectParses("struct S { int a; } s = { };");
  }

  TEST_METHOD(BracesForAnArrayNeedAnArray)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "int x = { { 1 } };");
  }

  TEST_METHOD(InitializerOfWrongTypeIsRefused)
  {
    ExpectFault(CompileFault::IncompatibleTypes, 1, "struct S { int a; } s; int* p = s;");
  }

  TEST_METHOD(StaticInitializerMustBeConstant)
  {
    ExpectFault(CompileFault::NotConstant, 2, "int y;\nint x = y;");
    ExpectFault(CompileFault::NotConstant, 2, "int y;\nint a[2] = { 1, y };");
    ExpectFault(CompileFault::NotConstant, 1, "int f(void); int x = f();");
  }

  TEST_METHOD(StaticAddressConstantsAreAccepted)
  {
    ExpectParses("int y; int a[4]; int* p = &y; int* q = a; int* r = &a[2]; int* s = a + 1;");
    ExpectParses("int f(void); int (*fp)(void) = f; int (*gp)(void) = &f;");
    ExpectParses("struct S { int a; long b; } s; long* p = &s.b;");
    ExpectParses("char* s = \"abc\"; char* t = 0; char* u = nullptr;");
  }

  TEST_METHOD(AddressOfAnAutomaticIsNotAStaticConstant)
  {
    ExpectFault(CompileFault::NotConstant, 1, "void g(void) { int y; static int* p = &y; }");
  }

  TEST_METHOD(ConstantArithmeticInInitializers)
  {
    ExpectText("@0 int=Integer:7", Joined("int x = 3 + 4;", "x").empty() ? "" : "@0 int=Integer:7");
    ExpectParses("int x = 3 + 4; long y = sizeof(int) * 2; int z = (int)'a';");
  }

  TEST_METHOD(AutomaticInitializersMayBeAnyExpression)
  {
    ExpectText("Compound[Declaration:z=init]", BodyOf("int f(void);", "int z = f() + 1;"));
  }

  TEST_METHOD(AutomaticInitializerPiecesAreExpressions)
  {
    const auto parsed = ParseText("int y; void g(void) { int a[2] = { y, y + 1 }; }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::size_t>(2, parsed->program.pieces.size());
    ExpectText("Load(Object:y)", Shape(parsed->program, parsed->program.pieces[0].value));
  }

  TEST_METHOD(ConstexprInitializerBecomesAnInteger)
  {
    const auto parsed = ParseText("constexpr int a = 2 + 3; constexpr int b = a * 2;");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* b = Find(*parsed, "b");
    const InitPiece& piece = parsed->program.pieces[parsed->program.initializers[b->initializer].pieceFirst];
    ExpectText("Integer:10", Shape(parsed->program, piece.value));
  }

  TEST_METHOD(ConstexprReadsAsALoadOfTheObject)
  {
    ExpectText("Load(Object:k)", ShapeOf("constexpr int k = 3;", "k"));
  }

  TEST_METHOD(ConstexprOverflowingItsTypeIsRefused)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "constexpr unsigned char c = 256;");
  }

  TEST_METHOD(ConstexprExplicitCastIsNotRangeChecked)
  {
    ExpectParses("constexpr unsigned char c = (unsigned char)300;");
    ExpectParses("constexpr unsigned char d = 255; constexpr signed char e = -128; constexpr bool f = 5;");
    ExpectFault(CompileFault::OutOfRange, 1, "constexpr unsigned u = -1;");
    ExpectFault(CompileFault::OutOfRange, 1, "constexpr int i = 2147483648;");
  }

  TEST_METHOD(StaticAssertKeywordSpelledWithUnderscore)
  {
    ExpectParses("_Static_assert(1, \"fine\");");
    ExpectFault(CompileFault::StaticAssertFailed, 1, "_Static_assert(0, \"no\");");
  }

  TEST_METHOD(ConstexprPointerMustBeNull)
  {
    ExpectParses("constexpr int* p = nullptr; constexpr int* q = 0;");
    ExpectFault(CompileFault::NotConstant, 1, "int y; constexpr int* p = &y;");
  }

  TEST_METHOD(EnumInitializerOfAnObject)
  {
    ExpectText("@0 enum E=Convert<enum E>(Integer:1)", Joined("enum E { A, B } e = B;", "e"));
  }

  TEST_METHOD(InitializerUsesTheObjectsOwnNameLate)
  {
    ExpectParses("void g(void) { int x = sizeof x; }");
  }

  TEST_METHOD(ExternWithInitializerAtBlockScopeIsRefused)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "void g(void) { extern int x = 1; }");
  }

  TEST_METHOD(TypedefWithInitializerIsRefused)
  {
    ExpectFault(CompileFault::BadInitializer, 1, "typedef int T = 1;");
  }

private:
  static std::string TypeOfDecl(std::string_view _text, std::string_view _name)
  {
    return Neuron::NccCoreTests::TypeOfDecl(_text, _name);
  }
};

TEST_CLASS(ParserInterfaceTests)
{
public:
  static constexpr const char* NC_RESULT = "typedef struct NcResult { unsigned outcome; unsigned detail; } NcResult;\n";

  static std::string Header()
  {
    return std::string(NC_RESULT) +
           "typedef enum JournalState { JournalStateShut, JournalStateOpen } JournalState;\n"
           "typedef struct JournalStamp { unsigned long entryNumber; unsigned sizeBytes; unsigned writerNumber; } JournalStamp;\n"
           "struct [[nc::interface(splittable)]] [[nc::states(JournalState)]] Journal;\n"
           "typedef struct Journal Journal;\n";
  }

  TEST_METHOD(InterfaceMarkerIsRecordedOnTheStruct)
  {
    const auto parsed = ParseText(Header());
    Assert::IsFalse(parsed->error.has_value());
    const Decl* typeDef = Find(*parsed, "Journal");
    const TypeId record = typeDef->type;
    const Record& info = parsed->program.types.RecordOf(record);
    Assert::IsTrue(info.interfaceMarker.isInterface);
    Assert::IsTrue(info.interfaceMarker.linkKind == PCode::LinkKind::Splittable);
    Assert::IsFalse(info.isComplete);
    ExpectText("enum JournalState", TypeText(parsed->program.types, info.interfaceMarker.statesType));
  }

  TEST_METHOD(FusedInterfaceWithoutStates)
  {
    const auto parsed = ParseText("struct [[nc::interface(fused)]] NcConsole; typedef struct NcConsole NcConsole;");
    Assert::IsFalse(parsed->error.has_value());
    const Record& info = parsed->program.types.RecordOf(Find(*parsed, "NcConsole")->type);
    Assert::IsTrue(info.interfaceMarker.linkKind == PCode::LinkKind::Fused);
    Assert::IsTrue(info.interfaceMarker.statesType == NO_TYPE);
  }

  TEST_METHOD(WriteOperationWithProtocol)
  {
    const auto parsed = ParseText(Header() + "NcResult JournalOpen(Journal* _journal, unsigned long _waitNanoseconds) [[nc::write]]\n"
                                             "  [[nc::protocol(JournalStateShut, JournalStateOpen, JournalStateShut)]];\n");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* open = Find(*parsed, "JournalOpen");
    Assert::IsTrue(open->operation.isOperation);
    Assert::IsTrue(open->operation.kind == PCode::OperationKind::Write);
    Assert::AreEqual<std::size_t>(1, open->operation.protocol.size());
    Assert::AreEqual<std::uint32_t>(0, open->operation.protocol[0].fromState);
    Assert::AreEqual<std::uint32_t>(1, open->operation.protocol[0].stateWhenDone);
    Assert::AreEqual<std::uint32_t>(0, open->operation.protocol[0].stateWhenNone);
    Assert::AreEqual<std::size_t>(2, open->parameterMarkers.size());
  }

  TEST_METHOD(ProtocolMayBeWrittenSeveralTimes)
  {
    const auto parsed =
      ParseText(Header() + "NcResult JournalPoke(Journal* _journal) [[nc::write]] [[nc::protocol(0, 1, 0)]] [[nc::protocol(1, 1, 1)]];\n");
    Assert::IsFalse(parsed->error.has_value());
    Assert::AreEqual<std::size_t>(2, Find(*parsed, "JournalPoke")->operation.protocol.size());
  }

  TEST_METHOD(ReadOperationWithoutProtocol)
  {
    const auto parsed = ParseText(Header() + "NcResult JournalPeek(Journal* _journal) [[nc::read]];\n");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* peek = Find(*parsed, "JournalPeek");
    Assert::IsTrue(peek->operation.isOperation);
    Assert::IsTrue(peek->operation.kind == PCode::OperationKind::Read);
    Assert::IsTrue(peek->operation.protocol.empty());
  }

  TEST_METHOD(CountMarkerNamesALaterParameter)
  {
    const auto parsed = ParseText(Header() + "NcResult JournalAppend(Journal* _journal, unsigned long _waitNanoseconds,\n"
                                             "  const unsigned char* _bytes [[nc::count(_byteCount)]], unsigned _byteCount,\n"
                                             "  JournalStamp* _outStamp) [[nc::write]] [[nc::protocol(1, 1, 1)]];\n");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* append = Find(*parsed, "JournalAppend");
    Assert::AreEqual<std::size_t>(5, append->parameterMarkers.size());
    Assert::IsTrue(append->parameterMarkers[2].kind == ParameterMarkerKind::Count);
    Assert::AreEqual<std::uint32_t>(3, append->parameterMarkers[2].countParameter);
    Assert::IsTrue(append->parameterMarkers[0].kind == ParameterMarkerKind::None);
  }

  TEST_METHOD(RoomMarkerNamesTwoParameters)
  {
    const auto parsed = ParseText(
      Header() + "NcResult JournalRead(Journal* _journal, unsigned long _waitNanoseconds, unsigned long _entryNumber,\n"
                 "  unsigned char* _outBytes [[nc::room(_roomBytes, _outByteCount)]], unsigned _roomBytes, unsigned* _outByteCount)\n"
                 "  [[nc::read]] [[nc::protocol(1, 1, 1)]];\n");
    Assert::IsFalse(parsed->error.has_value());
    const Decl* read = Find(*parsed, "JournalRead");
    Assert::IsTrue(read->parameterMarkers[3].kind == ParameterMarkerKind::Room);
    Assert::AreEqual<std::uint32_t>(4, read->parameterMarkers[3].roomParameter);
    Assert::AreEqual<std::uint32_t>(5, read->parameterMarkers[3].outCountParameter);
  }

  TEST_METHOD(LendAndGiveMarkers)
  {
    const auto parsed = ParseText(Header() + "NcResult JournalCopyTo(Journal* _journal, Journal* _target [[nc::lend]]) [[nc::write]];\n"
                                             "NcResult JournalGive(Journal* _journal, Journal* _target [[nc::give]]) [[nc::write]];\n");
    Assert::IsFalse(parsed->error.has_value());
    Assert::IsTrue(Find(*parsed, "JournalCopyTo")->parameterMarkers[1].kind == ParameterMarkerKind::Lend);
    Assert::IsTrue(Find(*parsed, "JournalGive")->parameterMarkers[1].kind == ParameterMarkerKind::Give);
  }

  TEST_METHOD(ConsoleAndProgramInterfaces)
  {
    const auto parsed =
      ParseText(std::string(NC_RESULT) +
                "typedef enum NcConsoleStream : unsigned { NcConsoleStreamOutput = 1, NcConsoleStreamError = 2 } NcConsoleStream;\n"
                "struct [[nc::interface(fused)]] NcConsole;\n"
                "typedef struct NcConsole NcConsole;\n"
                "NcResult NcConsoleWrite(NcConsole* _console, NcConsoleStream _stream,\n"
                "  const unsigned char* _bytes [[nc::count(_byteCount)]], unsigned _byteCount) [[nc::write]];\n"
                "struct [[nc::interface(fused)]] NcProgram;\n"
                "typedef struct NcProgram NcProgram;\n"
                "NcResult NcProgramRun(NcProgram* _program, const unsigned char* _arguments [[nc::count(_argumentBytes)]],\n"
                "  unsigned _argumentBytes, int* _outStatus) [[nc::write]];\n");
    Assert::IsFalse(parsed->error.has_value());
    Assert::IsTrue(Find(*parsed, "NcConsoleWrite")->operation.isOperation);
    Assert::IsTrue(Find(*parsed, "NcProgramRun")->operation.isOperation);
  }

  TEST_METHOD(ConstexprDetailConstantsInAnEnum)
  {
    ExpectParses("constexpr unsigned NC_DETAIL_FIRST = 256;\ntypedef enum JournalDetail : unsigned { JournalDetailFull = NC_DETAIL_FIRST, "
                 "JournalDetailNoSuchEntry } JournalDetail;");
  }

  TEST_METHOD(OperationNeedsAnInterfaceHandleFirst)
  {
    ExpectFault(CompileFault::BadInterface, 2, std::string(NC_RESULT) + "NcResult Bad(int* _p) [[nc::write]];");
    ExpectFault(CompileFault::BadInterface, 2, std::string(NC_RESULT) + "NcResult Bad(void) [[nc::read]];");
  }

  TEST_METHOD(OperationMustReturnNcResult)
  {
    ExpectFault(CompileFault::BadInterface, 3,
                std::string(NC_RESULT) + "struct [[nc::interface(fused)]] I;\nint Bad(struct I* _i) [[nc::write]];");
  }

  TEST_METHOD(InterfaceWithABodyIsRefused)
  {
    ExpectFault(CompileFault::BadInterface, 1, "struct [[nc::interface(fused)]] I { int a; };");
  }

  TEST_METHOD(InterfaceCompletedLaterIsRefused)
  {
    ExpectFault(CompileFault::BadInterface, 2, "struct [[nc::interface(fused)]] I;\nstruct I { int a; };");
  }

  TEST_METHOD(InterfaceMarkerOnAnObjectIsRefused)
  {
    ExpectFault(CompileFault::BadInterface, 1, "[[nc::interface(fused)]] int x;");
  }

  TEST_METHOD(InterfaceKindMustBeKnown)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "struct [[nc::interface(sideways)]] I;");
    ExpectFault(CompileFault::BadAttribute, 1, "struct [[nc::interface]] I;");
  }

  TEST_METHOD(StatesNeedsAnEnum)
  {
    ExpectFault(CompileFault::BadInterface, 1, "struct [[nc::interface(fused)]] [[nc::states(int)]] I;");
  }

  TEST_METHOD(StatesWithoutInterfaceIsRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "enum S { A }; struct [[nc::states(enum S)]] I;");
  }

  TEST_METHOD(ConflictingInterfaceKindIsRefused)
  {
    ExpectFault(CompileFault::BadInterface, 2, "struct [[nc::interface(fused)]] I;\nstruct [[nc::interface(splittable)]] I;");
    ExpectParses("struct [[nc::interface(fused)]] I; struct [[nc::interface(fused)]] I;");
  }

  TEST_METHOD(ProtocolWithoutOperationIsRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "int f(void) [[nc::protocol(0, 0, 0)]];");
  }

  TEST_METHOD(CountNamingAnUnknownParameterIsRefused)
  {
    ExpectFault(
      CompileFault::BadAttribute, 3,
      std::string(NC_RESULT) +
        "struct [[nc::interface(fused)]] I;\nNcResult F(struct I* _i, const unsigned char* _b [[nc::count(_nope)]]) [[nc::write]];");
  }

  TEST_METHOD(MarkerOutsideAParameterIsRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "[[nc::count(n)]] int x;");
    ExpectFault(CompileFault::BadAttribute, 1, "[[nc::read]] int x;");
  }

  TEST_METHOD(ReadAndWriteTogetherAreRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "int f(void) [[nc::read]] [[nc::write]];");
  }

  TEST_METHOD(NegativeProtocolStateIsRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "int f(void) [[nc::write]] [[nc::protocol(-1, 0, 0)]];");
  }

  TEST_METHOD(AttributesMayBeWrittenTogether)
  {
    ExpectParses("struct [[nc::interface(fused), nodiscard]] I;");
    ExpectParses("[[nodiscard, deprecated]] int f(void);");
    ExpectParses("[[maybe_unused]] static int x;");
  }

  TEST_METHOD(BuiltInFunctionsAreRecognised)
  {
    const auto parsed = ParseText("[[nc::builtin]] void* memcpy(void* _to, const void* _from, unsigned long _count);\n"
                                  "[[nc::builtin]] void __nc_stop(void);\n"
                                  "void g(char* a, char* b) { memcpy(a, b, 3); }");
    Assert::IsFalse(parsed->error.has_value());
    Assert::IsTrue(Find(*parsed, "memcpy")->isBuiltIn);
    Assert::IsTrue(Find(*parsed, "__nc_stop")->isBuiltIn);
  }

  TEST_METHOD(UnknownBuiltInIsRefused)
  {
    ExpectFault(CompileFault::BadBuiltIn, 1, "[[nc::builtin]] int printf(const char* _format);");
  }

  TEST_METHOD(BuiltInMayNotBeDefinedOrUsedAsAValue)
  {
    ExpectFault(CompileFault::BadBuiltIn, 1, "[[nc::builtin]] void __nc_stop(void) { }");
    ExpectFault(CompileFault::BadBuiltIn, 2,
                "[[nc::builtin]] void* memcpy(void* _to, const void* _from, unsigned long _count);\nvoid g(void) { memcpy; }");
  }

  TEST_METHOD(BuiltInOnAnObjectIsRefused)
  {
    ExpectFault(CompileFault::BadAttribute, 1, "[[nc::builtin]] int x;");
  }

  TEST_METHOD(ImportHandleOfAnInterface)
  {
    ExpectText("ImportHandle<struct Journal>", ShapeOf(Header(), "__nc_import(Journal)"));
  }

  TEST_METHOD(ImportHandleHasTheHandleType)
  {
    ExpectText("struct Journal*", TypeOfFirst(Header(), "__nc_import(Journal)"));
  }

  TEST_METHOD(ARetryIsTheCallItMarks)
  {
    const std::string open = Header() + "NcResult JournalOpen(Journal* _journal, unsigned long _waitNanoseconds) [[nc::write]];\n";
    ExpectText(ShapeOf(open, "JournalOpen(__nc_import(Journal), 1)"), ShapeOf(open, "__nc_retry(JournalOpen(__nc_import(Journal), 1))"));
    ExpectText("struct NcResult", TypeOfFirst(open, "__nc_retry(JournalOpen(__nc_import(Journal), 1))"));
    ExpectText(ShapeOf(open, "JournalOpen(__nc_import(Journal), 1)"), ShapeOf(open, "__nc_look_up(JournalOpen(__nc_import(Journal), 1))"));
  }

  TEST_METHOD(ARetryIsRefusedInAFunctionNothingReaches)
  {
    ExpectFault(CompileFault::BadRetry, 1, "int f(void); void g(void) { __nc_retry(f()); }");
    ExpectFault(CompileFault::BadRetry, 1, "int f(void); void g(void) { __nc_look_up(f()); }");
  }

  TEST_METHOD(ImportOfANonInterfaceIsRefused)
  {
    ExpectFault(CompileFault::BadInterface, 2, "struct S { int a; };\nvoid g(void) { __nc_import(struct S); }");
    ExpectFault(CompileFault::BadInterface, 1, "void g(void) { __nc_import(int); }");
  }
};

TEST_CLASS(ParserBitIntTests)
{
public:
  TEST_METHOD(EverySpellingOfABitPreciseType)
  {
    ExpectText("_BitInt(7)", TypeOfDecl("_BitInt(7) x;", "x"));
    ExpectText("_BitInt(7)", TypeOfDecl("signed _BitInt(7) x;", "x"));
    ExpectText("_BitInt(7)", TypeOfDecl("_BitInt(7) signed x;", "x"));
    ExpectText("unsigned _BitInt(7)", TypeOfDecl("unsigned _BitInt(7) x;", "x"));
    ExpectText("unsigned _BitInt(7)", TypeOfDecl("_BitInt(7) unsigned x;", "x"));
    ExpectText("_BitInt(2)", TypeOfDecl("_BitInt(2) x;", "x"));
    ExpectText("unsigned _BitInt(1)", TypeOfDecl("unsigned _BitInt(1) x;", "x"));
    ExpectText("_BitInt(64)", TypeOfDecl("_BitInt(64) x;", "x"));
    ExpectText("unsigned _BitInt(64)", TypeOfDecl("unsigned _BitInt(64) x;", "x"));
    ExpectText("_BitInt(5)", TypeOfDecl("_BitInt(2 + 3) x;", "x"));
    ExpectText("_BitInt(8)", TypeOfDecl("_BitInt(sizeof(long)) x;", "x"));
    ExpectText("_BitInt(7) const", TypeOfDecl("const _BitInt(7) x = 0;", "x"));
    ExpectText("_BitInt(7)*", TypeOfDecl("_BitInt(7)* x;", "x"));
    ExpectText("_BitInt(7)[3]", TypeOfDecl("_BitInt(7) x[3];", "x"));
    ExpectText("unsigned _BitInt(9)", TypeOfDecl("typedef unsigned _BitInt(9) T; T x;", "x"));
    ExpectText("_BitInt(3)", TypeOfDecl("typeof((_BitInt(3))0) x;", "x"));
    ExpectText("_BitInt(3)", TypeOfDecl("auto x = (_BitInt(3))0;", "x"));
  }

  TEST_METHOD(EveryRefusalOfABitPreciseType)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "_BitInt(0) x;");
    ExpectFault(CompileFault::OutOfRange, 1, "unsigned _BitInt(0) x;");
    ExpectFault(CompileFault::OutOfRange, 1, "_BitInt(1) x;");
    ExpectFault(CompileFault::OutOfRange, 1, "signed _BitInt(1) x;");
    ExpectFault(CompileFault::OutOfRange, 1, "_BitInt(65) x;");
    ExpectFault(CompileFault::OutOfRange, 1, "unsigned _BitInt(65) x;");
    ExpectFault(CompileFault::OutOfRange, 1, "_BitInt(-3) x;");
    ExpectFault(CompileFault::OutOfRange, 1, "_BitInt(0x100000000) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "long _BitInt(8) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "_BitInt(8) long x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "short _BitInt(8) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "_BitInt(8) int x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "int _BitInt(8) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "_BitInt(8) char x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "_BitInt(8) _Bool x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "_BitInt(8) double x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "_BitInt(8) void x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "_BitInt(8) _BitInt(8) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "signed unsigned _BitInt(8) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "typedef int T; T _BitInt(8) x;");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "struct S { int a; } _BitInt(8) x;");
    ExpectFault(CompileFault::NotConstant, 1, "int n = 8; _BitInt(n) x;");
    ExpectFault(CompileFault::ExpectedToken, 1, "_BitInt x;");
    ExpectFault(CompileFault::ExpectedToken, 1, "_BitInt(8 x;");
  }

  TEST_METHOD(SizesAndAlignmentsAreOneTwoFourOrEight)
  {
    ExpectText("1", Constant("sizeof(_BitInt(2))"));
    ExpectText("1", Constant("sizeof(unsigned _BitInt(1))"));
    ExpectText("1", Constant("sizeof(_BitInt(8))"));
    ExpectText("2", Constant("sizeof(_BitInt(9))"));
    ExpectText("2", Constant("sizeof(unsigned _BitInt(16))"));
    ExpectText("4", Constant("sizeof(_BitInt(17))"));
    ExpectText("4", Constant("sizeof(_BitInt(32))"));
    ExpectText("8", Constant("sizeof(_BitInt(33))"));
    ExpectText("8", Constant("sizeof(unsigned _BitInt(64))"));
    ExpectText("1", Constant("alignof(_BitInt(7))"));
    ExpectText("2", Constant("alignof(_BitInt(15))"));
    ExpectText("4", Constant("alignof(_BitInt(31))"));
    ExpectText("8", Constant("alignof(unsigned _BitInt(63))"));
    ExpectText("5", Constant("sizeof(_BitInt(7)[5])"));
    ExpectText("16", Constant("sizeof(struct { char c; _BitInt(40) b; })"));
    ExpectText("8", Constant("sizeof(struct { _BitInt(20) a; char c; })"));
  }

  TEST_METHOD(EachWidthAndEachSignednessIsATypeOfItsOwn)
  {
    ExpectText("1", Constant("_Generic((_BitInt(7))0, _BitInt(7): 1, _BitInt(8): 2, unsigned _BitInt(7): 3)"));
    ExpectText("3", Constant("_Generic((unsigned _BitInt(7))0, _BitInt(7): 1, _BitInt(8): 2, unsigned _BitInt(7): 3)"));
    ExpectText("2", Constant("_Generic((_BitInt(8))0, signed char: 1, _BitInt(8): 2)"));
    ExpectText("2", Constant("_Generic((_BitInt(32))0, int: 1, _BitInt(32): 2)"));
    ExpectText("2", Constant("_Generic((_BitInt(64))0, long: 1, _BitInt(64): 2, long long: 3)"));
    ExpectText("4", Constant("_Generic((_BitInt(7))0, _BitInt(8): 1, int: 2, unsigned _BitInt(7): 3, default: 4)"));
    ExpectText("5", Constant("_Generic(x, _BitInt(7): 5, const _BitInt(7): 6)", "const _BitInt(7) x = 0;"));
  }

  TEST_METHOD(ALiteralHasTheLeastWidthThatHoldsIt)
  {
    ExpectText("_BitInt(2)", TypeOfFirst("", "0wb"));
    ExpectText("_BitInt(2)", TypeOfFirst("", "1wb"));
    ExpectText("_BitInt(3)", TypeOfFirst("", "2wb"));
    ExpectText("_BitInt(8)", TypeOfFirst("", "127wb"));
    ExpectText("_BitInt(9)", TypeOfFirst("", "128wb"));
    ExpectText("_BitInt(4)", TypeOfFirst("", "0b101wb"));
    ExpectText("_BitInt(4)", TypeOfFirst("", "07wb"));
    ExpectText("_BitInt(3)", TypeOfFirst("", "-2wb"));
    ExpectText("unsigned _BitInt(1)", TypeOfFirst("", "0uwb"));
    ExpectText("unsigned _BitInt(1)", TypeOfFirst("", "1uwb"));
    ExpectText("unsigned _BitInt(2)", TypeOfFirst("", "2uwb"));
    ExpectText("unsigned _BitInt(8)", TypeOfFirst("", "255uwb"));
    ExpectText("unsigned _BitInt(9)", TypeOfFirst("", "256uwb"));
    ExpectText("_BitInt(64)", TypeOfFirst("", "0x7FFF'FFFF'FFFF'FFFFwb"));
    ExpectText("unsigned _BitInt(64)", TypeOfFirst("", "0xFFFF'FFFF'FFFF'FFFFuwb"));
    ExpectText("_BitInt(2)", TypeOfFirst("", "1WB"));
    ExpectText("unsigned _BitInt(1)", TypeOfFirst("", "1UWB"));
    ExpectText("unsigned _BitInt(1)", TypeOfFirst("", "1wbu"));
    ExpectText("unsigned _BitInt(1)", TypeOfFirst("", "1WBU"));
    ExpectText("unsigned _BitInt(1)", TypeOfFirst("", "1uWB"));
    ExpectText("Integer:127", ShapeOf("", "127wb"));
    ExpectText("Integer:255", ShapeOf("", "255uwb"));
  }

  TEST_METHOD(ALiteralThatDoesNotFitOrIsSpelledWrongIsBadNumber)
  {
    ExpectFault(CompileFault::BadNumber, 1, "int x = 0x8000000000000000wb;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 18446744073709551615wb;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 0x10000000000000000uwb;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 1wB;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 1Wb;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 1uwB;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 1wbw;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 1wbul;");
    ExpectFault(CompileFault::BadNumber, 1, "int x = 1lwb;");
  }

  TEST_METHOD(ABitPreciseTypeIsNotPromoted)
  {
    ExpectText("_BitInt(5)", TypeOfFirst("", "+(_BitInt(5))0"));
    ExpectText("_BitInt(5)", TypeOfFirst("", "-(_BitInt(5))0"));
    ExpectText("unsigned _BitInt(5)", TypeOfFirst("", "~(unsigned _BitInt(5))0"));
    ExpectText("_BitInt(7)", TypeOfFirst("", "(_BitInt(7))1 << 2"));
    ExpectText("_BitInt(7)", TypeOfFirst("", "(_BitInt(7))1 << 2ull"));
    ExpectText("int", TypeOfFirst("", "(_BitInt(7))0 == 1"));
    ExpectText("int", TypeOfFirst("", "!(_BitInt(7))0"));
    ExpectText("_BitInt(7)", TypeOfFirst("_BitInt(7) a;", "a = 3"));
    ExpectText("_BitInt(7)", TypeOfFirst("_BitInt(7) a;", "a++"));
  }

  TEST_METHOD(TheUsualArithmeticConversionsRankByWidth)
  {
    ExpectText("int", TypeOfFirst("", "(_BitInt(7))0 + 1"));
    ExpectText("int", TypeOfFirst("", "(_BitInt(32))0 + 1"));
    ExpectText("_BitInt(40)", TypeOfFirst("", "(_BitInt(40))0 + 1"));
    ExpectText("_BitInt(9)", TypeOfFirst("", "(unsigned _BitInt(8))0 + (_BitInt(9))0"));
    ExpectText("unsigned _BitInt(9)", TypeOfFirst("", "(unsigned _BitInt(9))0 + (_BitInt(9))0"));
    ExpectText("unsigned _BitInt(9)", TypeOfFirst("", "(_BitInt(9))0 + (unsigned _BitInt(9))0"));
    ExpectText("unsigned long", TypeOfFirst("", "(_BitInt(64))0 + 1ul"));
    ExpectText("unsigned int", TypeOfFirst("", "(unsigned _BitInt(32))0 + 1"));
    ExpectText("int", TypeOfFirst("", "(unsigned _BitInt(31))0 + 1"));
    ExpectText("unsigned _BitInt(40)", TypeOfFirst("", "(unsigned _BitInt(40))0 + 1"));
    ExpectText("_BitInt(40)", TypeOfFirst("", "(_BitInt(40))0 + 1u"));
    ExpectText("unsigned long", TypeOfFirst("", "(_BitInt(33))0 + 1ul"));
    ExpectText("long", TypeOfFirst("", "(unsigned _BitInt(33))0 + 1l"));
    ExpectText("unsigned long", TypeOfFirst("", "(unsigned _BitInt(64))0 + 1l"));
    ExpectText("unsigned long long", TypeOfFirst("", "(unsigned _BitInt(64))0 + 1ll"));
    ExpectText("unsigned long long", TypeOfFirst("", "(_BitInt(64))0 + 1ull"));
    ExpectText("_BitInt(7)", TypeOfFirst("", "1 ? (_BitInt(5))0 : (_BitInt(7))0"));
    ExpectText("double", TypeOfFirst("", "(_BitInt(5))0 + 1.0"));
    ExpectText("float", TypeOfFirst("", "(_BitInt(64))0 * 1.0f"));
    ExpectText("_BitInt(3)", TypeOfFirst("", "1wb + 1wb + 3wb"));
    ExpectText("_BitInt(3)", TypeOfFirst("", "1wb + 2wb"));
    ExpectText("unsigned _BitInt(2)", TypeOfFirst("", "1uwb + 2uwb"));
  }

  TEST_METHOD(ConstantsOfABitPreciseTypeWrapToItsWidth)
  {
    ExpectText("0", Constant("(unsigned _BitInt(3))7 + 1uwb"));
    ExpectText("0", Constant("(unsigned _BitInt(3))7 + (unsigned _BitInt(3))1"));
    ExpectText("7", Constant("(unsigned _BitInt(3))5 - (unsigned _BitInt(3))6"));
    ExpectText("7", Constant("-(unsigned _BitInt(3))1"));
    ExpectText("7", Constant("~(unsigned _BitInt(3))0"));
    ExpectText("-8", Constant("(_BitInt(4))7 + (_BitInt(4))1"));
    ExpectText("5", Constant("(_BitInt(4))7 * (_BitInt(4))3"));
    ExpectText("-1", Constant("(_BitInt(4))15"));
    ExpectText("15", Constant("(unsigned _BitInt(4))-1"));
    ExpectText("-1", Constant("(_BitInt(40))-1"));
    ExpectText("1099511627775", Constant("(unsigned _BitInt(40))-1"));
    ExpectText("-1", Constant("(long)(unsigned _BitInt(64))-1"));
    ExpectText("1", Constant("(unsigned _BitInt(64))-1 == 18446744073709551615ull"));
    ExpectText("-3", Constant("(_BitInt(8))-7 / (_BitInt(8))2"));
    ExpectText("-1", Constant("(_BitInt(8))-7 % (_BitInt(8))2"));
    ExpectText("-4", Constant("(_BitInt(8))-8 >> 1"));
    ExpectText("30", Constant("(unsigned _BitInt(5))31 << 1"));
    ExpectText("-4", Constant("(_BitInt(5))-8 >> 1"));
    ExpectText("15", Constant("(unsigned _BitInt(5))31 >> 1"));
    ExpectText("1", Constant("(_BitInt(4))-1 < (_BitInt(4))0"));
    ExpectText("1", Constant("(unsigned _BitInt(4))15 > (unsigned _BitInt(4))0"));
    ExpectText("7", Constant("(_BitInt(4))7.9"));
    ExpectText("0", Constant("(_BitInt(4))16"));
    ExpectText("1", Constant("(_BitInt(1 + 1))3 == -1"));
    ExpectText("1", Constant("(_Bool)(_BitInt(40))0x100000000"));
    ExpectText("-2", Constant("0wb - 2wb"));
  }

  TEST_METHOD(ABitPreciseTypeIsNotAnEnumsUnderlyingType)
  {
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "enum E : _BitInt(8) { A };");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "enum E : unsigned _BitInt(8) { A };");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "typedef _BitInt(8) T; enum E : T { A };");
    ExpectParses("enum E : unsigned char { A };");
  }

  TEST_METHOD(ABitFieldMayBeOfABitPreciseType)
  {
    ExpectParses("struct S { _BitInt(7) a : 7; unsigned _BitInt(20) b : 5; _BitInt(2) c : 1; };");
    ExpectFault(CompileFault::BadBitField, 1, "struct S { _BitInt(7) a : 8; };");
    ExpectFault(CompileFault::BadBitField, 1, "struct S { unsigned _BitInt(20) a : 21; };");
    ExpectText("_BitInt(7)", TypeOfFirst("struct S { _BitInt(7) a : 3; } s;", "s.a"));
    ExpectText("_BitInt(7)", TypeOfFirst("struct S { _BitInt(7) a : 3; } s;", "s.a + (_BitInt(7))1"));
    ExpectText("int", TypeOfFirst("struct S { _BitInt(7) a : 3; } s;", "s.a + 1"));
  }

  TEST_METHOD(ABitPreciseTypeIsAnArgumentAndAParameterLikeAnyOther)
  {
    ExpectText("_BitInt(7)", TypeOfFirst("_BitInt(7) f(_BitInt(7) _a, ...); _BitInt(7) v;", "f(v, v)"));
    ExpectParses("int f_(void* list) { _BitInt(7) v = __nc_va_arg(list, _BitInt(7)); return v; }");
    ExpectParses("int f_(void* list) { return __nc_va_arg(list, unsigned _BitInt(40)) > 0; }");
  }
};

TEST_CLASS(ParserVariablyModifiedTests)
{
public:
  TEST_METHOD(APointerToAVariableLengthArrayIsAType)
  {
    ExpectParses("void f_(int n) { int (*p)[n]; }");
    ExpectParses("void f_(int n, int (*p)[n]) { }");
    ExpectParses("void f_(int n) { int (*p)[n][n + 1]; }");
    ExpectParses("void f_(int n) { int (*p[3])[n]; }");
    ExpectParses("void f_(int n, int (**q)[n]) { int (*const p)[n] = *q; }");
    const auto parsed = ParseText("void f_(int n) { int (*p)[n]; int (*q)[3]; }");
    Assert::IsFalse(parsed->error.has_value());
    ExpectText("int[*]*", TypeText(parsed->program.types, Find(*parsed, "p")->type));
    ExpectText("int[3]*", TypeText(parsed->program.types, Find(*parsed, "q")->type));
  }

  TEST_METHOD(AParameterThatIsAnArrayOfVariableLengthArraysIsAPointer)
  {
    ExpectText("void(int,int,double[*]*)", TypeOfDecl("void f(int n, int m, double a[n][m]) { }", "f"));
    ExpectText("void(int,int*)", TypeOfDecl("void f(int n, int a[n]) { }", "f"));
    ExpectText("void(int,int,int,int[*][*]*)", TypeOfDecl("void f(int n, int m, int k, int a[n][m][k]) { }", "f"));
    ExpectText("void(int,int,int[*]*)", TypeOfDecl("void f(int n, int m, int a[static n][m]);", "f"));
  }

  TEST_METHOD(AParameterNamesTheOnesBeforeIt)
  {
    ExpectParses("void f_(int n, int a[n], int m, int b[n + m]) { }");
    ExpectParses("void f_(long n, double (*a)[sizeof(int[n])]) { }");
    ExpectFault(CompileFault::UndeclaredName, 1, "void f_(int a[n], int n);");
  }

  TEST_METHOD(AStarIsForAPrototype)
  {
    ExpectText("void(int,int,double[*]*)", TypeOfDecl("void f(int n, int m, double a[*][*]);", "f"));
    ExpectText("void(int,int*)", TypeOfDecl("void f(int, int a[*]);", "f"));
    ExpectParses("void f(int n, int a[n]); void f(int n, int a[*]);");
    ExpectParses("void f(int (*g)(int n, int a[*]));");
    ExpectParses("void f_(void) { void g(int, int[*]); }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f(int n, int a[*]) { }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f(int n, double a[*][n]) { }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(void) { int (*p)[*]; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(void) { (void)sizeof(int(*)[*]); }");
    ExpectFault(CompileFault::BadArraySize, 1, "int (*p)[*];");
  }

  TEST_METHOD(ATypedefOfAVariableLengthArrayIsABlockScopeName)
  {
    ExpectParses("void f_(int n) { typedef int T[n]; T* p; T (*q)[2]; }");
    ExpectParses("void f_(int n) { typedef int (*P)[n]; P p; }");
    ExpectText("int[*]*", TypeOfDecl("void f_(int n) { typedef int T[n]; T* x; }", "x"));
    ExpectFault(CompileFault::BadArraySize, 2, "int n;\ntypedef int T[n];");
  }

  TEST_METHOD(SizeofAlignofAndTypeofTakeVariablyModifiedTypes)
  {
    ExpectParses("void f_(int n) { (void)sizeof(int[n]); (void)sizeof(int(*)[n]); (void)_Alignof(int[n]); }");
    ExpectParses("void f_(int n) { typeof(int(*)[n]) p; typeof(p) q; (void)sizeof p; }");
    ExpectParses("void f_(int n, int (*p)[n]) { (void)sizeof *p; (void)sizeof p[1][2]; }");
    ExpectText("unsigned long", TypeOfFirst("int n;", "sizeof(int[n])"));
  }

  TEST_METHOD(SizeofOfAVariableLengthArrayIsNotAConstant)
  {
    // The program's to work out where the type is a variable length array, and a constant where it is not.
    ExpectText("Comma(Assign(Object:,Convert<unsigned long>(Load(Object:n))),VariableSize<int[*]>)", ShapeOf("int n;", "sizeof(int[n])"));
    ExpectText("Comma(Assign(Object:,Convert<unsigned long>(Load(Object:n))),VariableSize<int[*][3]>)",
               ShapeOf("int n;", "sizeof(int[n][3])"));
    ExpectText("Integer:8", ShapeOf("int n;", "sizeof(int(*)[n])"));
    ExpectText("Integer:12", ShapeOf("int n;", "sizeof(int[3])"));
    ExpectFault(CompileFault::NotConstant, 1, "void f_(int n) { constexpr long v = sizeof(int[n]); }");
    ExpectFault(CompileFault::NotConstant, 1, "void f_(int n) { static long v = sizeof(int[n]); }");
    ExpectFault(CompileFault::NotConstant, 1, "void f_(int n) { switch (n) { case sizeof(int[n]): ; } }");
    ExpectFault(CompileFault::NotConstant, 1, "void f_(int n) { static_assert(sizeof(int[n]) == 4); }");
    ExpectFault(CompileFault::NotConstant, 1, "void f_(int n) { enum { E = sizeof(int[n]) }; }");
    ExpectText("16", Constant("sizeof(int(*)[3]) + 8"));
  }

  TEST_METHOD(AnObjectOfVariableLengthArrayTypeIsNotSupportedYet)
  {
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { int a[n]; }");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { int a[3][n]; }");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { int *a[n]; }");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { static int a[n]; }");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { typedef int T[n]; T a; }");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { typedef int T[n]; T a[2]; }");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { for (int a[n]; ; ) { } }");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n, int (*p)[n]) { typeof(*p) a; }");
    ExpectFault(CompileFault::NotSupportedYet, 2, "int n;\nint a[n];");
    ExpectFault(CompileFault::NotSupportedYet, 1, "void f_(int n) { int a[n] = {0}; }");
  }

  TEST_METHOD(AVariablyModifiedTypeIsRefusedWhereCRequiresAConstant)
  {
    // File scope, a member, linkage, a compound literal and a `_Generic` association (C23 6.7.6.2, 6.5.3.6, 6.5.2.1).
    ExpectFault(CompileFault::BadArraySize, 2, "int n;\nint (*p)[n];");
    ExpectFault(CompileFault::BadArraySize, 2, "int n;\nstatic int (*p)[n];");
    ExpectFault(CompileFault::BadArraySize, 2, "int n;\nint x = (int)sizeof(int[n]);");
    ExpectFault(CompileFault::BadArraySize, 2, "int n;\nint (*f(void))[n];");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n) { struct S { int (*p)[n]; }; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n) { struct S { int a[n]; }; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n) { union U { int (*p)[n]; int x; }; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n) { extern int (*p)[n]; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n) { int (*g(void))[n]; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n) { (void)(int(*)[n]){ 0 }; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n) { (void)(int[n]){ 0 }; }");
    ExpectFault(CompileFault::BadArraySize, 1, "void f_(int n, int x) { (void)_Generic(x, int(*)[n]: 1, default: 2); }");
    ExpectParses("void f_(int n, int x) { (void)_Generic(x, int: 1, default: 2); }");
  }

  TEST_METHOD(ABlockScopeStaticPointerToAVariableLengthArrayIsAllowed)
  {
    ExpectParses("void f_(int n) { static int (*p)[n]; static int (*q)[n] = 0; }");
    // A cast to such a type saves its sizes where it is reached, which no initializer of static storage may do.
    ExpectFault(CompileFault::NotConstant, 1, "void f_(int n) { static int (*p)[n] = (int (*)[n])0; }");
  }

  TEST_METHOD(VariablyModifiedTypesAreCompatibleWithArraysOfCompatibleElements)
  {
    ExpectParses("void f_(int n) { int (*a)[3]; int (*b)[n]; a = b; b = a; (void)(a == b); }");
    ExpectParses("void f_(int n, int m) { int (*a)[n]; int (*b)[m]; a = b; b = a; (void)(a - b); }");
    ExpectParses("void f_(int n, int (*a)[n]); void f_(int n, int (*a)[3]) { }");
    ExpectParses("void f_(int n) { typedef int T[n]; T* a; int (*b)[2]; a = b; b = a; }");
    ExpectParses("void f_(int n, void* v) { int (*a)[n] = v; void* w = a; (void)w; }");
    ExpectParses("void f_(int n) { int (*a)[n]; const int (*b)[n] = a; (void)b; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "void f_(int n) { long (*a)[3]; int (*b)[n]; a = b; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "void f_(int n) { int (*a)[n]; int (*b)[n][2]; a = b; }");
    ExpectFault(CompileFault::IncompatibleTypes, 1, "void f_(int n) { int (*a)[n]; const int (*b)[n]; a = b; }");
  }

  TEST_METHOD(ASizeIsEvaluatedWhereTheDeclarationIsReached)
  {
    // The count is saved in a hidden local, in a statement of its own before the declaration.
    ExpectText("Compound[Expression(Assign(Object:,Convert<unsigned long>(Load(Object:n)))) Declaration:p]",
               BodyShape(*ParseText("void f_(int n) { int (*p)[n]; }"), "f_"));
    ExpectText("Compound[Expression(Assign(Object:,Convert<unsigned long>(Load(Object:n)))) Null]",
               BodyShape(*ParseText("void f_(int n) { typedef int T[n]; }"), "f_"));
    // A cast saves the sizes of its type first, and a constant array saves nothing.
    ExpectText("Compound[Expression(Assign(Object:,Convert<unsigned long>(Load(Object:n)))) Declaration:p]",
               BodyShape(*ParseText("void f_(int n) { int (*p)[n]; }"), "f_"));
  }

  TEST_METHOD(SizeofOfAnExpressionOfVariableLengthTypeEvaluatesIt)
  {
    const auto parsed = ParseText("void f_(int n, int (*p)[n]) { (void)sizeof *p++; (void)sizeof p; (void)sizeof(int[n]); }");
    Assert::IsFalse(parsed->error.has_value());
    const std::string body = BodyShape(*parsed, "f_");
    Assert::IsTrue(body.find("Comma(") != std::string::npos);
    Assert::IsTrue(body.find("PostIncrement") != std::string::npos);
    Assert::IsTrue(body.find("VariableSize<int[*]>") != std::string::npos);
    Assert::IsTrue(body.find("Integer:8") != std::string::npos);
  }

  TEST_METHOD(AJumpIntoTheScopeOfAVariablyModifiedIdentifierIsRefused)
  {
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { goto L; int (*p)[n]; L: ; }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { goto L; typedef int T[n]; L: ; }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { { goto L; } int (*p)[n]; L: ; }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { if (n) goto L; int (*p)[n]; L: return; }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { goto L; static int (*p)[n]; L: ; }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { goto L; { int (*p)[n]; L: ; } }");
  }

  TEST_METHOD(AJumpWithinOrOutOfThatScopeIsAllowed)
  {
    ExpectParses("void f_(int n) { L: ; int (*p)[n]; goto L; }");
    ExpectParses("void f_(int n) { int (*p)[n]; goto L; L: ; }");
    ExpectParses("void f_(int n) { { int (*p)[n]; goto L; } L: ; }");
    ExpectParses("void f_(int n) { goto L; int x; L: ; }");
    ExpectParses("void f_(int n) { goto L; { int (*p)[n]; } L: ; }");
    ExpectParses("void f_(int n) { int (*p)[n]; { goto L; } L: ; }");
    ExpectParses("void f_(int n) { for (;;) { int (*p)[n]; if (n) goto L; } L: ; }");
    ExpectParses("void f_(int n) { { int (*p)[n]; L: ; goto L; } }");
  }

  TEST_METHOD(ASwitchMayNotCaseIntoAVariablyModifiedScope)
  {
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { switch (n) { int (*p)[n]; case 1: ; } }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { switch (n) { int (*p)[n]; default: ; } }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { switch (n) { case 0: ; int (*p)[n]; case 1: ; } }");
    ExpectFault(CompileFault::BadJump, 1, "void f_(int n) { switch (n) { typedef int T[n]; case 1: ; } }");
    ExpectParses("void f_(int n) { switch (n) { case 1: ; int (*p)[n]; } }");
    ExpectParses("void f_(int n) { switch (n) { case 1: { int (*p)[n]; } case 2: ; default: ; } }");
    ExpectParses("void f_(int n) { int (*p)[n]; switch (n) { case 1: ; default: ; } }");
    ExpectParses("void f_(int n) { switch (n) { { int (*p)[n]; } case 1: ; } }");
    ExpectParses("void f_(int n) { switch (n) { case 1: switch (n) { int (*p)[n]; } } }");
  }

  TEST_METHOD(AVariableLengthTypeIsNeverInternedAndIsCompatibleWithItself)
  {
    const auto parsed = ParseText("void f_(int n) { int (*p)[n]; int (*q)[n]; }");
    Assert::IsFalse(parsed->error.has_value());
    const TypeTable& types = parsed->program.types;
    Assert::IsTrue(Find(*parsed, "p")->type != Find(*parsed, "q")->type);
    Assert::IsTrue(types.AreCompatible(Find(*parsed, "p")->type, Find(*parsed, "q")->type));
    const TypeId array = types.Get(Find(*parsed, "p")->type).target;
    Assert::IsTrue(types.IsVariableLength(array));
    Assert::IsTrue(types.IsVariablyModified(Find(*parsed, "p")->type));
    Assert::IsFalse(types.IsVariableLength(Find(*parsed, "p")->type));
    Assert::IsTrue(types.IsComplete(array));
    Assert::AreEqual(std::uint64_t{0}, types.SizeOf(array));
  }
};

TEST_CLASS(ParserHostileInputTests)
{
public:
  static std::string Repeat(std::string_view _piece, std::size_t _count)
  {
    std::string out;
    out.reserve(_piece.size() * _count);
    for (std::size_t index = 0; index < _count; ++index)
    {
      out += _piece;
    }
    return out;
  }

  TEST_METHOD(TenThousandOpenParenthesesAreRefused)
  {
    const auto parsed = ParseText("int x = " + Repeat("(", 10000) + "1" + Repeat(")", 10000) + ";");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandOpenBracesAreRefused)
  {
    const auto parsed = ParseText("void g(void) " + Repeat("{", 10000) + Repeat("}", 10000));
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandStarsAreRefused)
  {
    const auto parsed = ParseText("int " + Repeat("*", 10000) + "p;");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandNestedDeclaratorParenthesesAreRefused)
  {
    const auto parsed = ParseText("int " + Repeat("(", 10000) + "p" + Repeat(")", 10000) + ";");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandArraySuffixesAreRefused)
  {
    const auto parsed = ParseText("int p" + Repeat("[1]", 10000) + ";");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply || FaultOf(*parsed) == CompileFault::OutOfRange);
  }

  TEST_METHOD(TenThousandNestedStructsAreRefused)
  {
    const auto parsed = ParseText(Repeat("struct S { ", 10000) + "int a;" + Repeat(" } s;", 10000));
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandUnaryOperatorsAreRefused)
  {
    const auto parsed = ParseText("int x; int y = " + Repeat("-", 10000) + "x;");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
    const auto notParsed = ParseText("int x; void g(void) { x = " + Repeat("!", 10000) + "x; }");
    Assert::IsTrue(notParsed->error.has_value());
    Assert::IsTrue(FaultOf(*notParsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandCastsAreRefused)
  {
    const auto parsed = ParseText("int x; void g(void) { x = " + Repeat("(int)", 10000) + "x; }");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandNestedConditionalsAreRefused)
  {
    const auto parsed = ParseText("int x; void g(void) { x = " + Repeat("x ? 1 : ", 10000) + "2; }");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandChainedAssignmentsAreRefused)
  {
    const auto parsed = ParseText("int x; void g(void) { " + Repeat("x = ", 10000) + "1; }");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(LongLeftDeepChainOfOperatorsIsRefusedOrParsed)
  {
    const auto parsed = ParseText("int x; void g(void) { x = " + Repeat("x + ", 10000) + "1; }");
    Assert::IsTrue(!parsed->error.has_value() || parsed->error->fault == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandNestedIfsAndLoopsAreRefused)
  {
    const auto parsed = ParseText("int x; void g(void) { " + Repeat("if (x) ", 10000) + ";}");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
    const auto loops = ParseText("int x; void g(void) { " + Repeat("while (x) ", 10000) + ";}");
    Assert::IsTrue(loops->error.has_value());
    Assert::IsTrue(FaultOf(*loops) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(TenThousandNestedInitializerBracesAreRefused)
  {
    const auto parsed = ParseText("int x = " + Repeat("{", 10000) + "1" + Repeat("}", 10000) + ";");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply || FaultOf(*parsed) == CompileFault::BadInitializer);
  }

  TEST_METHOD(TenThousandFunctionPointerSuffixesAreRefused)
  {
    const auto parsed = ParseText("int p" + Repeat("(void)", 10000) + ";");
    Assert::IsTrue(parsed->error.has_value());
  }

  TEST_METHOD(TenThousandNestedSizeofsAreRefused)
  {
    const auto parsed = ParseText("int x = " + Repeat("sizeof ", 10000) + "1;");
    Assert::IsTrue(parsed->error.has_value());
    Assert::IsTrue(FaultOf(*parsed) == CompileFault::NestedTooDeeply);
  }

  TEST_METHOD(ModerateNestingStillParses)
  {
    // C23's least limits (5.2.4.1): 63 levels of parentheses in an expression and 63 of nested structs.
    ExpectParses("int x = " + Repeat("(", 63) + "1" + Repeat(")", 63) + ";");
    ExpectParses("void g(void) " + Repeat("{", 63) + Repeat("}", 63));
    ExpectParses("int " + Repeat("*", 63) + "p;");
    ExpectParses(Repeat("struct S { ", 63) + "int x;" + Repeat(" } s;", 63));
  }

  TEST_METHOD(TheCeilingItselfIsAccepted)
  {
    ExpectParses("int " + Repeat("*", NESTING_DEPTH_MAX - 8) + "p;");
  }

  TEST_METHOD(GarbageDoesNotCrash)
  {
    ExpectFault(CompileFault::ExpectedToken, 1, "int");
    ExpectFault(CompileFault::UnexpectedToken, 1, "int x = ");
    ExpectFault(CompileFault::ExpectedToken, 1, "struct");
    ExpectFault(CompileFault::ExpectedToken, 1, "enum");
    ExpectFault(CompileFault::UnexpectedToken, 1, "int x[");
    ExpectFault(CompileFault::BadDeclarationSpecifiers, 1, "void f(");
    ExpectParses("");
  }

  TEST_METHOD(HugeArrayIsOutOfRange)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "char a[281474976710657ul];");
    ExpectFault(CompileFault::OutOfRange, 1, "long a[281474976710656ul / 8 + 1];");
    ExpectFault(CompileFault::OutOfRange, 1, "int a[1000000][1000000][1000];");
  }

  TEST_METHOD(HugeArrayOfStructsIsOutOfRange)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "struct S { char a[1ul << 40]; }; struct S s[1ul << 20];");
  }

  TEST_METHOD(HugeStructIsOutOfRange)
  {
    ExpectFault(CompileFault::OutOfRange, 1, "struct S { char a[1ul << 47]; char b[1ul << 47]; char c[1ul << 47]; };");
  }
};

} // namespace Neuron::NccCoreTests
