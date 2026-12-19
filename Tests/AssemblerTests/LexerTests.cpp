// Tests/AssemblerTests/LexerTests.cpp
//
// The line lexer of the text form (Design/Components.md, "The text form", "What a field may be").
#include "pch.h"
#include "Tools/Assembler/Lexer.h"
#include "Tools/Assembler/Assembler.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AssemblerTests
{

namespace
{

std::vector<Assembler::Token> Lex(std::string_view _line)
{
  std::vector<Assembler::Token> tokens;
  Assert::AreEqual(std::uint32_t{0}, static_cast<std::uint32_t>(Assembler::LexLine(_line, tokens)));
  return tokens;
}

void ExpectLexFault(Assembler::AssembleFault _expected, std::string_view _line)
{
  std::vector<Assembler::Token> tokens;
  Assert::AreEqual(static_cast<std::uint32_t>(_expected), static_cast<std::uint32_t>(Assembler::LexLine(_line, tokens)));
}

// The one token of a line that is a number.
Assembler::Token Number(std::string_view _line)
{
  const std::vector<Assembler::Token> tokens = Lex(_line);
  Assert::AreEqual(std::size_t{1}, tokens.size());
  return tokens.empty() ? Assembler::Token{} : tokens.front();
}

bool IsKind(const Assembler::Token& _token, Assembler::TokenKind _kind)
{
  return _token.kind == _kind;
}

} // namespace

TEST_CLASS(LexerTests)
{
public:
  TEST_METHOD(AnInstructionIsItsNameAndItsFields)
  {
    const std::vector<Assembler::Token> tokens = Lex("    add64   s4, s1, s2");
    Assert::AreEqual(std::size_t{6}, tokens.size());
    Assert::IsTrue(IsKind(tokens[0], Assembler::TokenKind::Name));
    Assert::IsTrue(tokens[0].text == "add64");
    Assert::IsTrue(tokens[1].text == "s4");
    Assert::IsTrue(IsKind(tokens[2], Assembler::TokenKind::Comma));
    Assert::IsTrue(tokens[3].text == "s1");
    Assert::IsTrue(IsKind(tokens[4], Assembler::TokenKind::Comma));
    Assert::IsTrue(tokens[5].text == "s2");
  }

  TEST_METHOD(ACommentRunsToTheEndOfTheLine)
  {
    Assert::AreEqual(std::size_t{2}, Lex("ret s5 ; NcOutcomeDone, no detail").size());
    Assert::AreEqual(std::size_t{0}, Lex("; nothing but a comment").size());
    Assert::AreEqual(std::size_t{0}, Lex("").size());
    Assert::AreEqual(std::size_t{0}, Lex(" \t \r").size());
  }

  TEST_METHOD(ASemicolonInATextIsNoComment)
  {
    const std::vector<Assembler::Token> tokens = Lex(".bytes \"a;b\" ; and this is one");
    Assert::AreEqual(std::size_t{2}, tokens.size());
    Assert::IsTrue(IsKind(tokens[0], Assembler::TokenKind::Directive));
    Assert::IsTrue(tokens[0].text == "bytes");
    Assert::IsTrue(IsKind(tokens[1], Assembler::TokenKind::Text));
    Assert::IsTrue(tokens[1].text == "a;b");
  }

  TEST_METHOD(ALabelIsANameAndAColon)
  {
    const std::vector<Assembler::Token> tokens = Lex("next_1: ld8u s5, s1, 0");
    Assert::IsTrue(IsKind(tokens[0], Assembler::TokenKind::Name));
    Assert::IsTrue(tokens[0].text == "next_1");
    Assert::IsTrue(IsKind(tokens[1], Assembler::TokenKind::Colon));
    Assert::IsTrue(tokens[2].text == "ld8u");
  }

  TEST_METHOD(AnInterfaceAndItsOperationAreOneToken)
  {
    const std::vector<Assembler::Token> tokens = Lex("calli s0, Console.Write");
    Assert::AreEqual(std::size_t{4}, tokens.size());
    Assert::IsTrue(IsKind(tokens[3], Assembler::TokenKind::Qualified));
    Assert::IsTrue(tokens[3].text == "Console");
    Assert::IsTrue(tokens[3].second == "Write");
  }

  TEST_METHOD(TheMarksOfAValue)
  {
    const std::vector<Assembler::Token> tokens = Lex(".param block 16 { u32*2 @0, handle lend Journal*1 @8 } =");
    const Assembler::TokenKind expected[] = {
      Assembler::TokenKind::Directive, Assembler::TokenKind::Name,       Assembler::TokenKind::Integer, Assembler::TokenKind::OpenBrace,
      Assembler::TokenKind::Name,      Assembler::TokenKind::Star,       Assembler::TokenKind::Integer, Assembler::TokenKind::At,
      Assembler::TokenKind::Integer,   Assembler::TokenKind::Comma,      Assembler::TokenKind::Name,    Assembler::TokenKind::Name,
      Assembler::TokenKind::Name,      Assembler::TokenKind::Star,       Assembler::TokenKind::Integer, Assembler::TokenKind::At,
      Assembler::TokenKind::Integer,   Assembler::TokenKind::CloseBrace, Assembler::TokenKind::Equals,
    };
    Assert::AreEqual(std::size(expected), tokens.size());
    for (std::size_t index = 0; index < tokens.size() && index < std::size(expected); ++index)
    {
      Assert::IsTrue(IsKind(tokens[index], expected[index]));
    }
  }

  TEST_METHOD(NumbersInEveryWayTheyAreWritten)
  {
    Assert::AreEqual(std::uint64_t{42}, Number("42").bits);
    Assert::IsFalse(Number("42").isNegative);
    Assert::AreEqual(std::uint64_t{0x2A}, Number("0x2A").bits);
    Assert::AreEqual(std::uint64_t{0x2A}, Number("0X2a").bits);
    Assert::AreEqual(0xFFFFFFFFFFFFFFF9u, Number("-7").bits);
    Assert::IsTrue(Number("-7").isNegative);
    Assert::AreEqual(0xFFFFFFFFFFFFFFFFu, Number("18446744073709551615").bits);
    Assert::AreEqual(0x8000000000000000u, Number("-9223372036854775808").bits);
    Assert::IsTrue(Number("-9223372036854775808").isNegative);
    Assert::AreEqual(0xFFFFFFFFFFFFFFF0u, Number("-0x10").bits);
  }

  TEST_METHOD(MinusZeroIsZero)
  {
    Assert::AreEqual(std::uint64_t{0}, Number("-0").bits);
    Assert::IsFalse(Number("-0").isNegative);
  }

  TEST_METHOD(ACharacterIsItsNumber)
  {
    Assert::AreEqual(std::uint64_t{65}, Number("'A'").bits);
    Assert::IsTrue(IsKind(Number("'A'"), Assembler::TokenKind::Integer));
    Assert::AreEqual(std::uint64_t{10}, Number("'\\n'").bits);
    Assert::AreEqual(std::uint64_t{0}, Number("'\\0'").bits);
    Assert::AreEqual(std::uint64_t{39}, Number("'\\''").bits);
    Assert::AreEqual(std::uint64_t{0x7F}, Number("'\\x7F'").bits);
    Assert::AreEqual(std::uint64_t{59}, Number("';'").bits);
  }

  TEST_METHOD(AFloatingPointNumberIsItsBits)
  {
    Assert::IsTrue(IsKind(Number("1.5f"), Assembler::TokenKind::Float32));
    Assert::AreEqual(std::uint64_t{0x3FC00000}, Number("1.5f").bits);
    Assert::IsTrue(IsKind(Number("1.5"), Assembler::TokenKind::Float64));
    Assert::AreEqual(0x3FF8000000000000u, Number("1.5").bits);
    Assert::AreEqual(std::uint64_t{0xBFC00000}, Number("-1.5f").bits);
    Assert::AreEqual(0x8000000000000000u, Number("-0.0").bits);
    Assert::AreEqual(0x4202A05F20000000u, Number("1.0e10").bits);
    Assert::AreEqual(0x3F50624DD2F1A9FCu, Number("1.0E-3").bits);
    // The nearest binary32 number to one tenth, which is not the nearest binary64 number cut short.
    Assert::AreEqual(std::uint64_t{0x3DCCCCCD}, Number("0.1f").bits);
    Assert::AreEqual(0x3FB999999999999Au, Number("0.1").bits);
  }

  TEST_METHOD(ALineOfMoreTokensThanTheCeilingIsTooLarge)
  {
    // A comma is the smallest token. A line is as long as the text may be, so the list of its tokens has a ceiling
    // of its own.
    std::string line(Assembler::ASSEMBLER_LINE_TOKEN_COUNT_MAX, ',');
    Assert::AreEqual(Assembler::ASSEMBLER_LINE_TOKEN_COUNT_MAX, Lex(line).size());
    line.push_back(',');
    ExpectLexFault(Assembler::AssembleFault::TooLarge, line);
    // What follows a comment is no token.
    line.insert(line.size() - 1, ";");
    Assert::AreEqual(Assembler::ASSEMBLER_LINE_TOKEN_COUNT_MAX, Lex(line).size());
  }

  TEST_METHOD(ANumberThatIsNotOne)
  {
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "12abc");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "0x");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "0xZZ");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "1.5x");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "1.5.2");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "1.0e");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "1.0e+");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "18446744073709551616");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "-9223372036854775809");
    ExpectLexFault(Assembler::AssembleFault::BadNumber, "1.0e999");
  }

  TEST_METHOD(ACharacterThatBeginsNothing)
  {
    ExpectLexFault(Assembler::AssembleFault::BadCharacter, "add64 s1 # s2");
    ExpectLexFault(Assembler::AssembleFault::BadCharacter, ".");
    ExpectLexFault(Assembler::AssembleFault::BadCharacter, ".9");
    ExpectLexFault(Assembler::AssembleFault::BadCharacter, "-");
    ExpectLexFault(Assembler::AssembleFault::BadCharacter, "- 7");
    ExpectLexFault(Assembler::AssembleFault::BadCharacter, "\x01");
  }

  TEST_METHOD(ATextOrACharacterThatDoesNotEnd)
  {
    ExpectLexFault(Assembler::AssembleFault::BadString, ".bytes \"adder");
    ExpectLexFault(Assembler::AssembleFault::BadString, ".bytes \"adder\\\"");
    ExpectLexFault(Assembler::AssembleFault::BadString, "'A");
    ExpectLexFault(Assembler::AssembleFault::BadString, "''");
    ExpectLexFault(Assembler::AssembleFault::BadString, "'AB'");
    ExpectLexFault(Assembler::AssembleFault::BadString, "'\\q'");
    ExpectLexFault(Assembler::AssembleFault::BadString, "'");
  }

  TEST_METHOD(TheEscapesOfAText)
  {
    std::vector<std::uint8_t> bytes;
    Assert::IsTrue(Assembler::UnescapeText("a\\n\\0\\\\\\\"\\x41\\xfe\\'z", bytes));
    const std::vector<std::uint8_t> expected{'a', '\n', 0, '\\', '"', 0x41, 0xFE, '\'', 'z'};
    Assert::IsTrue(bytes == expected);
  }

  TEST_METHOD(AnEscapeThereIsNoneOf)
  {
    std::vector<std::uint8_t> bytes;
    Assert::IsFalse(Assembler::UnescapeText("\\q", bytes));
    Assert::IsFalse(Assembler::UnescapeText("\\x4", bytes));
    Assert::IsFalse(Assembler::UnescapeText("\\x4G", bytes));
    Assert::IsFalse(Assembler::UnescapeText("\\t", bytes));
    Assert::IsFalse(Assembler::UnescapeText("end\\", bytes));
  }

  TEST_METHOD(WhatIsWrittenLikeASlot)
  {
    Assert::IsTrue(Assembler::LooksLikeSlot("s0"));
    Assert::IsTrue(Assembler::LooksLikeSlot("s65535"));
    Assert::IsTrue(Assembler::LooksLikeSlot("s99999999999999999999"));
    Assert::IsFalse(Assembler::LooksLikeSlot("s"));
    Assert::IsFalse(Assembler::LooksLikeSlot("sx"));
    Assert::IsFalse(Assembler::LooksLikeSlot("s1x"));
    Assert::IsFalse(Assembler::LooksLikeSlot("S1"));
    Assert::IsFalse(Assembler::LooksLikeSlot("slot"));
    Assert::IsFalse(Assembler::LooksLikeSlot(""));
  }

  TEST_METHOD(TheNumberOfASlot)
  {
    std::uint32_t slot = 7;
    Assert::IsTrue(Assembler::SlotNumberOf("s0", slot));
    Assert::AreEqual(std::uint32_t{0}, slot);
    Assert::IsTrue(Assembler::SlotNumberOf("s65535", slot));
    Assert::AreEqual(std::uint32_t{65535}, slot);
    Assert::IsTrue(Assembler::SlotNumberOf("s007", slot));
    Assert::AreEqual(std::uint32_t{7}, slot);
    Assert::IsFalse(Assembler::SlotNumberOf("s65536", slot));
    Assert::IsFalse(Assembler::SlotNumberOf("s99999999999999999999", slot));
    Assert::IsFalse(Assembler::SlotNumberOf("t1", slot));
    Assert::AreEqual(std::uint32_t{7}, slot);
  }

  TEST_METHOD(AFloatingPointNumberForADataDirective)
  {
    std::uint32_t narrow = 0;
    std::uint64_t wide = 0;
    Assert::IsTrue(Assembler::ParseFloat32("1.5f", narrow));
    Assert::AreEqual(std::uint32_t{0x3FC00000}, narrow);
    Assert::IsTrue(Assembler::ParseFloat32("1.5", narrow));
    Assert::AreEqual(std::uint32_t{0x3FC00000}, narrow);
    Assert::IsTrue(Assembler::ParseFloat32("-2", narrow));
    Assert::AreEqual(std::uint32_t{0xC0000000}, narrow);
    Assert::IsTrue(Assembler::ParseFloat64("1.5f", wide));
    Assert::AreEqual(0x3FF8000000000000u, wide);
    Assert::IsTrue(Assembler::ParseFloat64("3", wide));
    Assert::AreEqual(0x4008000000000000u, wide);
    Assert::IsFalse(Assembler::ParseFloat32("0x10", narrow));
    Assert::IsFalse(Assembler::ParseFloat64("0x10", wide));
    Assert::IsFalse(Assembler::ParseFloat64("", wide));
    Assert::IsFalse(Assembler::ParseFloat64("f", wide));
  }
};

} // namespace Neuron::AssemblerTests
