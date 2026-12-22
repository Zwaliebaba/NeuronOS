// Tests/IpcTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in IpcTests; delete it then, and never before (AGENTS.md §3). It calls Ipc's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "Ipc/IpcSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::IpcTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Ipc::IpcSmokeValue() == 1, L"the Ipc placeholder must link and answer 1");
  }
};

} // namespace Neuron::IpcTests
