// Tests/NccCoreTests/ProgramTests.cpp
//
// Programs compiled with the app's library, verified and run on the interpreter, and what they printed compared with
// what the test says they print (Design/Compiler.md, "Tests"). A program that stays inside what C defines is a file in
// Apps/CompilerTests, which the reference compiler builds as well (ADR-015). What is here is what only ncc can be asked:
// how an instance stops, what a compile refuses, and what a component holds. Generated code is tested by running it.
#include "pch.h"

#include "Tests/NccCoreTests/CompilerTest.h"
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

/// Why a run did not end as a program that returned or exited, for the test's log; empty when it did.
std::string WhyNotFinished(const ProgramRun& _run)
{
  switch (_run.end)
  {
  case ProgramEnd::NotCompiled:
    return std::string(NccCore::Describe(_run.error.fault)) + " at line " + std::to_string(_run.error.place.line) + " column " +
           std::to_string(_run.error.place.column) + " file " + std::to_string(_run.error.place.file);
  case ProgramEnd::NotVerified:
    return "verify fault " + std::to_string(static_cast<std::uint32_t>(_run.verifyError.fault)) + " function " +
           std::to_string(_run.verifyError.functionNumber) + " at " + std::to_string(_run.verifyError.instructionIndex);
  case ProgramEnd::Faulted:
    return "fault " + std::to_string(static_cast<std::uint32_t>(_run.fault.kind)) + " function " +
           std::to_string(_run.fault.functionNumber) + " at " + std::to_string(_run.fault.instructionIndex);
  case ProgramEnd::NotStarted:
    return "not started";
  case ProgramEnd::Hung:
    return "ran past the steps a test allows";
  case ProgramEnd::Returned:
  case ProgramEnd::Ended:
    return {};
  }
  return "an end this test does not know";
}

void AssertReturned(const ProgramRun& _run, std::string_view _output, std::int64_t _status = 0)
{
  Logger::WriteMessage(WhyNotFinished(_run).c_str());
  Assert::IsTrue(_run.end == ProgramEnd::Returned);
  Assert::AreEqual(std::string(_output), _run.output);
  Assert::AreEqual(_status, _run.status);
}

} // namespace

