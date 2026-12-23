// Tests/WorkspaceCoreTests/MergeDocumentTests.cpp: a merge object built from its versions, in any order.
#include "pch.h"
#include "Encoding/Change.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/MergeDocument.h"

#include <algorithm>
#include <cstddef>
#include <numeric>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

[[nodiscard]] Edit Putting(std::string_view _key, std::string_view _value)
{
  Edit edit;
  edit.Put(BytesOf(_key), BytesOf(_value));
  return edit;
}

[[nodiscard]] std::vector<std::vector<std::uint8_t>> ValuesOf(const MergeDocument& _document, std::string_view _key)
{
  std::vector<std::vector<std::uint8_t>> values;
  for (const Merge::ValueView value : _document.ValuesAt(BytesOf(_key)))
  {
    values.emplace_back(value.begin(), value.end());
  }
  return values;
}

[[nodiscard]] bool ShowsOnly(const MergeDocument& _document, std::string_view _key, std::string_view _value)
{
  const auto values = ValuesOf(_document, _key);
  return values.size() == 1 && values.front() == BytesOf(_value);
}

/// Two devices that start from one version, each write twice while apart, and one version that has seen all of it.
[[nodiscard]] std::vector<MadeVersion> HistoryWithABranch()
{
  MergeDocument one(OBJECT);
  MergeDocument other(OBJECT);
  std::vector<MadeVersion> versions{MakeVersion(one, Name(1), Putting("k", "start"))};
  TakeAll(other, versions);
  versions.push_back(MakeVersion(one, Name(2), Putting("k", "one")));
  versions.push_back(MakeVersion(one, Name(3), Putting("only one", "x")));
  versions.push_back(MakeVersion(other, Name(4), Putting("k", "other")));
  Edit removal;
  removal.Remove(BytesOf("only one")); // it has not heard of it, so this replaces nothing
  versions.push_back(MakeVersion(other, Name(5), removal));
  TakeAll(one, versions);
  versions.push_back(MakeVersion(one, Name(6), Putting("merged", "y")));
  return versions;
}

} // namespace

