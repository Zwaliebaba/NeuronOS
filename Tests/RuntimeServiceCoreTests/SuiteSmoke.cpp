// Tests/RuntimeServiceCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in RuntimeServiceCoreTests; delete it then, and never before (AGENTS.md §3). It calls RuntimeServiceCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "RuntimeServiceCore/RuntimeServiceCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::RuntimeServiceCore::RuntimeServiceCoreSmokeValue() == 1,
                   L"the RuntimeServiceCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