TEST_CLASS(ProgramTests)
{
public:
  TEST_METHOD(EveryCompilerTestRunsAsItsFileSays)
  {
    // The programs in Apps/CompilerTests, which the reference compiler builds as well (ADR-015). A status is what main
    // returned or what exit reported: the reference machine can't tell the two apart.
    const std::vector<CompilerTest> tests = CompilerTests();
    Assert::IsFalse(tests.empty());
    std::string failures;
    for (const CompilerTest& test : tests)
    {
      if (!test.problem.empty())
      {
        failures += test.name + ": " + test.problem + "\n";
        continue;
      }
      const ProgramRun run = RunProgramFiles({{test.name, test.text}}, test.arguments);
      const std::string why = WhyNotFinished(run);
      if (!why.empty())
      {
        failures += test.name + ": " + why + "\n";
      }
      else if (run.output != test.output || run.status != test.status || !run.errorOutput.empty())
      {
        failures += test.name + ": printed \"" + run.output + "\" and \"" + run.errorOutput + "\" on standard error, and ended with " +
                    std::to_string(run.status) + "\n";
      }
    }
    Logger::WriteMessage(failures.c_str());
    Assert::IsTrue(failures.empty());
  }

  TEST_METHOD(HelloRunsAsItsFileSays)
  {
    // The first app, which the solution builds into a component with ncc (ADR-027): the same file, with the library,
    // held to what its leading comment says it prints.
    const CompilerTest test = ReadCompilerTest(RepositoryRoot() / "Apps" / "Hello" / "Hello.c");
    Logger::WriteMessage(test.problem.c_str());
    Assert::IsTrue(test.problem.empty());
    const ProgramRun run = RunProgramFiles({{test.name, test.text}}, test.arguments);
    AssertReturned(run, test.output, test.status);
    Assert::AreEqual(std::string(), run.errorOutput);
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
    AssertReturned(RunProgram("#include \"CompilerTests/Print.h\"\n" + body),
                   std::to_string(LEVELS + 1) + "\n" + std::to_string(LEVELS + 1) + "\n0\n");
  }

  TEST_METHOD(FreeingAPointerMallocDidNotGiveStops)
  {
    // ADR-017: a pointer that fails the allocator's check stops the instance, here and after output that was written.
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
#include <stdlib.h>
int main(void)
{
  long local = 0;
  puts("before");
  free(&local);
  return 0;
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::IsTrue(run.fault.kind == PCode::FaultKind::Stopped);
    Assert::AreEqual(7u, run.fault.stopNumber);
    Assert::AreEqual(std::string("before\n"), run.output);
  }

  TEST_METHOD(FreeingTwiceStops)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdlib.h>
int main(void)
{
  char* first = malloc(10);
  char* second = malloc(10);
  free(first);
  free(second);
  free(first);
  return 0;
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::IsTrue(run.fault.kind == PCode::FaultKind::Stopped);
    Assert::AreEqual(7u, run.fault.stopNumber);
  }

  TEST_METHOD(ReallocOfAPointerInsideABlockStops)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdlib.h>
int main(void)
{
  char* block = malloc(64);
  block = realloc(block + 16, 128);
  return block == NULL;
}
)C");
    Assert::IsTrue(run.end == ProgramEnd::Faulted);
    Assert::AreEqual(7u, run.fault.stopNumber);
  }

  TEST_METHOD(TheDefaultHeapFillsAndFreedBlocksJoin)
  {
    // 1 MiB holds 255 blocks of 4,096 bytes and their headers; freed in an order that leaves holes until the last
    // free, they join into one block that nearly the whole heap fits in.
    const ProgramRun run = RunProgram(R"C(#include "CompilerTests/Print.h"
#include <stdlib.h>
int main(void)
{
  static char* blocks[300];
  long count = 0;
  while (count < 300)
  {
    blocks[count] = malloc(4096);
    if (blocks[count] == NULL)
    {
      break;
    }
    ++count;
  }
  PrintNumber(count);
  for (long index = 0; index < count; index += 2)
  {
    free(blocks[index]);
  }
  PrintNumber(malloc(8192) == NULL);
  for (long index = 1; index < count; index += 2)
  {
    free(blocks[index]);
  }
  char* whole = malloc((1 << 20) - 16);
  PrintNumber(whole != NULL);
  PrintNumber(malloc(1) == NULL);
  free(whole);
  PrintNumber(malloc((size_t)-1) == NULL);
  PrintNumber(calloc((size_t)1 << 40, (size_t)1 << 40) == NULL);
  return 0;
}
)C");
    AssertReturned(run, "255\n1\n1\n1\n1\n1\n");
  }

  TEST_METHOD(OnlyAComponentThatReachesTheAllocatorHasAHeap)
  {
    const ProgramRun without = RunProgram("#include <stdlib.h>\nint main(void) { return 0; }\n");
    const ProgramRun with = RunProgram("#include <stdlib.h>\nint main(void) { free(malloc(1)); return 0; }\n");
    Assert::IsTrue(without.end == ProgramEnd::Returned && with.end == ProgramEnd::Returned);
    const auto withoutComponent = Runtime::Component::Verify(without.component);
    const auto withComponent = Runtime::Component::Verify(with.component);
    Assert::IsTrue(withoutComponent.has_value() && withComponent.has_value());
    Assert::IsTrue(withComponent->Header().memoryBytes >= withoutComponent->Header().memoryBytes + NccCore::HEAP_BYTES_DEFAULT);
  }

  TEST_METHOD(TheBuildMayStateTheHeap)
  {
    // 64 KiB holds 15 blocks of 4,096 bytes and their headers.
    constexpr std::string_view PROGRAM = R"C(#include <stdio.h>
#include <stdlib.h>
int main(void)
{
  int count = 0;
  while (malloc(4096) != NULL)
  {
    ++count;
  }
  return count;
}
)C";
    NccCore::CompileOptions options;
    options.heapBytes = std::uint64_t{64} * 1024;
    const ProgramRun run = RunProgramFiles({{"Program.c", PROGRAM}}, {"program"}, options);
    AssertReturned(run, "", 15);
  }

  TEST_METHOD(ADesignatedSubobjectIsInitializedAfresh)
  {
    // Defined C that the reference compiler's warnings refuse (ADR-015), so ncc answers for it alone: a later brace list
    // or string for the same subobject replaces all of it, and a later scalar only the part it names.
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
struct Holder { int x[3]; char name[4]; };
static struct Holder g_holder = { .x = {1, 2, 3}, .name = "abc", .x = {4}, .name = "x" };
static void Print(const struct Holder* _holder)
{
  for (int index = 0; index < 3; ++index)
  {
    putchar('0' + _holder->x[index]);
  }
  for (int index = 0; index < 4; ++index)
  {
    putchar(_holder->name[index] == 0 ? '.' : _holder->name[index]);
  }
  putchar('\n');
}
int main(void)
{
  struct Holder holder = { .x = {1, 2, 3}, .name = "abc", .x = {4}, .name = "x", .x[2] = 7 };
  Print(&g_holder);
  Print(&holder);
  return 0;
}
)C");
    AssertReturned(run, "400x...\n407x...\n", 0);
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

  TEST_METHOD(DividingAFloatingNumberByZeroDoesNotFault)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
