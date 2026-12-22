// Tests/PlacementCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in PlacementCoreTests; delete it then, and never before (AGENTS.md §3). It calls PlacementCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "PlacementCore/PlacementCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::PlacementCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::PlacementCore::PlacementCoreSmokeValue() == 1, L"the PlacementCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::PlacementCoreTests
