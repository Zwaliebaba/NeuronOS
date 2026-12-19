// LibraryTests/SuiteSmoke.cpp
//
// vstest.console.exe reports a suite with no tests as a pass, so this placeholder stands guard until the first real
// test lands in LibraryTests; delete it then, and never before (AGENTS.md §3). It calls Library's placeholder, so
// that the suite also proves it links the library it tests.
#include "pch.h"
#include "Library/LibrarySmoke.h"

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::LibraryTests
{

TEST_CLASS(SuiteSmoke)
{
public:
  TEST_METHOD(SuiteIsDiscovered)
  {
    Assert::IsTrue(Neuron::Library::LibrarySmokeValue() == 1, L"the Library placeholder must link and answer 1");
  }
};

} // namespace Neuron::LibraryTests
