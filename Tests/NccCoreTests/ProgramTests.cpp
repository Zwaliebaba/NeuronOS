// Tests/NccCoreTests/ProgramTests.cpp
//
// Programs compiled with the app's library, verified and run on the interpreter, and what they printed compared with
// what the test says they print (Design/Compiler.md, "Tests"). The programs stay inside what C defines, so that the
// same ones can be handed to a reference compiler when there is one. Generated code is tested by running it.
#include "pch.h"

#include "Tests/NccCoreTests/RunProgram.h"

#include "Crypto/HashKind.h"
#include "Tools/NccCore/Program.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::NccCoreTests
{

namespace
{

// Prints a number and a new line, with the library stage 1 has.
constexpr std::string_view PRELUDE = R"C(#include <stdint.h>
#include <stdio.h>
#include <string.h>

static void PrintNumber(long _value)
{
  char digits[24];
  int count = 0;
  unsigned long left = _value < 0 ? 0ul - (unsigned long)_value : (unsigned long)_value;
  if (_value < 0)
  {
    putchar('-');
  }
  do
  {
    digits[count] = (char)('0' + (left % 10ul));
    ++count;
    left /= 10ul;
  } while (left != 0);
  while (count > 0)
  {
    --count;
    putchar(digits[count]);
  }
  putchar('\n');
}
)C";

ProgramRun RunWithPrelude(std::string_view _body)
{
  const std::string text = std::string(PRELUDE) + std::string(_body);
  return RunProgram(text);
}

void AssertReturned(const ProgramRun& _run, std::string_view _output, std::int64_t _status = 0)
{
  if (_run.end == ProgramEnd::NotCompiled)
  {
    Logger::WriteMessage(std::string(NccCore::Describe(_run.error.fault)).c_str());
    Logger::WriteMessage(("line " + std::to_string(_run.error.place.line) + " column " + std::to_string(_run.error.place.column) +
                          " file " + std::to_string(_run.error.place.file))
                           .c_str());
  }
  if (_run.end == ProgramEnd::NotVerified)
  {
    Logger::WriteMessage(("verify fault " + std::to_string(static_cast<std::uint32_t>(_run.verifyError.fault)) + " function " +
                          std::to_string(_run.verifyError.functionNumber) + " at " + std::to_string(_run.verifyError.instructionIndex))
                           .c_str());
  }
  if (_run.end == ProgramEnd::Faulted)
  {
    Logger::WriteMessage(("fault " + std::to_string(static_cast<std::uint32_t>(_run.fault.kind)) + " function " +
                          std::to_string(_run.fault.functionNumber) + " at " + std::to_string(_run.fault.instructionIndex))
                           .c_str());
  }
  Assert::IsTrue(_run.end == ProgramEnd::Returned);
  Assert::AreEqual(std::string(_output), _run.output);
  Assert::AreEqual(_status, _run.status);
}

} // namespace

