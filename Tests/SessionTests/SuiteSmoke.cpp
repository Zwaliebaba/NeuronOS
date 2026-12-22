// Tests/SessionTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in SessionTests; delete it then, and never before (AGENTS.md §3). It calls Session's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "Session/SessionSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::SessionTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Session::SessionSmokeValue() == 1, L"the Session placeholder must link and answer 1");
  }
};

} // namespace Neuron::SessionTests
