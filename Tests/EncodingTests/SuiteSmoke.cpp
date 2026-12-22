// Tests/EncodingTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in EncodingTests; delete it then, and never before (AGENTS.md §3). It calls Encoding's placeholder, so that the
// suite also proves it links the library it tests.
#include "pch.h"
#include "Encoding/EncodingSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::EncodingTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Encoding::EncodingSmokeValue() == 1, L"the Encoding placeholder must link and answer 1");
  }
};

} // namespace Neuron::EncodingTests
