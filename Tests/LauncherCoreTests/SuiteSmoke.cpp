// Tests/LauncherCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in LauncherCoreTests; delete it then, and never before (AGENTS.md §3). It calls LauncherCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "LauncherCore/LauncherCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LauncherCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::LauncherCore::LauncherCoreSmokeValue() == 1, L"the LauncherCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::LauncherCoreTests
