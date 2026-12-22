// Tests/FixtureCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in FixtureCoreTests; delete it then, and never before (AGENTS.md §3). It calls FixtureCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "Tools/FixtureCore/FixtureCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::FixtureCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::FixtureCore::FixtureCoreSmokeValue() == 1, L"the FixtureCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::FixtureCoreTests
