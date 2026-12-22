// Tests/SyncTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in SyncTests; delete it then, and never before (AGENTS.md §3). It calls Sync's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "Sync/SyncSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SyncTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Sync::SyncSmokeValue() == 1, L"the Sync placeholder must link and answer 1");
  }
};

} // namespace Neuron::SyncTests
