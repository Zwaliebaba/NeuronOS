// Tests/InstanceCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in InstanceCoreTests; delete it then, and never before (AGENTS.md §3). It calls InstanceCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "InstanceCore/InstanceCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::InstanceCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::InstanceCore::InstanceCoreSmokeValue() == 1, L"the InstanceCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::InstanceCoreTests