#include <string.h>
static void PrintDouble(double _value)
{
  unsigned long long bits = 0;
  memcpy(&bits, &_value, sizeof bits);
  printf("%#llx\n", bits);
}
int main(int _count, char** _arguments)
{
  (void)_arguments;
  double zero = _count - 1;
  PrintDouble(1.0 / zero);
  PrintDouble(-1.0 / zero);
  PrintDouble(1.0 / -zero);
  return 0;
}
)C");
    AssertReturned(run, "0x7ff0000000000000\n0xfff0000000000000\n0xfff0000000000000\n");
  }

  TEST_METHOD(ANumberThatIsNotANumberIsCanonical)
  {
    // P-code gives one NaN for each format, positive and quiet; negation keeps a NaN's sign, as `xor` does
    // (Design/Components.md, "P-code"). What ncc folds is what the interpreter computes.
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
#include <string.h>
[[nc::builtin]] double __nc_sqrt(double);
[[nc::builtin]] float __nc_sqrtf(float);
static void PrintDouble(double _value)
{
  unsigned long long bits = 0;
  memcpy(&bits, &_value, sizeof bits);
  printf("%#llx\n", bits);
}
static void PrintFloat(float _value)
{
  unsigned int bits = 0;
  memcpy(&bits, &_value, sizeof bits);
  printf("%#x\n", bits);
}
static const double g_folded = 0.0 / 0.0;
static const double g_negated = -(0.0 / 0.0);
int main(int _count, char** _arguments)
{
  (void)_arguments;
  double zero = _count - 1;
  double nan = zero / zero;
  PrintDouble(nan);
  PrintDouble(g_folded);
  PrintDouble(-nan);
  PrintDouble(g_negated);
  PrintDouble(-nan + 0);
  PrintFloat((float)-nan);
  PrintDouble((double)(float)nan);
  PrintDouble(__nc_sqrt(-1.0 + zero));
  PrintFloat(__nc_sqrtf(-1.0f + (float)zero));
  return 0;
}
)C");
    AssertReturned(run, "0x7ff8000000000000\n0x7ff8000000000000\n0xfff8000000000000\n0xfff8000000000000\n"
                        "0x7ff8000000000000\n0x7fc00000\n0x7ff8000000000000\n0x7ff8000000000000\n0x7fc00000\n");
  }

  TEST_METHOD(AFloatingValueOutsideAnIntegerTypeSaturates)
  {
    // C leaves these undefined; P-code saturates, and a number that is not one becomes 0. ncc folds them the same way
    // (Design/Components.md, "P-code").
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
static double Same(double _value)
{
  return _value;
}
int main(void)
{
  double nan = Same(0.0) / Same(0.0);
  printf("%d %d %d\n", (int)Same(1e10), (int)Same(-1e10), (int)nan);
  printf("%d %d %d\n", (int)1e10, (int)-1e10, (int)(0.0 / 0.0));
  printf("%u %u %lld %llu\n", (unsigned)Same(-5.0), (unsigned)Same(1e10), (long long)Same(1e300), (unsigned long long)Same(-1.0));
  printf("%d %d %d\n", (signed char)Same(255.0), (unsigned char)Same(-1.0), (short)Same(1e10));
  printf("%d %d %d\n", (signed char)255.0, (unsigned char)-1.0, (short)1e10);
  return 0;
}
)C");
    AssertReturned(run, "2147483647 -2147483648 0\n2147483647 -2147483648 0\n0 4294967295 9223372036854775807 0\n-1 255 -1\n"
                        "-1 255 -1\n");
  }

  TEST_METHOD(SqrtIsAnInstruction)
  {
    const ProgramRun run = RunProgram(R"C(#include <stdio.h>
#include <string.h>
[[nc::builtin]] double __nc_sqrt(double);
[[nc::builtin]] float __nc_sqrtf(float);
int main(int _count, char** _arguments)
{
  (void)_arguments;
  double two = _count + 1;
  double root = __nc_sqrt(two);
  float rootSingle = __nc_sqrtf((float)two);
  unsigned long long bits = 0;
  unsigned int singleBits = 0;
  memcpy(&bits, &root, sizeof bits);
  memcpy(&singleBits, &rootSingle, sizeof singleBits);
  printf("%#llx %#x\n", bits, singleBits);
  return 0;
}
)C");
    AssertReturned(run, "0x3ff6a09e667f3bcd 0x3fb504f3\n");
  }

  TEST_METHOD(ABuiltInSqrtOfAnotherTypeIsRefused)
  {
    // None of the library is compiled, only offered: its files declare the built-in as NcLibc.h does, and a declaration of another type
    // would meet theirs, which is a refusal of another kind, before the built-in's check could refuse the call. So the program starts
    // itself, as Start.c does.
    constexpr std::string_view TEXT =
      "#include \"Nc/NcProgram.h\"\n[[nc::builtin]] float __nc_sqrt(float);\nint main(void)\n{\n  return (int)__nc_sqrt(4.0f);\n}\n"
      "NcResult NcProgramRun(NcProgram* _program, const uint8_t* _arguments, uint32_t _argumentBytes, int32_t* "
      "_outStatus)\n{\n  *_outStatus = main();\n  NcResult result = {NcOutcomeDone, NcDetailNone};\n  return result;\n}\n";
    const LibrarySources& library = Library();
    std::vector<NccCore::SourceFile> sources;
    sources.push_back(NccCore::SourceFile{"Program.c", std::span(reinterpret_cast<const std::uint8_t*>(TEXT.data()), TEXT.size()), true});
    for (std::size_t index = 0; index < library.names.size(); ++index)
    {
      sources.push_back(NccCore::SourceFile{library.names[index], library.contents[index], false});
    }
    NccCore::CompileOptions options;
    options.includeDirectories = INCLUDE_DIRECTORIES;
    const auto compiled = NccCore::Compile(sources, options);
    Assert::IsFalse(compiled.has_value());
    Assert::IsTrue(compiled.error().First().fault == NccCore::CompileFault::BadBuiltIn);
    Assert::AreEqual(5u, compiled.error().First().place.line);
  }

  TEST_METHOD(PrintfPrintsALongDoubleAndNumbersThatAreNot)
  {
    // What the reference can't be asked: glibc reads %Lf as an 80-bit long double, and a NaN's sign is the machine's.
    // P-code's NaN is positive, and its negation is negative (ADR-020). -NAN is a float, and converting it to the double
    // a further argument is makes it the one pattern again, positive.
    const ProgramRun run = RunProgram(R"C(#include <math.h>
#include <stdio.h>
int main(int _count, char** _arguments)
{
  (void)_arguments;
  long double wide = 0.1L;
  double zero = _count - 1;
  double nan = zero / zero;
  printf("[%Lf] [%La] [%.3Le] [%Lg]\n", wide, wide, wide, wide);
  printf("[%f] [%f] [%F] [%5e] [%-5g|] [%+a] [%05f]\n", nan, -nan, NAN, nan, nan, nan, -NAN);
  return 0;
}
)C");
    AssertReturned(run, "[0.100000] [0x1.999999999999ap-4] [1.000e-01] [0.1]\n[nan] [-nan] [NAN] [  nan] [nan  |] [+nan] [  nan]\n");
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

  TEST_METHOD(ABitPreciseIntegerNeverCrossesAnInterface)
  {
    // An operation with a `_BitInt` parameter is refused where the program imports its interface, and the same operation
    // with a plain integer is not.
    constexpr std::string_view HEAD = "#include \"Nc/Nc.h\"\nstruct NC_INTERFACE(NC_FUSED) Probe;\ntypedef struct Probe Probe;\n";
    constexpr std::string_view TAIL =
      "int main(void)\n{\n  Probe* probe = NC_IMPORT(Probe);\n  (void)ProbeSend(probe, 1);\n  return 0;\n}\n";
    for (const std::string_view parameter : {"_BitInt(8) _value", "unsigned _BitInt(64) _value", "signed _BitInt(2) _value"})
    {
      const std::string text =
        std::string(HEAD) + "NcResult ProbeSend(Probe* _probe, " + std::string(parameter) + ") NC_WRITE;\n" + std::string(TAIL);
      const auto compiled = CompileWithLibrary({{"Program.c", text}});
      Assert::IsFalse(compiled.has_value());
      Assert::IsTrue(compiled.error().First().fault == NccCore::CompileFault::TypeCannotCross);
    }
    const std::string good = std::string(HEAD) + "NcResult ProbeSend(Probe* _probe, int _value) NC_WRITE;\n" + std::string(TAIL);
    Assert::IsTrue(CompileWithLibrary({{"Program.c", good}}).has_value());
  }

  TEST_METHOD(AVariablyModifiedParameterNeverCrossesAnInterface)
  {
    constexpr std::string_view HEAD = "#include \"Nc/Nc.h\"\nstruct NC_INTERFACE(NC_FUSED) Probe;\ntypedef struct Probe Probe;\n";
    constexpr std::string_view TAIL =
      "int main(void)\n{\n  Probe* probe = NC_IMPORT(Probe);\n  (void)ProbeSend(probe, 1, 0);\n  return 0;\n}\n";
    const std::string bad =
      std::string(HEAD) + "NcResult ProbeSend(Probe* _probe, int _n, int (*_rows)[_n]) NC_WRITE;\n" + std::string(TAIL);
    const auto compiled = CompileWithLibrary({{"Program.c", bad}});
    Assert::IsFalse(compiled.has_value());
    Assert::IsTrue(compiled.error().First().fault == NccCore::CompileFault::TypeCannotCross);
    const std::string good = std::string(HEAD) + "NcResult ProbeSend(Probe* _probe, int _n, int* _rows) NC_WRITE;\n" + std::string(TAIL);
    Assert::IsTrue(CompileWithLibrary({{"Program.c", good}}).has_value());
  }

  TEST_METHOD(APointerDifferenceOfRowsCountsRowsOfTheRunTimeSize)
  {
    // Written by hand: the reference compiler warns about a difference of pointers to a variable-length type.
    AssertReturned(RunProgram(R"C(int main(void)
{
  int n = 5;
  int data[40];
  int (*first)[n] = (int (*)[n])data;
  int (*third)[n] = first + 3;
  return (int)(third - first) * 10 + (int)((char*)third - (char*)first) / 4;
}
)C"),
                   "", 45);
  }

  TEST_METHOD(AFunctionWithAVariablyModifiedParameterAgreesAcrossFiles)
  {
    AssertReturned(RunProgramFiles({{"Main.c", R"C(int Sum(int n, int rows[n][n]);
int main(void)
{
  int grid[2][2] = {{1, 2}, {3, 4}};
  return Sum(2, grid);
}
)C"},
                                    {"Other.c", R"C(int Sum(int n, int rows[n][n])
{
  int total = 0;
  for (int i = 0; i < n; ++i)
    for (int j = 0; j < n; ++j)
      total += rows[i][j];
  return total;
}
)C"}}),
                   "", 10);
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

  TEST_METHOD(StrtoldSetsErangeAsStrtodDoes)
  {
    // glibc's strtold is the machine's 80-bit one, which the reference build with a 64-bit long double cannot call.
    const ProgramRun run = RunProgram(R"C(#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
int main(void)
{
  errno = 0;
  long double big = strtold("1e999", NULL);
  printf("%d %d\n", big > 1e308L, errno == ERANGE);
  errno = 0;
  long double tiny = strtold("1e-999", NULL);
  printf("%d %d\n", tiny == 0.0L, errno == ERANGE);
  errno = 0;
  long double exact = strtold("0x1p-1074", NULL);
  printf("%d %d\n", exact > 0.0L, errno);
  return 0;
}
)C");
    AssertReturned(run, "1 1\n1 1\n1 0\n");
  }

  TEST_METHOD(AnInvalidBaseConvertsNothingAndLeavesErrnoAlone)
  {
    // glibc sets EINVAL and leaves the end pointer alone; C says nothing, and this library reads no digits.
    const ProgramRun run = RunProgram(R"C(#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
int main(void)
{
  const char* text = "123";
  char* end = NULL;
  errno = 0;
  long value = strtol(text, &end, 1);
  printf("%ld %d %d\n", value, end == text, errno);
  value = strtol(text, &end, 37);
  printf("%ld %d %d\n", value, end == text, errno);
  const wchar_t* wide = L"123";
  wchar_t* wideEnd = NULL;
  value = (long)wcstoul(wide, &wideEnd, 40);
  printf("%ld %d %d\n", value, wideEnd == wide, errno);
  return 0;
}
)C");
    AssertReturned(run, "0 1 0\n0 1 0\n0 1 0\n");
  }

  TEST_METHOD(ValuesAboveTheLastCodePointAreEncodingErrors)
  {
    // glibc takes the old 31-bit forms of UTF-8 up to six bytes, and says a prefix that cannot be completed is incomplete.
    // C says UTF-8 and "potentially valid", so here each is an error, at the byte that shows it.
    const ProgramRun run = RunProgram(R"C(#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <uchar.h>
#include <wchar.h>
int main(void)
{
  const char* sequences[] = {"\xf4\x90\x80\x80", "\xf5\x80\x80\x80", "\xf8\x88\x80\x80\x80", "\xe0\x80", "\xed\xa0", "\xf4\x90",
                             "\xf0\x8f", "\xc0", "\xc1\xbf", "\xff", "\xe0\x9f\xbf", "\xf7\xbf\xbf\xbf"};
  const size_t lengths[] = {4, 4, 5, 2, 2, 2, 2, 1, 2, 1, 3, 4};
  for (int index = 0; index < 12; ++index)
  {
    mbstate_t state;
    memset(&state, 0, sizeof state);
    wchar_t wide = 9;
    errno = 0;
    const size_t result = mbrtowc(&wide, sequences[index], lengths[index], &state);
    printf("%ld %d %d\n", (long)result, errno == EILSEQ, (int)wide);
  }
  char bytes[8];
  mbstate_t state;
  memset(&state, 0, sizeof state);
  errno = 0;
  printf("%ld %d\n", (long)wcrtomb(bytes, 0x110000, &state), errno == EILSEQ);
  errno = 0;
  printf("%ld %d\n", (long)c32rtomb(bytes, 0x7FFFFFFF, &state), errno == EILSEQ);
  errno = 0;
  printf("%ld %d\n", (long)wcrtomb(bytes, -1, &state), errno == EILSEQ);
  return 0;
}
)C");
    AssertReturned(run,
                   "-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1 9\n-1 1\n-1 1\n-1 1\n");
  }

  TEST_METHOD(Utf8CodeUnitsAreGivenAndTakenOneByOne)
  {
    // mbrtoc8 and c8rtomb are glibc's from 2.41, which the reference does not have.
    const ProgramRun run = RunProgram(R"C(#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <uchar.h>
#include <wchar.h>
int main(void)
{
  mbstate_t state;
  memset(&state, 0, sizeof state);
  char8_t unit = 0;
  size_t result = mbrtoc8(&unit, "\xf0\x9f\x98\x80z", 5, &state);
  printf("%ld %02x %d\n", (long)result, unit, mbsinit(&state) != 0);
  for (int index = 0; index < 3; ++index)
  {
    result = mbrtoc8(&unit, "z", 1, &state);
    printf("%ld %02x %d\n", (long)result, unit, mbsinit(&state) != 0);
  }
  result = mbrtoc8(&unit, "z", 1, &state);
  printf("%ld %02x %d\n", (long)result, unit, mbsinit(&state) != 0);
  // A character in two calls, and one that is a single unit.
  result = mbrtoc8(&unit, "\xc3", 1, &state);
  printf("%ld %d\n", (long)result, mbsinit(&state) != 0);
  result = mbrtoc8(&unit, "\xa9y", 2, &state);
  printf("%ld %02x %d\n", (long)result, unit, mbsinit(&state) != 0);
  result = mbrtoc8(&unit, "", 1, &state);
  printf("%ld %02x %d\n", (long)result, unit, mbsinit(&state) != 0);
  result = mbrtoc8(NULL, "\xe2\x82\xac", 3, &state);
  printf("%ld %d\n", (long)result, mbsinit(&state) != 0);
  memset(&state, 0, sizeof state);
  errno = 0;
  result = mbrtoc8(&unit, "\xc0\x80", 2, &state);
  printf("%ld %d\n", (long)result, errno == EILSEQ);
  memset(&state, 0, sizeof state);
  result = mbrtoc8(&unit, "", 1, &state);
  printf("%ld %02x\n", (long)result, unit);

  // Code units into a character: 0 until it is whole, then its bytes.
  char bytes[8];
  memset(bytes, 0x55, sizeof bytes);
  memset(&state, 0, sizeof state);
  printf("%ld %ld %ld ", (long)c8rtomb(bytes, 0xF0, &state), (long)c8rtomb(bytes, 0x9F, &state), (long)c8rtomb(bytes, 0x98, &state));
  result = c8rtomb(bytes, 0x80, &state);
  printf("%ld %d %02x %02x %02x %02x %02x\n", (long)result, mbsinit(&state) != 0, (unsigned char)bytes[0], (unsigned char)bytes[1],
         (unsigned char)bytes[2], (unsigned char)bytes[3], (unsigned char)bytes[4]);
  result = c8rtomb(bytes, 'A', &state);
  printf("%ld %c\n", (long)result, bytes[0]);
  errno = 0;
  result = c8rtomb(bytes, 0xC0, &state);
  printf("%ld %d\n", (long)result, errno == EILSEQ);
  memset(&state, 0, sizeof state);
  errno = 0;
  printf("%ld ", (long)c8rtomb(bytes, 0xE0, &state));
  result = c8rtomb(bytes, 0x80, &state);
  printf("%ld %d\n", (long)result, errno == EILSEQ);
  memset(&state, 0, sizeof state);
  printf("%ld ", (long)c8rtomb(bytes, 0xE2, &state));
  result = c8rtomb(bytes, 0, &state);
  printf("%ld %d %d\n", (long)result, bytes[0], mbsinit(&state) != 0);
  return 0;
}
)C");
    AssertReturned(run, "4 f0 0\n-3 9f 0\n-3 98 0\n-3 80 1\n1 7a 1\n-2 0\n1 c3 0\n-3 a9 1\n3 0\n"
                        "-1 1\n0 00\n0 0 0 4 1 f0 9f 98 80 55\n1 A\n-1 1\n0 -1 1\n0 1 0 1\n");
  }

  TEST_METHOD(ANullPointerToTheConversionsIsTheNullCharacter)
  {
    // C23 7.30.1: a null pointer for the bytes reads the empty string, and a null pointer for the characters writes a null
    // one. Which is an error in the middle of a character and a pending unit in the middle of a pair.
    const ProgramRun run = RunProgram(R"C(#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <uchar.h>
#include <wchar.h>
int main(void)
{
  mbstate_t state;
  char16_t unit16 = 0;
  char bytes[8];
  memset(&state, 0, sizeof state);
  printf("%ld %ld %ld\n", (long)mbrtowc(NULL, NULL, 0, &state), (long)mbrtoc16(NULL, NULL, 0, &state),
         (long)mbrtoc32(NULL, NULL, 0, &state));
  printf("%ld %ld\n", (long)wcrtomb(NULL, L'a', &state), (long)c16rtomb(NULL, 7, &state));

  (void)mbrtoc16(&unit16, "\xf0\x9f\x98\x80", 4, &state);
  unit16 = 0;
  printf("%ld %x %d\n", (long)mbrtoc16(&unit16, NULL, 0, &state), unit16, mbsinit(&state) != 0);

  memset(&state, 0, sizeof state);
  (void)mbrtowc(NULL, "\xe2", 1, &state);
  errno = 0;
  printf("%ld %d\n", (long)mbrtowc(NULL, NULL, 0, &state), errno == EILSEQ);

  // A null unit ends a pair that was begun.
  memset(&state, 0, sizeof state);
  printf("%ld ", (long)c16rtomb(bytes, 0xD83D, &state));
  printf("%ld %d\n", (long)c16rtomb(NULL, 0, &state), mbsinit(&state) != 0);
  printf("%ld ", (long)c16rtomb(bytes, 0xD83D, &state));
  bytes[0] = 7;
  printf("%ld %d %d\n", (long)c16rtomb(bytes, 0, &state), mbsinit(&state) != 0, bytes[0]);
  return 0;
}
)C");
    AssertReturned(run, "0 0 0\n1 1\n-3 0 1\n-1 1\n0 1 1\n0 1 1 0\n");
  }

  TEST_METHOD(OneLocaleIsReportedAsCUtf8)
  {
    // glibc reports "C" for the names "C" and "POSIX", has more categories, and takes more names, en_US.UTF-8 among them
    // where that is installed.
    const ProgramRun run = RunProgram(R"C(#include <limits.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
int main(void)
{
  printf("%s %s %s %s %s\n", setlocale(LC_ALL, NULL), setlocale(LC_ALL, ""), setlocale(LC_ALL, "C"), setlocale(LC_CTYPE, "POSIX"),
         setlocale(LC_COLLATE, "C.UTF-8"));
  printf("%d %d %d %d %d\n", setlocale(LC_ALL, "en_US.UTF-8") == NULL, setlocale(LC_ALL, "C.utf8") == NULL, setlocale(7, NULL) == NULL,
         setlocale(-1, NULL) == NULL, setlocale(LC_ALL, "c") == NULL);
  printf("%s\n", setlocale(LC_ALL, NULL));
  struct lconv* conventions = localeconv();
  printf("[%s] %d %d\n", conventions->decimal_point, conventions->frac_digits == CHAR_MAX, conventions->int_n_sign_posn == CHAR_MAX);
  printf("%d %d\n", (int)MB_CUR_MAX, MB_LEN_MAX);
  return 0;
}
)C");
    AssertReturned(run, "C.UTF-8 C.UTF-8 C.UTF-8 C.UTF-8 C.UTF-8\n1 1 1 1 1\nC.UTF-8\n[.] 1 1\n4 4\n");
  }

  TEST_METHOD(CheckedArithmeticRefusesTheTypesC23LeavesOut)
  {
    // The operands and the result may be any integer type but plain char, bool, a bit-precise type and an enumerated type.
    // The last is the one that is taken: an enumerated type is its underlying one to a _Generic selection.
    const std::vector<std::string> refused = {"bool result; int x = 1; ckd_add(&result, x, x);",
                                              "char result; int x = 1; ckd_sub(&result, x, x);",
                                              "int result; char x = 1; ckd_mul(&result, x, 1);",
                                              "int result; bool x = true; ckd_add(&result, x, 1);",
                                              "unsigned _BitInt(8) result; ckd_add(&result, 1, 1);",
                                              "int result; unsigned _BitInt(8) x = 1; ckd_add(&result, 1, x);",
                                              "int result; ckd_add(&result, 1.5, 1);",
                                              "float result; ckd_add(&result, 1, 1);",
                                              "const int result = 0; ckd_add(&result, 1, 1);",
                                              "int result; ckd_add(result, 1, 1);",
                                              "int result; int* pointer = &result; ckd_add(&result, pointer, 1);"};
    for (const std::string& statement : refused)
    {
      const std::string text = "#include <stdckdint.h>\nint main(void)\n{\n  " + statement + "\n  return 0;\n}\n";
      const ProgramRun run = RunProgram(text);
      Logger::WriteMessage(statement.c_str());
      Assert::IsTrue(run.end == ProgramEnd::NotCompiled);
      Assert::AreEqual(4u, run.error.place.line);
    }
    const ProgramRun accepted = RunProgram(R"C(#include <stdckdint.h>
#include <stdio.h>
enum Small { First, Second };
int main(void)
{
  enum Small result = First;
  const bool overflow = ckd_add(&result, 1, 1);
  const int constant = 3;
  int plain = 0;
  const bool second = ckd_mul(&plain, constant, constant);
  printf("%d %d %d %d\n", overflow, (int)result, second, plain);
  return 0;
}
)C");
    AssertReturned(accepted, "0 2 0 9\n");
  }
};

} // namespace Neuron::NccCoreTests