TEST_CLASS(ProgramTests)
{
public:
  TEST_METHOD(HelloWorld)
  {
    AssertReturned(RunProgram(R"C(#include <stdio.h>
int main(void)
{
  puts("hello, world");
  return 0;
}
)C"),
                   "hello, world\n");
  }

  TEST_METHOD(MainsValueIsTheStatus)
  {
    AssertReturned(RunProgram("int main(void) { return 42; }\n"), "", 42);
  }

  TEST_METHOD(RunningOffTheEndOfMainReturnsZero)
  {
    AssertReturned(RunProgram("int main(void) { }\n"), "", 0);
  }

  TEST_METHOD(IntegerArithmetic)
  {
    AssertReturned(RunWithPrelude(R"C(
int main(void)
{
  int a = 17;
  int b = 5;
  PrintNumber(a + b);
  PrintNumber(a - b);
  PrintNumber(a * b);
  PrintNumber(a / b);
  PrintNumber(a % b);
  PrintNumber(-a / b);
  PrintNumber(-a % b);
  PrintNumber(a << 3);
  PrintNumber(-a >> 1);
  PrintNumber(a & b);
  PrintNumber(a | b);
  PrintNumber(a ^ b);
  PrintNumber(~a);
  PrintNumber(a < b);
  PrintNumber(a >= b);
  PrintNumber(a == 17 && b != 5);
  PrintNumber(a == 17 || b++);
  PrintNumber(b);
  return 0;
}
)C"),
                   "22\n12\n85\n3\n2\n-3\n-2\n136\n-9\n1\n21\n20\n-18\n0\n1\n0\n1\n5\n");
  }

  TEST_METHOD(UnsignedAndWideArithmetic)
  {
    AssertReturned(RunWithPrelude(R"C(
int main(void)
{
  unsigned int u = 0u;
  u = u - 1u;
  PrintNumber(u);
  unsigned int big = 4000000000u;
  PrintNumber(big / 3u);
  long l = 1L << 40;
  PrintNumber(l);
  long m = -5;
  PrintNumber(m * 3000000000L);
  unsigned long all = 18446744073709551615UL;
  PrintNumber((long)(all >> 60));
  int minusOne = -1;
  unsigned long wide = (unsigned long)minusOne;
  PrintNumber((long)(wide >> 32));
  PrintNumber((long)(unsigned int)minusOne);
  PrintNumber(-1 < 0u);
  PrintNumber(INT64_MAX);
  return 0;
}
)C"),
                   "4294967295\n1333333333\n1099511627776\n-15000000000\n15\n4294967295\n4294967295\n0\n9223372036854775807\n");
  }

  TEST_METHOD(NarrowTypes)
  {
    AssertReturned(RunWithPrelude(R"C(
int main(void)
{
  char c = (char)200;
  PrintNumber(c);
  unsigned char uc = (unsigned char)300;
  PrintNumber(uc);
  short s = (short)70000;
  PrintNumber(s);
  unsigned short us = (unsigned short)-1;
  PrintNumber(us);
  c = 127;
  ++c;
  PrintNumber(c);
  uc = 255;
  uc++;
  PrintNumber(uc);
  bool flag = 5;
  PrintNumber(flag);
  flag--;
  PrintNumber(flag);
  flag--;
  PrintNumber(flag);
  return 0;
}
)C"),
                   "-56\n44\n4464\n65535\n-128\n0\n1\n0\n1\n");
  }

  TEST_METHOD(LoopsAndRecursion)
  {
    AssertReturned(RunWithPrelude(R"C(
static int Fibonacci(int _n)
{
  return _n < 2 ? _n : Fibonacci(_n - 1) + Fibonacci(_n - 2);
}

static long Factorial(int _n)
{
  long result = 1;
  for (int index = 2; index <= _n; ++index)
  {
    result *= index;
  }
  return result;
}

int main(void)
{
  PrintNumber(Fibonacci(20));
  PrintNumber(Factorial(20));
  int total = 0;
  int k = 0;
  while (k < 10)
  {
    k++;
    if (k % 2 == 0)
    {
      continue;
    }
    total += k;
    if (k > 7)
    {
      break;
    }
  }
  PrintNumber(total);
  do
  {
    total -= 5;
  } while (total > 0);
  PrintNumber(total);
  return 0;
}
)C"),
                   "6765\n2432902008176640000\n25\n0\n");
  }

  TEST_METHOD(PointersAndArrays)
  {
    AssertReturned(RunWithPrelude(R"C(
static int Sum(const int* _values, int _count)
{
  int total = 0;
  for (int index = 0; index < _count; ++index)
  {
    total += _values[index];
  }
  return total;
}

int main(void)
{
  int values[5] = {3, 1, 4, 1, 5};
  PrintNumber(Sum(values, 5));
  int* p = values + 2;
  PrintNumber(*p);
  p++;
  PrintNumber(*p);
  PrintNumber(p - values);
  *p = 9;
  PrintNumber(values[3]);
  int grid[3][4];
  for (int i = 0; i < 3; ++i)
  {
    for (int j = 0; j < 4; ++j)
    {
      grid[i][j] = i * 10 + j;
    }
  }
  PrintNumber(grid[2][3]);
  PrintNumber((long)sizeof grid);
  PrintNumber((long)sizeof grid[0]);
  int x = 7;
  int* px = &x;
  *px += 3;
  PrintNumber(x);
  int** ppx = &px;
  **ppx = 11;
  PrintNumber(x);
  int arr[3] = {1, 2, 3};
  int* q = arr;
  q += 2;
  *q *= 5;
  arr[0] <<= 4;
  arr[1] -= 7;
  long acc = 0;
  acc += arr[1];
  PrintNumber(arr[2]);
  PrintNumber(arr[0]);
  PrintNumber(acc);
  return 0;
}
)C"),
                   "14\n4\n1\n3\n9\n23\n48\n16\n10\n11\n15\n16\n-5\n");
  }

  TEST_METHOD(StringsAndBlockRoutines)
  {
    AssertReturned(RunWithPrelude(R"C(
static const char GREETING[] = "abc";

int main(void)
{
  const char* text = "hello";
  PrintNumber((long)strlen(text));
  PrintNumber((long)sizeof GREETING);
  PrintNumber(GREETING[1]);
  char buffer[16] = "xyz";
  buffer[1] = 'Y';
  puts(buffer);
  char copy[8];
  memcpy(copy, "12345", 6);
  puts(copy);
  memset(copy, 'a', 3);
  puts(copy);
  PrintNumber(memcmp("abc", "abd", 3) < 0);
  PrintNumber(memcmp("abc", "abc", 3));
  return 0;
}
)C"),
                   "5\n4\n98\nxYz\n12345\naaa45\n1\n0\n");
  }

  TEST_METHOD(Structs)
  {
    AssertReturned(RunWithPrelude(R"C(
typedef struct Point
{
  int x;
  int y;
} Point;

typedef struct Box
{
  Point min;
  Point max;
  char tag;
  long area;
} Box;

static Point Add(Point _a, Point _b)
{
  Point result = {_a.x + _b.x, _a.y + _b.y};
  return result;
}

static void Grow(Box* _box, int _by)
{
  _box->max.x += _by;
  _box->max.y += _by;
}

int main(void)
{
  Point a = {1, 2};
  Point b = {10, 20};
  Point c = Add(a, b);
  PrintNumber(c.x);
  PrintNumber(c.y);
  Box box = {{0, 0}, {3, 4}, 'q', 0};
  Grow(&box, 2);
  box.area = (long)(box.max.x - box.min.x) * (box.max.y - box.min.y);
  PrintNumber(box.area);
  PrintNumber((long)sizeof(Box));
  Box other = box;
  other.tag = 'r';
  PrintNumber(box.tag);
  PrintNumber(other.tag);
  PrintNumber(Add(a, Add(a, b)).y);
  a = b;
  PrintNumber(a.x);
  return 0;
}
)C"),
                   "11\n22\n30\n32\n113\n114\n24\n10\n");
  }

  TEST_METHOD(FunctionPointersSwitchGotoAndEnums)
  {
    AssertReturned(RunWithPrelude(R"C(
typedef int (*Operation)(int, int);

static int Plus(int _a, int _b)
{
  return _a + _b;
}

static int Times(int _a, int _b)
{
  return _a * _b;
}

static Operation g_operations[2] = {Plus, Times};

enum Color
{
  ColorRed,
  ColorGreen = 5,
  ColorBlue
};

static const char* NameOf(enum Color _color)
{
  switch (_color)
  {
  case ColorRed:
    return "red";
  case ColorGreen:
    return "green";
  default:
    return "other";
  }
}

int main(void)
{
  PrintNumber(g_operations[0](3, 4));
  PrintNumber(g_operations[1](3, 4));
  Operation operation = Times;
  PrintNumber(operation(6, 7));
  PrintNumber((*operation)(2, 3));
  puts(NameOf(ColorGreen));
  puts(NameOf(ColorBlue));
  PrintNumber(ColorBlue);
  int n = 0;
again:
  n++;
  if (n < 5)
  {
    goto again;
  }
  PrintNumber(n);
  int fall = 0;
  switch (2)
  {
  case 1:
    fall += 1;
  case 2:
    fall += 2;
  case 3:
    fall += 3;
    break;
  case 4:
    fall += 4;
  }
  PrintNumber(fall);
  return 0;
}
)C"),
                   "7\n12\n42\n6\ngreen\nother\n6\n5\n5\n");
  }

  TEST_METHOD(StaticDataAndInitializers)
  {
    AssertReturned(RunWithPrelude(R"C(
static int g_counter = 3;
static int g_zero;
static int* g_pointer = &g_counter;
static const char* const g_words[] = {"one", "two", "three"};
static struct
{
  int a;
  int b[3];
} g_table = {1, {2, 3}};

static int Next(void)
{
  static int calls = 0;
  return ++calls;
}

int main(void)
{
  *g_pointer += 4;
  PrintNumber(g_counter);
  PrintNumber(g_zero);
  puts(g_words[2]);
  PrintNumber(g_table.b[1]);
  PrintNumber(g_table.b[2]);
  Next();
  Next();
  PrintNumber(Next());
  return 0;
}
)C"),
                   "7\n0\nthree\n3\n0\n3\n");
  }

  TEST_METHOD(ConstantsAndSizes)
  {
    AssertReturned(RunWithPrelude(R"C(
constexpr int SIZE = 4;
static_assert(sizeof(long) == 8);
static_assert(SIZE * 2 == 8, "constexpr");

int main(void)
{
  int values[SIZE * 2];
  values[0] = 0;
  PrintNumber((long)(sizeof values / sizeof values[0]));
  PrintNumber((long)sizeof(int*));
  PrintNumber((long)alignof(long));
  int i = 0;
  int j = (i++, i++, i);
  PrintNumber(j);
  PrintNumber(i > 1 ? 100 : 200);
  return values[0];
}
)C"),
                   "8\n8\n8\n2\n100\n");
  }

  TEST_METHOD(Arguments)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
int main(int _count, char** _arguments)
{
  putchar('0' + _count);
  putchar('\n');
  for (int index = 0; index < _count; ++index)
  {
    puts(_arguments[index]);
  }
  return _arguments[_count] == nullptr ? 0 : 1;
}
)C",
                                      {"program", "alpha", "beta"});
    AssertReturned(run, "3\nprogram\nalpha\nbeta\n");
  }

  TEST_METHOD(ExitEndsTheProgramAndFlushes)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
