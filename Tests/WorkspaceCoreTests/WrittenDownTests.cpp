// Tests/WorkspaceCoreTests/WrittenDownTests.cpp: what you typed back from paper, in the workspace.
#include "pch.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/WrittenDown.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

using Encoding::PeerAddress;
using WorkspaceCore::WrittenDown;

constexpr WrittenDown IDENTITY{.thing = Name(0x41), .address = {}};
constexpr WrittenDown NODE{.thing = Name(0x42), .address = PeerAddress{.ipv6 = {1, 2, 3}, .portNumber = 4100}};
constexpr WrittenDown MOVED{.thing = Name(0x42), .address = PeerAddress{.ipv6 = {1, 2, 4}, .portNumber = 4100}};

} // namespace

TEST_CLASS(WrittenDownTests)
{
public:
  TEST_METHOD(WhatTwoDevicesMarkedApartIsBothThere)
  {
    MergeDocument one(OBJECT);
    MergeDocument other(OBJECT);
    Edit ofOne;
    Assert::IsTrue(WorkspaceCore::MarkWrittenDown(ofOne, NODE));
    Edit ofOther;
    Assert::IsTrue(WorkspaceCore::MarkWrittenDown(ofOther, IDENTITY));
    Assert::IsTrue(WorkspaceCore::MarkWrittenDown(ofOther, MOVED));

    const MadeVersion byOne = MakeVersion(one, Name(2), ofOne);
    const MadeVersion byOther = MakeVersion(other, Name(3), ofOther);
    TakeAll(one, std::vector{byOther});
    TakeAll(other, std::vector{byOne});

    const std::vector<WrittenDown> written = WorkspaceCore::WrittenDownIn(one);
    Assert::IsTrue(written == WorkspaceCore::WrittenDownIn(other));
    Assert::AreEqual(std::size_t{3}, written.size());
    Assert::IsTrue(written.front() == IDENTITY && std::ranges::contains(written, NODE) && std::ranges::contains(written, MOVED));
  }

  TEST_METHOD(ANewAddressTakesThePlaceOfTheLast)
  {
    MergeDocument document(OBJECT);
    std::uint8_t name = 2;
    for (const WrittenDown& written : {NODE, MOVED})
    {
      Edit edit;
      Assert::IsTrue(WorkspaceCore::MarkWrittenDown(edit, written));
      static_cast<void>(MakeVersion(document, Name(name++), edit));
    }

    Assert::IsTrue(WorkspaceCore::WrittenDownIn(document) == std::vector{MOVED});
  }

  TEST_METHOD(NothingIsMarkedForANameOfZerosOrAPortNumberOfZero)
  {
    Edit edit;

    Assert::IsFalse(WorkspaceCore::MarkWrittenDown(edit, {}));
    Assert::IsFalse(WorkspaceCore::MarkWrittenDown(edit, {.thing = Name(0x42), .address = PeerAddress{}}));

    Assert::IsTrue(edit.IsEmpty());
  }
};

} // namespace Neuron::WorkspaceCoreTests
