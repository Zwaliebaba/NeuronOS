// Tests/WorkspaceCoreTests/WrittenDownTests.cpp: what you typed back from paper, in the workspace.
#include "pch.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/WrittenDown.h"

#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{

TEST_CLASS(WrittenDownTests)
{
public:
  TEST_METHOD(WhatTwoDevicesMarkedApartIsBothThere)
  {
    MergeDocument one(OBJECT);
    MergeDocument other(OBJECT);
    Edit ofOne;
    Assert::IsTrue(WorkspaceCore::MarkWrittenDown(ofOne, Name(0x42)));
    Edit ofOther;
    Assert::IsTrue(WorkspaceCore::MarkWrittenDown(ofOther, Name(0x41)));
    Assert::IsTrue(WorkspaceCore::MarkWrittenDown(ofOther, Name(0x42)));

    const MadeVersion byOne = MakeVersion(one, Name(2), ofOne);
    const MadeVersion byOther = MakeVersion(other, Name(3), ofOther);
    TakeAll(one, std::vector{byOther});
    TakeAll(other, std::vector{byOne});

    const std::vector expected{Name(0x41), Name(0x42)};
    Assert::IsTrue(WorkspaceCore::WrittenDownIn(one) == expected);
    Assert::IsTrue(WorkspaceCore::WrittenDownIn(other) == expected);
  }

  TEST_METHOD(NothingIsMarkedForANameOfZeros)
  {
    Edit edit;

    Assert::IsFalse(WorkspaceCore::MarkWrittenDown(edit, Hash256{}));

    Assert::IsTrue(edit.IsEmpty());
  }
};

} // namespace Neuron::WorkspaceCoreTests