#include <stdlib.h>
int main(void)
{
  puts("before");
  exit(3);
  puts("after");
  return 0;
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Ended);
    Assert::AreEqual(std::int64_t{3}, run.status);
    Assert::AreEqual(std::string("before\n"), run.output);
  }

  TEST_METHOD(ExitReportsAStatusThatIsNotAConstantModulo256)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdlib.h>
int main(void)
{
  int code = 300;
  exit(code);
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Ended);
    Assert::AreEqual(std::int64_t{44}, run.status);
  }

  TEST_METHOD(EndReportsAConstantStatusModulo256)
  {
    // exit's status reaches `end` as a parameter; only a direct call of the built-in writes a constant.
    const ProgramRun run = RunProgram(R"C(#include "NcLibc.h"
int main(void)
{
  __nc_end(300);
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Ended);
    Assert::AreEqual(std::int64_t{44}, run.status);
  }

  TEST_METHOD(AbortStopsTheInstance)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
#include <stdlib.h>
int main(void)
{
  puts("x");
  abort();
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::IsTrue(run.fault.kind == PCode::FaultKind::Stopped);
    Assert::AreEqual(6u, run.fault.stopNumber);
    Assert::AreEqual(std::string("x\n"), run.output);
  }

  TEST_METHOD(AFailedAssertionSaysWhereOnStandardError)
  {
    const ProgramRun run = RunProgram(R"C(#include <assert.h>
int main(void)
{
  assert(1 + 1 == 3);
  return 0;
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::AreEqual(std::string("Assertion failed: 1 + 1 == 3, file Program.c, line 4\n"), run.errorOutput);
  }

  TEST_METHOD(FollowingANullPointerFaults)
  {
    const ProgramRun run = RunProgram(R"C(int main(void)
{
  int* volatile pointer = nullptr;
  return *pointer;
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::IsTrue(run.fault.kind == PCode::FaultKind::OutsideMemory);
  }

  TEST_METHOD(WritingToAStringLiteralFaults)
  {
    const ProgramRun run = RunProgram(R"C(int main(void)
{
  char* text = (char*)"abc";
  text[0] = 'x';
  return 0;
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::IsTrue(run.fault.kind == PCode::FaultKind::ReadOnlyMemory);
  }

  TEST_METHOD(NestingNearTheCeilingCompilesAndRuns)
  {
    // The generator calls itself once for each level, as the parser does, so the deepest program the parser takes
    // is compiled and run as well: parentheses, a chain of operators, blocks and conditionals.
    constexpr std::uint32_t LEVELS = NccCore::NESTING_DEPTH_MAX - 8;
    // `((( 1 + 1 + 1 + 0 )))`, and `(level > 2 ? (level > 1 ? (level > 0 ? 0 : 1) : 1) : 1)`, for LEVELS levels.
    std::string parentheses(LEVELS, '(');
    std::string chain = "1";
    std::string blocks;
    std::string conditional;
    for (std::uint32_t level = 0; level < LEVELS; ++level)
    {
      parentheses += "1 + ";
      chain += " + 1";
      blocks += "{ ";
      conditional += "(level > ";
      conditional += std::to_string(LEVELS - 1 - level);
      conditional += " ? ";
    }
    parentheses += '0';
    parentheses.append(LEVELS, ')');
    conditional += '0';
    for (std::uint32_t level = 0; level < LEVELS; ++level)
    {
      conditional += " : 1)";
    }
    const std::string body = "int main(void)\n{\n  long level = 1000;\n  long sum = " + parentheses + ";\n  long run = " + chain + ";\n  " +
                             blocks + "sum += 1; " + std::string(LEVELS, '}') + "\n  long chosen = " + conditional +
                             ";\n  PrintNumber(sum);\n  PrintNumber(run);\n  PrintNumber(chosen);\n  return 0;\n}\n";
    AssertReturned(RunWithPrelude(body), std::to_string(LEVELS + 1) + "\n" + std::to_string(LEVELS + 1) + "\n0\n");
  }

  TEST_METHOD(DividingByZeroFaults)
  {
    const ProgramRun run = RunProgram(R"C(int main(int _count, char** _arguments)
{
  (void)_arguments;
  return 10 / (_count - 1);
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::IsTrue(run.fault.kind == PCode::FaultKind::DivisionByZero);
  }

  TEST_METHOD(TranslationUnitsAreJoined)
  {
    const ProgramRun run = RunProgramFiles({{"Main.c", R"C(#include <stdio.h>
int Twice(int _value);
extern int g_shared;
int main(void)
{
  g_shared = Twice(g_shared);
  putchar('0' + g_shared);
  putchar('\n');
  return 0;
}
)C"},
                                            {"Other.c", R"C(int g_shared = 3;
static int Helper(int _value)
{
  return _value * 2;
}
int Twice(int _value)
{
  return Helper(_value);
}
)C"}});
    AssertReturned(run, "6\n");
  }

  TEST_METHOD(AStaticNameBelongsToItsFile)
  {
    const ProgramRun run = RunProgramFiles({{"Main.c", R"C(static int Value(void)
{
  return 1;
}
int Other(void);
int main(void)
{
  return Value() * 10 + Other();
}
)C"},
                                            {"Other.c", R"C(static int Value(void)
{
  return 2;
}
int Other(void)
{
  return Value();
}
)C"}});
    AssertReturned(run, "", 12);
  }

  TEST_METHOD(ANameReachedAndDefinedNowhereIsAnError)
  {
    const ProgramRun run = RunProgram(R"C(int Missing(void);
int main(void)
{
  return Missing();
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::NotCompiled);
    Assert::IsTrue(run.error.fault == NccCore::CompileFault::UndefinedName);
    Assert::AreEqual(4u, run.error.place.line);
  }

  TEST_METHOD(ANameDefinedNowhereButNeverReachedIsNot)
  {
    AssertReturned(RunProgram(R"C(int Missing(void);
static int NeverCalled(void)
{
  return Missing();
}
int main(void)
{
  return 0;
}
)C"),
                   "");
  }

  TEST_METHOD(TwoFilesThatDisagreeOnATypeAreAnError)
  {
    const ProgramRun run =
      RunProgramFiles({{"Main.c", "long g_value;\nint main(void) { return (int)g_value; }\n"}, {"Other.c", "int g_value;\n"}});
    Assert::IsTrue(run.end == ProgramEnd::NotCompiled);
    Assert::IsTrue(run.error.fault == NccCore::CompileFault::ConflictingDeclarations ||
                   run.error.fault == NccCore::CompileFault::Redefined);
  }

  TEST_METHOD(DefiningANameTwiceIsAnError)
  {
    const ProgramRun run = RunProgramFiles(
      {{"Main.c", "int Value(void) { return 1; }\nint main(void) { return Value(); }\n"}, {"Other.c", "int Value(void) { return 2; }\n"}});
    Assert::IsTrue(run.end == ProgramEnd::NotCompiled);
    Assert::IsTrue(run.error.fault == NccCore::CompileFault::Redefined);
  }

  TEST_METHOD(CompilingTwiceGivesTheSameBytes)
  {
    constexpr std::string_view PROGRAM = "#include <stdio.h>\nint main(void) { puts(\"same\"); return 0; }\n";
    const auto first = CompileWithLibrary({{"Program.c", PROGRAM}});
    const auto second = CompileWithLibrary({{"Program.c", PROGRAM}});
    Assert::IsTrue(first.has_value() && second.has_value());
    Assert::IsTrue(first->component == second->component);
  }

  TEST_METHOD(TheConsoleHasTheHashItsDescriptionGives)
  {
    // NcConsole as Design/Components.md's tables encode it, written out byte by byte and not by ncc: one interface
    // has one hash, whoever built the component (ADR-010).
    const std::vector<std::uint8_t> description = {
      1,  0,   0,   0,                                 // encoding version
      1,                                               // fused
      1,                                               // one state
      1,  0,                                           // one operation
      0,                                               // no named interfaces
      9,  'N', 'c', 'C', 'o', 'n', 's', 'o', 'l', 'e', // the name
      14, 'N', 'c', 'C', 'o', 'n', 's', 'o', 'l', 'e', 'W', 'r', 'i', 't', 'e',
      2,                                                                                    // a write
      2,                                                                                    // two parameters
      0,                                                                                    // no results
      1,  0,   0,                                                                           // allowed in state 0, which it leaves as it is
      1,  0,   0,   0,   0,   1,   0,   3,   0,   0,   0,   1,   0,   0,   0,   0, 0, 0, 0, // the stream: one u32
      3,  1,   0,   0,   0,   1,   0,   1,   0,   0,   0,   1,   0,   0,   0,   0, 0, 0, 0, // the bytes: a counted array of u8
    };
    const ProgramRun run = RunProgram("#include <stdio.h>\nint main(void) { puts(\"x\"); return 0; }\n");
    Assert::IsTrue(run.end == ProgramEnd::Returned);
    std::expected<Runtime::Component, Runtime::VerifyError> component = Runtime::Component::Verify(run.component);
    Assert::IsTrue(component.has_value());
    const Crypto::Hash256 expected = Crypto::HashOf(Crypto::HashKind::Interface, description);
    bool found = false;
    for (const Runtime::ComponentInterface& listed : component->Interfaces())
    {
      if (listed.role == PCode::InterfaceRole::Imported)
      {
        Assert::IsTrue(listed.hash == expected);
        found = true;
      }
    }
    Assert::IsTrue(found);
  }

  TEST_METHOD(AProgramImportsTheConsoleAndExportsNcProgram)
  {
    const ProgramRun run = RunProgram("#include <stdio.h>\nint main(void) { puts(\"x\"); return 0; }\n");
    std::expected<Runtime::Component, Runtime::VerifyError> component = Runtime::Component::Verify(run.component);
    Assert::IsTrue(component.has_value());
    Assert::AreEqual(std::size_t{2}, component->Interfaces().size());
    Assert::IsTrue(component->Interfaces()[0].role == PCode::InterfaceRole::Imported);
    Assert::AreEqual(1u, component->Interfaces()[0].handleNumber);
    Assert::IsTrue(component->Interfaces()[1].role == PCode::InterfaceRole::Exported);
  }

  TEST_METHOD(SourcesWithoutMainExportNothingAndReachNothing)
  {
    std::vector<NccCore::SourceFile> sources;
    constexpr std::string_view TEXT = "int Unused(void) { return 1; }\n";
    sources.push_back(NccCore::SourceFile{"Library.c", std::span(reinterpret_cast<const std::uint8_t*>(TEXT.data()), TEXT.size()), true});
    const auto compiled = NccCore::Compile(sources, NccCore::CompileOptions{});
    Assert::IsTrue(compiled.has_value());
    std::expected<Runtime::Component, Runtime::VerifyError> component = Runtime::Component::Verify(compiled->component);
    Assert::IsTrue(component.has_value());
    Assert::AreEqual(std::size_t{0}, component->Interfaces().size());
  }
};

} // namespace Neuron::NccCoreTests
