// Tests/NccCoreTests/ErrorRecoveryTests.cpp
//
// ncc reads on past an error (ADR-028): the list that holds the errors, where the parser goes on from after one, the
// names a failed declaration leaves poisoned so that one mistake is one error, and the limit at which it stops.
#include "pch.h"

#include "Tests/NccCoreTests/ParseText.h"
#include "Tests/NccCoreTests/RunProgram.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// An error as a test expects it: what, and on which line.
struct Expected
{
  CompileFault fault = CompileFault::None;
  std::uint32_t line = 0;
};

std::string Listed(const std::vector<CompileError>& _errors)
{
  std::string text;
  for (const CompileError& error : _errors)
  {
    text += std::to_string(static_cast<std::uint32_t>(error.fault)) + "@" + std::to_string(error.place.line) + " ";
  }
  return text;
}

/// Fails the test unless parsing `_text` reports exactly `_expected`, in that order.
void ExpectErrors(std::string_view _text, const std::vector<Expected>& _expected, bool _isStopped = false)
{
  const auto parsed = ParseText(_text);
  std::vector<CompileError> wanted;
  wanted.reserve(_expected.size());
  for (const Expected& expected : _expected)
  {
    wanted.push_back(CompileError{expected.fault, Place{0, expected.line, 0}});
  }
  bool isSame = parsed->errors.size() == wanted.size() && parsed->isStopped == _isStopped;
  for (std::size_t index = 0; isSame && index < wanted.size(); ++index)
  {
    isSame = parsed->errors[index].fault == wanted[index].fault && parsed->errors[index].place.line == wanted[index].place.line;
  }
  if (!isSame)
  {
    Logger::WriteMessage(("expected: " + Listed(wanted) + (_isStopped ? "stopped" : "") + "\n  actual: " + Listed(parsed->errors) +
                          (parsed->isStopped ? "stopped" : "") + "\n" + std::string(_text))
                           .c_str());
    Assert::Fail(L"the errors differ");
  }
}

/// A function whose body is `_count` statements, each of which uses a name never declared.
std::string Undeclared(std::uint32_t _count)
{
  std::string text = "int main(void)\n{\n";
  for (std::uint32_t index = 0; index < _count; ++index)
  {
    text += "  missing" + std::to_string(index) + " = 1;\n";
  }
  text += "  return 0;\n}\n";
  return text;
}

} // namespace

