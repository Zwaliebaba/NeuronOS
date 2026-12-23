// Tests/WorkspaceCoreTests/NamesTests.cpp: petnames.
#include "pch.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/Names.h"

#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

using WorkspaceCore::NamedTargets;

[[nodiscard]] Edit Naming(std::string_view _name, const Hash256& _target)
{
  Edit edit;
  Assert::IsTrue(WorkspaceCore::SetName(edit, _name, _target));
  return edit;
}

} // namespace

TEST_CLASS(NamesTests)
{
public:
  TEST_METHOD(WhatIsAName)
  {
    Assert::IsTrue(WorkspaceCore::IsName("Thesis draft"));
    Assert::IsTrue(WorkspaceCore::IsName("Caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"));
    Assert::IsTrue(WorkspaceCore::IsName(std::string(WorkspaceCore::NAME_BYTES_MAX, 'a')));
    Assert::IsFalse(WorkspaceCore::IsName(""));
    Assert::IsFalse(WorkspaceCore::IsName(std::string(WorkspaceCore::NAME_BYTES_MAX + 1, 'a')));
    for (const std::string_view text :
         {std::string_view("a\nb"), std::string_view("a\0b", 3), std::string_view("\x7F"),
          std::string_view("\xC2\x85"),         // a control character of two bytes
          std::string_view("\xC0\x80"),         // zero in two bytes
          std::string_view("\xE0\x80\xAF"),     // a slash in three
          std::string_view("\xF0\x80\x80\xAF"), // and in four
          std::string_view("\xED\xA0\x80"),     // half of a pair of UTF-16
          std::string_view("\xF4\x90\x80\x80"), // above the last character
          std::string_view("\xF5\x80\x80\x80"), std::string_view("\x80"), std::string_view("\xE2\x82"), std::string_view("\xE2\x82x")})
    {
      Assert::IsFalse(WorkspaceCore::IsName(text));
    }
    Edit edit;
    Assert::IsFalse(WorkspaceCore::SetName(edit, "a\nb", Name(0x70)));
    Assert::IsFalse(WorkspaceCore::SetName(edit, "a", Hash256{}));
    Assert::IsTrue(edit.IsEmpty());
  }

  TEST_METHOD(NamesAreSetMovedAndCleared)
  {
    MergeDocument folder(OBJECT);
    (void)MakeVersion(folder, Name(1), Naming("Thesis", Name(0x70)));
    (void)MakeVersion(folder, Name(2), Naming("Notes", Name(0x71)));
    Assert::IsTrue(WorkspaceCore::NamesIn(folder) ==
                   std::vector{NamedTargets{"Notes", {Name(0x71)}}, NamedTargets{"Thesis", {Name(0x70)}}});
    (void)MakeVersion(folder, Name(3), Naming("Notes", Name(0x72)));
    Assert::IsTrue(WorkspaceCore::TargetsOf(folder, "Notes") == std::vector{Name(0x72)});
    Edit edit;
    WorkspaceCore::ClearName(edit, "Notes");
    (void)MakeVersion(folder, Name(4), edit);
    Assert::IsTrue(WorkspaceCore::TargetsOf(folder, "Notes").empty());
    Assert::AreEqual(std::size_t{1}, WorkspaceCore::NamesIn(folder).size());
  }

  TEST_METHOD(ANameGivenTwiceApartShowsBoth)
  {
    MergeDocument one(OBJECT);
    MergeDocument other(OBJECT);
    const MadeVersion ofOne = MakeVersion(one, Name(1), Naming("Anna", Name(0x72)));
    const MadeVersion ofOther = MakeVersion(other, Name(2), Naming("Anna", Name(0x71)));
    TakeAll(one, std::vector{ofOther});
    TakeAll(other, std::vector{ofOne});
    const std::vector both{Name(0x71), Name(0x72)};
    Assert::IsTrue(WorkspaceCore::TargetsOf(one, "Anna") == both);
    Assert::IsTrue(WorkspaceCore::TargetsOf(other, "Anna") == both);
  }

  TEST_METHOD(BothGaveTheNameToTheSameThing)
  {
    MergeDocument one(OBJECT);
    MergeDocument other(OBJECT);
    (void)MakeVersion(one, Name(1), Naming("Anna", Name(0x71)));
    const MadeVersion ofOther = MakeVersion(other, Name(2), Naming("Anna", Name(0x71)));
    TakeAll(one, std::vector{ofOther});
    Assert::IsTrue(WorkspaceCore::TargetsOf(one, "Anna") == std::vector{Name(0x71)});
  }

  // Another build, or another device's fault, can have put anything under a name's key.
  TEST_METHOD(WhatIsNotANameIsNotShown)
  {
    MergeDocument folder(OBJECT);
    Edit edit;
    edit.Put(WorkspaceCore::KeyOf(WorkspaceCore::EntryKind::Name, BytesOf("a\nb")), std::vector<std::uint8_t>(32, 7));
    edit.Put(WorkspaceCore::KeyOf(WorkspaceCore::EntryKind::Name, BytesOf("short")), std::vector<std::uint8_t>(31, 7));
    edit.Put(WorkspaceCore::KeyOf(WorkspaceCore::EntryKind::Name, BytesOf("zeros")), std::vector<std::uint8_t>(32));
    edit.Put(WorkspaceCore::KeyOf(WorkspaceCore::EntryKind::Name), std::vector<std::uint8_t>(32, 7));
    edit.Put({200, 1}, std::vector<std::uint8_t>(32, 7));
    (void)MakeVersion(folder, Name(1), edit);
    Assert::IsTrue(WorkspaceCore::NamesIn(folder).empty());
    Assert::IsTrue(WorkspaceCore::TargetsOf(folder, "short").empty());
  }
};

} // namespace Neuron::WorkspaceCoreTests
