// Tests/AssemblerTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in AssemblerTests; delete it then, and never before (AGENTS.md §3). It calls Assembler's placeholder, so
// that the suite also proves it links the library it tests.
#include "pch.h"
#include "Assembler/AssemblerSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::AssemblerTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Assembler::AssemblerSmokeValue() == 5, L"the Assembler placeholder must link and answer 5");
  }
};

} // namespace Neuron::AssemblerTests
