// Tests/GateCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in GateCoreTests; delete it then, and never before (AGENTS.md §3). It calls GateCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "GateCore/GateCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::GateCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::GateCore::GateCoreSmokeValue() == 1, L"the GateCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::GateCoreTests
