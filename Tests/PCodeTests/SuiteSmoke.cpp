// Tests/PCodeTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in PCodeTests; delete it then, and never before (AGENTS.md §3). It calls PCode's placeholder, so
// that the suite also proves it links the library it tests.
#include "pch.h"
#include "PCode/PCodeSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PCodeTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::PCode::PCodeSmokeValue() == 3, L"the PCode placeholder must link and answer 3");
  }
};

} // namespace Neuron::PCodeTests
