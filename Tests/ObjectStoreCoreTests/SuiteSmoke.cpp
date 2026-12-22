// Tests/ObjectStoreCoreTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in ObjectStoreCoreTests; delete it then, and never before (AGENTS.md §3). It calls ObjectStoreCore's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "ObjectStoreCore/ObjectStoreCoreSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::ObjectStoreCoreTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::ObjectStoreCore::ObjectStoreCoreSmokeValue() == 1, L"the ObjectStoreCore placeholder must link and answer 1");
  }
};

} // namespace Neuron::ObjectStoreCoreTests
