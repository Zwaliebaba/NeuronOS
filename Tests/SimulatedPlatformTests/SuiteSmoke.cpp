// Tests/SimulatedPlatformTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in SimulatedPlatformTests; delete it then, and never before (AGENTS.md §3). It calls SimulatedPlatform's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "Tools/SimulatedPlatform/SimulatedPlatformSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SimulatedPlatformTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::SimulatedPlatform::SimulatedPlatformSmokeValue() == 1,
                   L"the SimulatedPlatform placeholder must link and answer 1");
  }
};

} // namespace Neuron::SimulatedPlatformTests
