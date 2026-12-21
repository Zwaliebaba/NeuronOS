// Tests/NccCoreTests/WarningTests.cpp
//
// What ncc warns of (ADR-029): a local or a parameter nothing uses, an implicit conversion that may change a value, a
// `case` the statement before it falls into, and a comparison that makes a signed value unsigned; what silences each;
// and that the app's library and the first app raise none of them.
#include "pch.h"

#include "Tests/NccCoreTests/ParseText.h"
#include "Tests/NccCoreTests/RunProgram.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

/// A warning as a test expects it: what, and on which line.
struct Expected
{
  CompileWarningKind kind = CompileWarningKind::UnusedVariable;
  std::uint32_t line = 0;
};

std::string Listed(const std::vector<CompileWarning>& _warnings)
{
  std::string text;
  for (const CompileWarning& warning : _warnings)
  {
    text += std::to_string(static_cast<std::uint32_t>(warning.kind)) + "@" + std::to_string(warning.place.line) + " ";
  }
  return text;
}

/// Fails the test unless `_text` parses without an error and warns of exactly `_expected`, in that order.
void ExpectWarnings(std::string_view _text, const std::vector<Expected>& _expected)
{
  const auto parsed = ParseText(_text);
  // A scope is looked at when it closes, so an inner one's warnings come first: the front sorts them by place, and so does this.
  std::vector<CompileWarning> found = parsed->warnings;
  std::ranges::stable_sort(found, [](const CompileWarning& _left, const CompileWarning& _right)
                           { return std::pair(_left.place.line, _left.place.column) < std::pair(_right.place.line, _right.place.column); });
  std::vector<CompileWarning> wanted;
  wanted.reserve(_expected.size());
  for (const Expected& expected : _expected)
  {
    wanted.push_back(CompileWarning{expected.kind, Place{0, expected.line, 0}});
  }
  bool isSame = !parsed->error.has_value() && found.size() == wanted.size();
  for (std::size_t index = 0; isSame && index < wanted.size(); ++index)
  {
    isSame = found[index].kind == wanted[index].kind && found[index].place.line == wanted[index].place.line;
  }
  if (!isSame)
  {
    Logger::WriteMessage(("expected: " + Listed(wanted) + "\n  actual: " + Listed(found) +
                          (parsed->error.has_value() ? "and an error" : "") + "\n" + std::string(_text))
                           .c_str());
    Assert::Fail(L"the warnings differ");
  }
}

