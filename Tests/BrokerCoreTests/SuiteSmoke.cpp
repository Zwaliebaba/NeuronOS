// Tests/BrokerCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in BrokerCoreTests; delete it then, and never before (AGENTS.md §3). It calls BrokerCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "BrokerCore/BrokerCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::BrokerCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::BrokerCore::BrokerCoreSmokeValue() == 1, L"the BrokerCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::BrokerCoreTests