TEST_CLASS(ErrorRecoveryTests)
{
public:
  TEST_METHOD(TheListKeepsErrorsInOrderAndStopsAtOneMoreThanItHolds)
  {
    ErrorList errors;
    for (std::uint32_t index = 1; index <= COMPILE_ERRORS_MAX; ++index)
    {
      Assert::IsTrue(errors.Add(CompileError{CompileFault::UndeclaredName, Place{0, index, 1}}));
    }
    Assert::IsFalse(errors.IsStopped());
    Assert::AreEqual(COMPILE_ERRORS_MAX, errors.Count());
    Assert::IsFalse(errors.Add(CompileError{CompileFault::UndeclaredName, Place{0, 99, 1}}));
    Assert::IsTrue(errors.IsStopped());
    Assert::IsFalse(errors.Add(CompileError{CompileFault::BadCall, Place{0, 100, 1}}));
    const std::vector<CompileError> taken = errors.Take();
    Assert::AreEqual(COMPILE_ERRORS_MAX, taken.size());
    Assert::AreEqual(1u, taken.front().place.line);
    Assert::AreEqual(20u, taken.back().place.line);
  }

  TEST_METHOD(TheListDropsWhatFollowsAnErrorAndTheSameErrorTwiceInARow)
  {
    ErrorList errors;
    Assert::IsTrue(errors.Add(CompileError{CompileFault::FollowsAnError, Place{0, 1, 1}}));
    Assert::IsTrue(errors.IsEmpty());
    Assert::IsTrue(errors.Add(CompileError{CompileFault::ExpectedToken, Place{0, 2, 3}}));
    Assert::IsTrue(errors.Add(CompileError{CompileFault::ExpectedToken, Place{0, 2, 3}}));
    Assert::AreEqual(std::size_t{1}, errors.Count());
    Assert::IsTrue(errors.Add(CompileError{CompileFault::ExpectedToken, Place{0, 2, 4}}));
    Assert::IsTrue(errors.Add(CompileError{CompileFault::ExpectedToken, Place{0, 2, 3}}));
    Assert::AreEqual(std::size_t{3}, errors.Count());
  }

  TEST_METHOD(EachStatementOfABodyReportsItsOwnError)
  {
    ExpectErrors(R"C(int main(void)
{
  int a = b;
  a = ;
  a = 1;
  return c;
}
)C",
                 {{CompileFault::UndeclaredName, 3}, {CompileFault::UnexpectedToken, 4}, {CompileFault::UndeclaredName, 6}});
  }

  TEST_METHOD(AStatementWithAnErrorInItsConditionSkipsItsBodyAndItsElse)
  {
    ExpectErrors(R"C(int main(void)
{
  int a = 0;
  if (a a) { a = 1; } else { a = 2; }
  while (a a) { a = 3; }
  for (a = 0; a a; ++a) { a = 4; }
  do { a = 5; } while (a a);
  return x;
}
)C",
                 {{CompileFault::ExpectedToken, 4},
                  {CompileFault::ExpectedToken, 5},
                  {CompileFault::ExpectedToken, 6},
                  {CompileFault::ExpectedToken, 7},
                  {CompileFault::UndeclaredName, 8}});
  }

  TEST_METHOD(AnErrorInANestedBlockEndsOnlyItsStatement)
  {
    ExpectErrors(R"C(int main(void)
{
  int a = 0;
  if (a)
  {
    a = ;
    a = 2;
  }
  a = 3 3;
  return a;
}
)C",
                 {{CompileFault::UnexpectedToken, 6}, {CompileFault::ExpectedToken, 9}});
  }

  TEST_METHOD(EachFunctionReportsItsOwnErrors)
  {
    ExpectErrors(R"C(int First(void)
{
  return x;
}

int Second(void)
{
  return y;
}
)C",
                 {{CompileFault::UndeclaredName, 3}, {CompileFault::UndeclaredName, 8}});
  }

  TEST_METHOD(ADeclarationOfAnUnknownTypePoisonsItsNames)
  {
    ExpectErrors(R"C(int main(void)
{
  Unknown value = 1, *pointer;
  value = 2;
  *pointer = value;
  return missing;
}
)C",
                 {{CompileFault::UndeclaredName, 3}, {CompileFault::UndeclaredName, 6}});
  }

  TEST_METHOD(ADeclarationThatFailsPoisonsTheNamesItDidNotDeclare)
  {
    ExpectErrors(R"C(int main(void)
{
  int table[3 4];
  table[0] = 1;
  return missing;
}
)C",
                 {{CompileFault::ExpectedToken, 3}, {CompileFault::UndeclaredName, 5}});
  }

  TEST_METHOD(AFailedTypedefPoisonsTheDeclarationsThatUseIt)
  {
    ExpectErrors(R"C(typedef int Row[3 4];
int main(void)
{
  Row row;
  row[0] = 1;
  return missing;
}
)C",
                 {{CompileFault::ExpectedToken, 1}, {CompileFault::UndeclaredName, 6}});
  }

  TEST_METHOD(AMissingSemicolonAfterADeclarationIsItsOwnError)
  {
    // The member's error, and then the typedef's: `int` stands where its `;` should. The typedef was made, and the
    // function the missing `;` swallowed is skipped whole.
    ExpectErrors(R"C(typedef struct Pair { int first second; } Pair
int main(void)
{
  return x;
}
int Use(void)
{
  Pair pair;
  pair.first = 1;
  return missing;
}
)C",
                 {{CompileFault::ExpectedToken, 1}, {CompileFault::ExpectedToken, 2}, {CompileFault::UndeclaredName, 10}});
  }

  TEST_METHOD(AFunctionWhoseHeadFailsIsSkippedWithItsBodyAndPoisoned)
  {
    ExpectErrors(R"C(int Broken(int a b)
{
  return a;
}
int main(void)
{
  Broken(1);
  return missing;
}
)C",
                 {{CompileFault::ExpectedToken, 1}, {CompileFault::UndeclaredName, 8}});
  }

  TEST_METHOD(AMemberWithAnErrorLeavesTheRestOfItsStruct)
  {
    ExpectErrors(R"C(struct Pair
{
  int first second;
  int third;
};
int main(void)
{
  struct Pair pair;
  pair.third = 1;
  return pair.fourth;
}
)C",
                 {{CompileFault::ExpectedToken, 3}, {CompileFault::BadMember, 10}});
  }

  TEST_METHOD(AStructWhoseEveryMemberFailedReportsOnlyTheirErrors)
  {
    ExpectErrors("struct Empty { int a a; };\nint main(void) { return missing; }\n",
                 {{CompileFault::ExpectedToken, 1}, {CompileFault::UndeclaredName, 2}});
  }

  TEST_METHOD(AStrayBraceAtFileScopeIsOneError)
  {
    ExpectErrors(R"C(}
int main(void)
{
  return missing;
}
)C",
                 {{CompileFault::BadDeclarationSpecifiers, 1}, {CompileFault::UndeclaredName, 4}});
  }

  TEST_METHOD(ATokenThatBeginsNothingIsSkippedAlone)
  {
    // The `else` is the error, and the declaration after it is read: `bits` is declared.
    ExpectErrors(R"C(int main(void)
{ else
  int bits = 1;
  return bits + missing;
}
)C",
                 {{CompileFault::UnexpectedToken, 2}, {CompileFault::UndeclaredName, 4}});
  }

  TEST_METHOD(StatementsThatABraceLeftAtFileScopeAreOneError)
  {
    ExpectErrors(R"C(int main(void)
{
  int a = 1;
  }
  a = 2;
  a = 3;
  return a;
}
int Next(void)
{
  return missing;
}
)C",
                 {{CompileFault::BadDeclarationSpecifiers, 5}, {CompileFault::UndeclaredName, 11}});
  }

  TEST_METHOD(ABraceInsideParenthesesIsOneError)
  {
    ExpectErrors(R"C(int Twice(int _value)
{
  return 2 * _value;
}
int main(void)
{
  int a = Twice( { 1);
  a = Twice(2 } );
  return a + missing;
}
)C",
                 {{CompileFault::UnexpectedToken, 7}, {CompileFault::ExpectedToken, 8}, {CompileFault::UndeclaredName, 9}});
  }

  TEST_METHOD(AMissingParenthesisEndsAtItsSemicolon)
  {
    ExpectErrors(R"C(int Twice(int _value)
{
  return 2 * _value;
}
int main(void)
{
  int a = Twice(1;
  for (a = 0; a < 3 3; ++a)
  {
    a = 1;
  }
  return a + missing;
}
)C",
                 {{CompileFault::ExpectedToken, 7}, {CompileFault::ExpectedToken, 8}, {CompileFault::UndeclaredName, 12}});
  }

  TEST_METHOD(ABlockThatDoesNotEndIsOneError)
  {
    // The place of the end of the unit: the line after the last.
    ExpectErrors("int main(void)\n{\n  if (1)\n  {\n    return 0;\n", {{CompileFault::ExpectedToken, 6}});
  }

  TEST_METHOD(ALabelInAStatementThatFailedIsNotAskedFor)
  {
    ExpectErrors(R"C(int main(void)
{
  goto done;
  if (1 1) { done: return 1; }
  return 0;
}
)C",
                 {{CompileFault::ExpectedToken, 4}});
  }

  TEST_METHOD(AUnitWithAnErrorIsNotCheckedAtItsEnd)
  {
    // On its own, the tentative definition of an incomplete type is an error at the end of the unit.
    ExpectErrors("struct Later value;\n", {{CompileFault::IncompleteType, 1}});
    ExpectErrors("struct Later value;\nint main(void) { return missing; }\n", {{CompileFault::UndeclaredName, 2}});
  }

  TEST_METHOD(ParsingStopsAtOneErrorMoreThanTheLimit)
  {
    std::vector<Expected> twenty;
    twenty.reserve(COMPILE_ERRORS_MAX);
    for (std::uint32_t index = 0; index < COMPILE_ERRORS_MAX; ++index)
    {
      twenty.push_back(Expected{CompileFault::UndeclaredName, 3 + index});
    }
    ExpectErrors(Undeclared(COMPILE_ERRORS_MAX), twenty, false);
    ExpectErrors(Undeclared(COMPILE_ERRORS_MAX + 1), twenty, true);
    ExpectErrors(Undeclared(COMPILE_ERRORS_MAX + 30), twenty, true);
  }

  TEST_METHOD(ACompileReportsTheErrorsOfEveryUnit)
  {
    constexpr std::string_view FIRST = "#if\n#endif\nint First(void) { return 1; }\n";
    constexpr std::string_view SECOND = "int Second(void)\n{\n  return x;\n}\nint main(void) { return y; }\n";
    const auto compiled = CompileWithLibrary({{"First.c", FIRST}, {"Second.c", SECOND}});
    Assert::IsFalse(compiled.has_value());
    const std::vector<CompileError>& errors = compiled.error().errors;
    Assert::AreEqual(std::size_t{3}, errors.size());
    Assert::IsTrue(errors[0].fault == CompileFault::BadCondition);
    Assert::AreEqual(1u, errors[0].place.line);
    Assert::IsTrue(errors[1].fault == CompileFault::UndeclaredName);
    Assert::AreEqual(3u, errors[1].place.line);
    Assert::IsTrue(errors[2].fault == CompileFault::UndeclaredName);
    Assert::AreEqual(5u, errors[2].place.line);
    Assert::IsFalse(compiled.error().isStopped);
  }

  TEST_METHOD(WhatComesAfterReadingRunsOnlyWhenReadingFoundNoError)
  {
    // Missing is declared and never defined: that is the joining's error, which comes only when reading found none.
    constexpr std::string_view TEXT = "int Missing(void);\nint main(void)\n{\n  return Missing() + x;\n}\n";
    const auto compiled = CompileWithLibrary({{"Program.c", TEXT}});
    Assert::IsFalse(compiled.has_value());
    Assert::AreEqual(std::size_t{1}, compiled.error().errors.size());
    Assert::IsTrue(compiled.error().First().fault == CompileFault::UndeclaredName);
    constexpr std::string_view LINKED = "int Missing(void);\nint main(void)\n{\n  return Missing();\n}\n";
    const auto linked = CompileWithLibrary({{"Program.c", LINKED}});
    Assert::IsFalse(linked.has_value());
    Assert::IsTrue(linked.error().First().fault == CompileFault::UndefinedName);
  }
};

} // namespace Neuron::NccCoreTests
