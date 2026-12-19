// Tests/RuntimeTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in RuntimeTests; delete it then, and never before (AGENTS.md §3). It calls Runtime's placeholder, so
// that the suite also proves it links the library it tests.
#include "pch.h"
#include "Runtime/RuntimeSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Runtime::RuntimeSmokeValue() == 4, L"the Runtime placeholder must link and answer 4");
  }
};

} // namespace Neuron::RuntimeTests