TEST_CLASS(MergeDocumentTests)
{
public:
  TEST_METHOD(EveryOrderOfArrivalShowsTheSame)
  {
    const std::vector<MadeVersion> versions = HistoryWithABranch();
    std::vector<std::size_t> order(versions.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::size_t orderCount = 0;
    do
    {
      MergeDocument document(OBJECT);
      for (const std::size_t index : order)
      {
        const TakeResult result = document.Take(versions[index].View());
        Assert::IsTrue(result == TakeResult::Taken || result == TakeResult::Waiting);
      }
      Assert::AreEqual(std::size_t{0}, document.WaitingCount());
      Assert::IsTrue(document.Heads() == std::vector{Name(6)});
      const auto values = ValuesOf(document, "k");
      Assert::IsTrue(values == std::vector{BytesOf("one"), BytesOf("other")});
      Assert::AreEqual(std::size_t{1}, ValuesOf(document, "only one").size());
      Assert::AreEqual(std::size_t{1}, ValuesOf(document, "merged").size());
      ++orderCount;
    } while (std::ranges::next_permutation(order).found);
    Assert::AreEqual(std::size_t{720}, orderCount);
  }

  TEST_METHOD(AnEditAfterBothReplacesBoth)
  {
    const std::vector<MadeVersion> versions = HistoryWithABranch();
    MergeDocument document(OBJECT);
    TakeAll(document, versions);
    (void)MakeVersion(document, Name(7), Putting("k", "settled"));
    Assert::IsTrue(ShowsOnly(document, "k", "settled"));
    Edit removal;
    removal.Remove(BytesOf("k"));
    (void)MakeVersion(document, Name(8), removal);
    Assert::IsTrue(ValuesOf(document, "k").empty());
  }

  TEST_METHOD(AVersionIsTakenOnce)
  {
    const std::vector<MadeVersion> versions = HistoryWithABranch();
    MergeDocument document(OBJECT);
    Assert::IsTrue(document.Take(versions[1].View()) == TakeResult::Waiting);
    Assert::IsTrue(document.Take(versions[1].View()) == TakeResult::Waiting);
    Assert::AreEqual(std::size_t{1}, document.WaitingCount());
    Assert::IsTrue(document.Take(versions[0].View()) == TakeResult::Taken);
    Assert::IsTrue(document.Take(versions[1].View()) == TakeResult::AlreadyTaken);
    Assert::AreEqual(std::size_t{0}, document.WaitingCount());
  }

  TEST_METHOD(AVersionThatFollowsNothingIsRefused)
  {
    MergeDocument document(OBJECT);
    const MadeVersion version{.change = Name(1), .follows = {}, .content = {}};
    Assert::IsTrue(document.Take(version.View()) == TakeResult::Refused);
    Assert::IsTrue(document.Heads() == std::vector{OBJECT});
  }

  // One device with a fault must not stop the others: what follows its version counts as if it had said nothing.
  TEST_METHOD(ContentThatDoesNotReadChangesNothingAndStopsNothing)
  {
    MergeDocument document(OBJECT);
    const MadeVersion first = MakeVersion(document, Name(1), Putting("k", "v"));
    const MadeVersion broken{.change = Name(2), .follows = {Name(1)}, .content = BytesOf("no content")};
    Assert::IsTrue(document.Take(broken.View()) == TakeResult::Unreadable);
    const MadeVersion last = MakeVersion(document, Name(3), Putting("k", "w"));
    Assert::IsTrue(last.follows == std::vector{Name(2)});

    MergeDocument other(OBJECT);
    TakeAll(other, std::vector{last, broken, first});
    Assert::AreEqual(std::size_t{0}, other.WaitingCount());
    Assert::IsTrue(ShowsOnly(other, "k", "w"));
  }

  TEST_METHOD(AHeldVersionShowsNothingUntilItIsAccepted)
  {
    MergeDocument document(OBJECT);
    (void)MakeVersion(document, Name(1), Putting("k", "v"));
    (void)MakeVersion(document, Name(2), Putting("k", "doubtful"));
    document.Hold(Name(2));
    Assert::IsTrue(ShowsOnly(document, "k", "v"));
    document.Accept(Name(2));
    Assert::IsTrue(ShowsOnly(document, "k", "doubtful"));
  }

  TEST_METHOD(AnEditThatCanNotBeWritten)
  {
    const MergeDocument document(OBJECT);
    Assert::IsTrue(document.Write({}).error() == WorkspaceCore::EditFault::Empty);
    Edit edit;
    edit.Put(BytesOf("k"), std::vector<std::uint8_t>(Merge::VALUE_BYTES_MAX + 1));
    Assert::IsTrue(document.Write(edit).error() == WorkspaceCore::EditFault::TooLarge);
  }

  // More versions apart than one change may follow: two edits in a row bring them all together.
  TEST_METHOD(MoreHeadsThanAChangeMayFollow)
  {
    MergeDocument document(OBJECT);
    for (std::size_t index = 0; index != Encoding::FOLLOWED_CHANGES_MAX + 10; ++index)
    {
      Hash256 change = Name(1);
      change[1] = static_cast<std::uint8_t>(index);
      change[2] = static_cast<std::uint8_t>(index >> 8U);
      MergeDocument apart(OBJECT);
      const MadeVersion version = MakeVersion(apart, change, Putting("k", "v"));
      Assert::IsTrue(document.Take(version.View()) == TakeResult::Taken);
    }
    const MadeVersion first = MakeVersion(document, Name(2), Putting("k", "w"));
    Assert::AreEqual(Encoding::FOLLOWED_CHANGES_MAX, first.follows.size());
    Assert::AreEqual(std::size_t{11}, document.Heads().size());
    (void)MakeVersion(document, Name(3), Putting("k", "x"));
    Assert::AreEqual(std::size_t{1}, document.Heads().size());
    Assert::IsTrue(ShowsOnly(document, "k", "x"));
  }

  TEST_METHOD(WhatWaitsHasACeiling)
  {
    MergeDocument document(OBJECT);
    const std::vector<Hash256> missing{Name(9)};
    for (std::size_t index = 0; index != WorkspaceCore::WAITING_VERSIONS_MAX; ++index)
    {
      Hash256 change = Name(1);
      change[1] = static_cast<std::uint8_t>(index);
      change[2] = static_cast<std::uint8_t>(index >> 8U);
      Assert::IsTrue(document.Take({.change = change, .follows = missing, .content = {}}) == TakeResult::Waiting);
    }
    Assert::IsTrue(document.Take({.change = Name(2), .follows = missing, .content = {}}) == TakeResult::Full);
    // What can be taken at once needs no room.
    const std::vector<Hash256> creation{OBJECT};
    Assert::IsTrue(document.Take({.change = Name(9), .follows = creation, .content = {}}) == TakeResult::Unreadable);
    Assert::AreEqual(std::size_t{0}, document.WaitingCount());
  }
};

} // namespace Neuron::WorkspaceCoreTests
