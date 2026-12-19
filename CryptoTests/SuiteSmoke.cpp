// CryptoTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in CryptoTests; delete it then, and never before (AGENTS.md §3). It calls Crypto's placeholder, so
// that the suite also proves it links the library it tests.
#include "pch.h"
#include "Crypto/CryptoSmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::CryptoTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Crypto::CryptoSmokeValue() == 2, L"the Crypto placeholder must link and answer 2");
  }
};

} // namespace Neuron::CryptoTests
