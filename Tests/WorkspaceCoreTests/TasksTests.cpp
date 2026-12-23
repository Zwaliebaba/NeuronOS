// Tests/WorkspaceCoreTests/TasksTests.cpp: the tasks of the workspace, and what a task's body holds.
#include "pch.h"
#include "Tests/WorkspaceCoreTests/Versions.h"
#include "WorkspaceCore/Tasks.h"

#include <array>
#include <string>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::WorkspaceCoreTests
{
namespace
{

using WorkspaceCore::ListedTask;

constexpr Hash256 LISBON = Name(0x73);
constexpr Hash256 TAXES = Name(0x74);

[[nodiscard]] Edit Goal(std::string_view _goal)
{
  Edit edit;
  Assert::IsTrue(WorkspaceCore::SetGoal(edit, _goal));
  return edit;
}

[[nodiscard]] Edit Finished(bool _isFinished)
{
  Edit edit;
  WorkspaceCore::SetFinished(edit, _isFinished);
  return edit;
}

/// Two copies that each make one edit after the same version, and then hear of the other's.
[[nodiscard]] std::array<MergeDocument, 2> Apart(const Edit& _before, const Edit& _one, const Edit& _other)
{
  std::array copies{MergeDocument(OBJECT), MergeDocument(OBJECT)};
  const MadeVersion before = MakeVersion(copies[0], Name(1), _before);
  TakeAll(copies[1], std::vector{before});
  const MadeVersion one = MakeVersion(copies[0], Name(2), _one);
  const MadeVersion other = MakeVersion(copies[1], Name(3), _other);
  TakeAll(copies[0], std::vector{other});
  TakeAll(copies[1], std::vector{one});
  return copies;
}

} // namespace

TEST_CLASS(TasksTests)
{
public:
  TEST_METHOD(TasksAreListedAndTakenOut)
  {
    MergeDocument workspace(OBJECT);
    Edit edit;
    Assert::IsTrue(WorkspaceCore::ListTask(edit, TAXES, Name(0x61)));
    Assert::IsTrue(WorkspaceCore::ListTask(edit, LISBON, Name(0x60)));
    Assert::IsFalse(WorkspaceCore::ListTask(edit, Name(0x75), Hash256{}));
    Assert::IsFalse(WorkspaceCore::ListTask(edit, Hash256{}, Name(0x60)));
    (void)MakeVersion(workspace, Name(1), edit);
    Assert::IsTrue(WorkspaceCore::TasksIn(workspace) == std::vector{ListedTask{LISBON, {Name(0x60)}}, ListedTask{TAXES, {Name(0x61)}}});
    Edit removal;
    WorkspaceCore::UnlistTask(removal, LISBON);
    (void)MakeVersion(workspace, Name(2), removal);
    Assert::IsTrue(WorkspaceCore::TasksIn(workspace) == std::vector{ListedTask{TAXES, {Name(0x61)}}});
  }

  TEST_METHOD(ABodyHoldsWhatATaskIs)
  {
    MergeDocument body(OBJECT);
    Edit edit = Goal("Plan the Lisbon trip");
    WorkspaceCore::AddOwnedObject(edit, Name(0x51));
    WorkspaceCore::AddOwnedObject(edit, Name(0x50));
    WorkspaceCore::AddReference(edit, Name(0x52), TAXES);
    WorkspaceCore::AddApp(edit, Name(0x68));
    WorkspaceCore::AddApp(edit, Name(0x69));
    (void)MakeVersion(body, Name(1), edit);
    Assert::IsTrue(WorkspaceCore::GoalsOf(body) == std::vector<std::string>{"Plan the Lisbon trip"});
    Assert::IsTrue(WorkspaceCore::OwnedObjectsOf(body) == std::vector{Name(0x50), Name(0x51)});
    Assert::IsTrue(WorkspaceCore::ReferencesOf(body) == std::vector{WorkspaceCore::Reference{Name(0x52), {TAXES}}});
    Assert::IsTrue(WorkspaceCore::AppsOf(body) == std::vector{Name(0x68), Name(0x69)});
    Assert::IsFalse(WorkspaceCore::IsFinished(body));
    Edit removal;
    WorkspaceCore::RemoveReference(removal, Name(0x52));
    WorkspaceCore::RemoveApp(removal, Name(0x68));
    (void)MakeVersion(body, Name(2), removal);
    Assert::IsTrue(WorkspaceCore::ReferencesOf(body).empty());
    Assert::IsTrue(WorkspaceCore::AppsOf(body) == std::vector{Name(0x69)});
  }

  TEST_METHOD(GoalsWrittenApartAreBothShown)
  {
    for (const MergeDocument& copy : Apart(Goal("Lisbon"), Goal("Lisbon in May"), Goal("Lisbon in June")))
    {
      Assert::IsTrue(WorkspaceCore::GoalsOf(copy) == std::vector<std::string>{"Lisbon in May", "Lisbon in June"});
    }
  }

  TEST_METHOD(ATaskOpenedAgainApartIsNotFinished)
  {
    for (const MergeDocument& copy : Apart(Finished(true), Finished(true), Finished(false)))
    {
      Assert::IsFalse(WorkspaceCore::IsFinished(copy));
    }
    for (const MergeDocument& copy : Apart(Finished(false), Finished(true), Finished(true)))
    {
      Assert::IsTrue(WorkspaceCore::IsFinished(copy));
    }
  }

  TEST_METHOD(WhatIsNoGoal)
  {
    Edit edit;
    Assert::IsFalse(WorkspaceCore::SetGoal(edit, ""));
    Assert::IsFalse(WorkspaceCore::SetGoal(edit, std::string(WorkspaceCore::GOAL_BYTES_MAX + 1, 'a')));
    Assert::IsFalse(WorkspaceCore::SetGoal(edit, "two\nlines"));
    Assert::IsTrue(edit.IsEmpty());
  }
};

} // namespace Neuron::WorkspaceCoreTests