std::string ReadApp(std::string_view _path)
{
  std::ifstream stream(RepositoryRoot() / std::filesystem::path(_path), std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

} // namespace

TEST_CLASS(WarningTests)
{
public:
  TEST_METHOD(TheListKeepsWarningsInOrderAndSaysWhenItHadToDropSome)
  {
    WarningList warnings;
    for (std::size_t index = 0; index < COMPILE_WARNINGS_MAX; ++index)
    {
      warnings.Add(CompileWarning{CompileWarningKind::UnusedVariable, Place{0, static_cast<std::uint32_t>(index + 1), 1}});
    }
    Assert::IsFalse(warnings.IsTruncated());
    warnings.Add(CompileWarning{CompileWarningKind::ImplicitFallthrough, Place{0, 1, 1}});
    Assert::IsTrue(warnings.IsTruncated());
    const std::vector<CompileWarning> taken = warnings.Take();
    Assert::AreEqual(COMPILE_WARNINGS_MAX, taken.size());
    Assert::AreEqual(1u, taken.front().place.line);
    Assert::IsTrue(taken.back().kind == CompileWarningKind::UnusedVariable);
  }

  TEST_METHOD(ALocalOrAParameterNothingUsesIsWarnedOf)
  {
    ExpectWarnings(R"C(int Add(int _left, int _right, int _spare)
{
  int sum = _left + _right;
  int never;
  static int counted;
  {
    int inner;
  }
  return sum;
}
)C",
                   {{CompileWarningKind::UnusedParameter, 1},
                    {CompileWarningKind::UnusedVariable, 4},
                    {CompileWarningKind::UnusedVariable, 5},
                    {CompileWarningKind::UnusedVariable, 7}});
  }

  TEST_METHOD(MaybeUnusedACastToVoidAnAddressOrAnAssignmentCountAsAUse)
  {
    ExpectWarnings(R"C(int global;
int Prototype(int _named);
int Check([[maybe_unused]] int _flag, int _cast, int)
{
  [[maybe_unused]] int kept;
  int stored;
  int pointed;
  int* where = &pointed;
  (void)_cast;
  stored = 1;
  for (int index = 0; index < 1; ++index)
  {
  }
  return where != 0;
}
)C",
                   {});
  }

  TEST_METHOD(ABodyWithAnErrorIsNotWarnedOfUnusedNamesButTheOthersAre)
  {
    const auto parsed = ParseText(R"C(int Broken(void)
{
  int unused;
  return missing;
}
int Fine(void)
{
  int unused;
  return 0;
}
)C");
    Assert::AreEqual(std::size_t{1}, parsed->errors.size());
    Assert::AreEqual(std::size_t{1}, parsed->warnings.size());
    Assert::IsTrue(parsed->warnings[0].kind == CompileWarningKind::UnusedVariable);
    Assert::AreEqual(8u, parsed->warnings[0].place.line);
  }

  TEST_METHOD(AConversionThatMayChangeTheValueIsWarnedOf)
  {
    ExpectWarnings(R"C(void TakesChar(char _value);
float Narrow(double _value)
{
  return _value;
}
int main(void)
{
  int wide = 300;
  long long longer = wide;
  unsigned positive = 1u;
  double real = 2.5;
  char small = wide;
  int fromLonger = longer;
  int fromUnsigned = positive;
  unsigned fromSigned = wide;
  int truncated = real;
  char tooBig = 300;
  TakesChar(wide);
  return small + fromLonger + fromUnsigned + (int)fromSigned + truncated + tooBig + (int)Narrow(real);
}
)C",
                   {{CompileWarningKind::ConversionLosesValue, 4},
                    {CompileWarningKind::ConversionLosesValue, 12},
                    {CompileWarningKind::ConversionLosesValue, 13},
                    {CompileWarningKind::ConversionLosesValue, 14},
                    {CompileWarningKind::ConversionLosesValue, 15},
                    {CompileWarningKind::ConversionLosesValue, 16},
                    {CompileWarningKind::ConversionLosesValue, 17},
                    {CompileWarningKind::ConversionLosesValue, 18}});
  }

  TEST_METHOD(AConversionThatKeepsEveryValueIsNotWarnedOf)
  {
    ExpectWarnings(R"C(int main(void)
{
  int wide = 300;
  char letter = 'a';
  unsigned char byte = wide & 0xFF;
  char fits = 100;
  char picked = wide > 0 ? 'x' : 'y';
  char either = wide > 0 ? letter : 'z';
  unsigned char truth = wide == 3;
  signed char negated = !wide;
  char cast = (char)wide;
  long long longer = wide;
  double real = wide;
  float literal = 1.5;
  float exact = 2;
  unsigned zero = 0;
  _Bool flag = wide;
  return byte + fits + picked + either + truth + negated + cast + (int)longer + (int)real + (int)literal + (int)exact +
         (int)zero + flag;
}
)C",
                   {});
  }

  TEST_METHOD(AMaskWiderThanTheTargetOrANegativeOneDoesNotSilenceIt)
  {
    ExpectWarnings(R"C(int main(void)
{
  int wide = 300;
  signed char signedByte = wide & 0xFF;
  unsigned char byte = wide & 0x1FF;
  unsigned char fromNegative = wide & -1;
  return signedByte + byte + fromNegative;
}
)C",
                   {{CompileWarningKind::ConversionLosesValue, 4},
                    {CompileWarningKind::ConversionLosesValue, 5},
                    {CompileWarningKind::ConversionLosesValue, 6}});
  }

  TEST_METHOD(ACaseTheStatementBeforeItFallsIntoIsWarnedOf)
  {
    ExpectWarnings(R"C(int Pick(int _which)
{
  int result = 0;
  switch (_which)
  {
  case 1:
    result = 1;
  case 2:
    result += 2;
    break;
  case 3:
    if (_which > 0)
    {
      result = 3;
    }
  default:
    result += 4;
  }
  return result;
}
)C",
                   {{CompileWarningKind::ImplicitFallthrough, 8}, {CompileWarningKind::ImplicitFallthrough, 16}});
  }

  TEST_METHOD(FallthroughJumpsAndCallsThatDoNotReturnSilenceIt)
  {
    ExpectWarnings(R"C([[noreturn]] void Stop(int _status);
_Noreturn void Halt(void);
int Pick(int _which)
{
  int result = 0;
  for (int round = 0; round < 2; ++round)
  {
    switch (_which)
    {
    case 1:
      result = 1;
      [[fallthrough]];
    case 2:
    case 3:
      result += 2;
      break;
    case 4:
      return 4;
    case 5:
      continue;
    case 6:
      Stop(6);
    case 7:
      Halt();
    case 8:
      if (_which > 0)
      {
        return 8;
      }
      else
      {
        break;
      }
    case 9:
      goto done;
    default:
      result = 0;
    }
  }
done:
  return result;
}
)C",
                   {});
  }

  TEST_METHOD(ASignedValueMadeUnsignedByAComparisonIsWarnedOf)
  {
    ExpectWarnings(R"C(int main(void)
{
  int signedValue = -1;
  unsigned unsignedValue = 1u;
  long long longer = 2;
  unsigned char byte = 3;
  int result = 0;
  result += signedValue < unsignedValue;
  result += unsignedValue == signedValue;
  result += 0 < unsignedValue;
  result += unsignedValue < longer;
  result += signedValue < byte;
  result += (unsigned)signedValue < unsignedValue;
  result += -1 < unsignedValue;
  return result;
}
)C",
                   {{CompileWarningKind::SignedUnsignedCompared, 8},
                    {CompileWarningKind::SignedUnsignedCompared, 9},
                    {CompileWarningKind::SignedUnsignedCompared, 14}});
  }

  TEST_METHOD(AWarningLeavesTheProgramAsItWouldBe)
  {
    const auto run = RunProgram(R"C(#include <stdio.h>
int main(void)
{
  int wide = 300;
  int spare;
  unsigned char byte = wide;
  printf("%d\n", byte);
  return 0;
}
)C");
    Assert::AreEqual(std::string("44\n"), run.output);
  }

  TEST_METHOD(TheLibraryAndTheFirstAppRaiseNoWarning)
  {
    const std::string hello = ReadApp("Apps/Hello/Hello.c");
    const auto compiled = CompileWithLibrary({{"Apps/Hello/Hello.c", hello}});
    Assert::IsTrue(compiled.has_value());
    if (!compiled->warnings.empty())
    {
      std::string text;
      for (const CompileWarning& warning : compiled->warnings)
      {
        text += std::to_string(warning.place.file) + ":" + std::to_string(warning.place.line) + ":" + std::to_string(warning.place.column) +
                " " + std::string(Describe(warning.kind)) + "\n";
      }
      Logger::WriteMessage(text.c_str());
    }
    Assert::AreEqual(std::size_t{0}, compiled->warnings.size());
    Assert::IsFalse(compiled->warningsTruncated);
  }
};

} // namespace Neuron::NccCoreTests
