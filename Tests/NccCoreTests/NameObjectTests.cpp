// Tests/NccCoreTests/NameObjectTests.cpp
//
// The names and source lines ncc writes beside a component (ADR-098): a program that faults on the interpreter is
// traced to its function, file and line, and the component's bytes say nothing of where its source stood.
#include "pch.h"
#include "Tests/NccCoreTests/RunProgram.h"

#include "Crypto/HashKind.h"
#include "PCode/NameObject.h"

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

/// Runs the program, which has to fault, and returns the place the object beside it gives for the fault.
[[nodiscard]] std::string PlaceOfFault(const std::vector<std::pair<std::string_view, std::string_view>>& _programs)
{
  const ProgramRun run = RunProgramFiles(_programs);
  Assert::IsTrue(run.end == ProgramEnd::Faulted);
  const auto compiled = CompileWithLibrary(_programs);
  Assert::IsTrue(compiled.has_value());
  Assert::IsTrue(compiled->component == run.component);
  const auto names = PCode::ReadNameObject(compiled->nameObject);
  Assert::IsTrue(names.has_value());
  Assert::IsTrue(names->component == Crypto::HashOf(Crypto::HashKind::Component, run.component));
  PCode::SourceLine line;
  Assert::IsTrue(PCode::FindSourceLine(*names, run.fault.functionNumber, run.fault.instructionIndex, line));
  return std::string(line.function) + " " + std::string(line.file) + ":" + std::to_string(line.line);
}

} // namespace

TEST_CLASS(NameObjectTests)
{
public:
  TEST_METHOD(AFaultIsTracedToItsFunctionFileAndLine)
  {
    const std::string place = PlaceOfFault({{"Program.c", R"C(static int Read(int* from)
{
  return *from;
}

int main(void)
{
  int* volatile nothing = nullptr;
  return Read(nothing);
}
)C"}});
    Assert::AreEqual(std::string("Read Program.c:3"), place);
  }

  TEST_METHOD(AFaultInAnotherFileNamesThatFile)
  {
    const std::string place = PlaceOfFault({{"Program.c", R"C(int Divide(int by);
int main(void)
{
  return Divide(0);
}
)C"},
                                            {"Sums/Divide.c", R"C(int Divide(int by)
{
  volatile int zero = by;

  return 1 / zero;
}
)C"}});
    Assert::AreEqual(std::string("Divide Sums/Divide.c:5"), place);
  }

  TEST_METHOD(TheComponentIsTheSameWhereverItsSourceStood)
  {
    constexpr std::string_view PROGRAM = "int g_total = 7;\nint main(void)\n{\n  return g_total;\n}\n";
    const std::string moved = "\n\n\n" + std::string(PROGRAM);
    const auto first = CompileWithLibrary({{"Program.c", PROGRAM}});
    const auto second = CompileWithLibrary({{"Elsewhere/Other.c", moved}});
    Assert::IsTrue(first.has_value() && second.has_value());
    Assert::IsTrue(first->component == second->component);
    Assert::IsTrue(first->nameObject != second->nameObject);

    const auto names = PCode::ReadNameObject(first->nameObject);
    Assert::IsTrue(names.has_value());
    bool isNamed = false;
    for (const PCode::NamedData& datum : names->data)
    {
      isNamed = isNamed || (datum.name == "g_total" && datum.sizeBytes == 4);
    }
    Assert::IsTrue(isNamed);
  }

  TEST_METHOD(EveryInstructionOfEveryFunctionHasAPlace)
  {
    const auto compiled =
      CompileWithLibrary({{"Program.c", "#include <stdio.h>\nint main(void)\n{\n  printf(\"%d\\n\", 3);\n  return 0;\n}\n"}});
    Assert::IsTrue(compiled.has_value());
    const auto names = PCode::ReadNameObject(compiled->nameObject);
    Assert::IsTrue(names.has_value());
    const auto component = Runtime::Component::Verify(compiled->component);
    Assert::IsTrue(component.has_value());
    Assert::AreEqual(std::size_t{component->Header().functionCount}, names->functions.size());
    std::uint64_t instructionCount = 0;
    for (std::uint32_t number = 1; number <= names->functions.size(); ++number)
    {
      const PCode::NamedFunction& function = names->functions[number - 1];
      instructionCount += function.instructionCount;
      PCode::SourceLine line;
      Assert::IsTrue(PCode::FindSourceLine(*names, number, function.instructionCount - 1, line));
      Assert::IsFalse(line.file.empty());
    }
    Assert::IsTrue(instructionCount == component->Header().instructionCount);
  }
};

} // namespace Neuron::NccCoreTests
