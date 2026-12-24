// WorkspaceCore/Tasks.cpp
#include "pch.h"
#include "WorkspaceCore/Tasks.h"

#include "CoreLibrary/PlainText.h"
#include "WorkspaceCore/Entries.h"
#include "WorkspaceCore/Names.h"

#include <algorithm>
#include <utility>

namespace Neuron::WorkspaceCore
{
namespace
{

[[nodiscard]] Merge::Value ValueOf(const Crypto::Hash256& _hash) noexcept
{
  return {_hash.begin(), _hash.end()};
}

} // namespace

bool ListTask(Edit& _edit, const Crypto::Hash256& _task, const Crypto::Hash256& _body) noexcept
{
  if (_task == Crypto::Hash256{} || _body == Crypto::Hash256{})
  {
    return false;
  }
  _edit.Put(KeyOf(EntryKind::Task, _task), ValueOf(_body));
  return true;
}

void UnlistTask(Edit& _edit, const Crypto::Hash256& _task) noexcept
{
  _edit.Remove(KeyOf(EntryKind::Task, _task));
}

std::vector<ListedTask> TasksIn(const MergeDocument& _workspace) noexcept
{
  std::vector<ListedTask> tasks;
  for (const Crypto::Hash256& task : HashesOf(_workspace, EntryKind::Task))
  {
    std::vector<Crypto::Hash256> bodies = HashesAt(_workspace, KeyOf(EntryKind::Task, task));
    if (!bodies.empty())
    {
      tasks.push_back({.task = task, .bodies = std::move(bodies)});
    }
  }
  return tasks;
}

bool SetGoal(Edit& _edit, std::string_view _goal) noexcept
{
  if (_goal.empty() || _goal.size() > GOAL_BYTES_MAX || !CoreLibrary::IsPlainText(_goal))
  {
    return false;
  }
  _edit.Put(KeyOf(EntryKind::Goal), Merge::Value(_goal.begin(), _goal.end()));
  return true;
}

std::vector<std::string> GoalsOf(const MergeDocument& _body) noexcept
{
  std::vector<std::string> goals;
  for (const Merge::ValueView value : _body.ValuesAt(KeyOf(EntryKind::Goal)))
  {
    std::string goal(value.begin(), value.end());
    if (!goal.empty() && goal.size() <= GOAL_BYTES_MAX && CoreLibrary::IsPlainText(goal) && std::ranges::find(goals, goal) == goals.end())
    {
      goals.push_back(std::move(goal));
    }
  }
  return goals;
}

void AddOwnedObject(Edit& _edit, const Crypto::Hash256& _object) noexcept
{
  _edit.Put(KeyOf(EntryKind::OwnedObject, _object), {});
}

std::vector<Crypto::Hash256> OwnedObjectsOf(const MergeDocument& _body) noexcept
{
  return HashesOf(_body, EntryKind::OwnedObject);
}

void AddReference(Edit& _edit, const Crypto::Hash256& _object, const Crypto::Hash256& _owner) noexcept
{
  _edit.Put(KeyOf(EntryKind::Reference, _object), ValueOf(_owner));
}

void RemoveReference(Edit& _edit, const Crypto::Hash256& _object) noexcept
{
  _edit.Remove(KeyOf(EntryKind::Reference, _object));
}

std::vector<Reference> ReferencesOf(const MergeDocument& _body) noexcept
{
  std::vector<Reference> references;
  for (const Crypto::Hash256& object : HashesOf(_body, EntryKind::Reference))
  {
    std::vector<Crypto::Hash256> owners = HashesAt(_body, KeyOf(EntryKind::Reference, object));
    if (!owners.empty())
    {
      references.push_back({.object = object, .owners = std::move(owners)});
    }
  }
  return references;
}

void AddApp(Edit& _edit, const Crypto::Hash256& _app) noexcept
{
  _edit.Put(KeyOf(EntryKind::App, _app), {});
}

void RemoveApp(Edit& _edit, const Crypto::Hash256& _app) noexcept
{
  _edit.Remove(KeyOf(EntryKind::App, _app));
}

std::vector<Crypto::Hash256> AppsOf(const MergeDocument& _body) noexcept
{
  return HashesOf(_body, EntryKind::App);
}

void SetFinished(Edit& _edit, bool _isFinished) noexcept
{
  // Both are written out: a removed key would lose to a device that wrote "finished" while apart.
  _edit.Put(KeyOf(EntryKind::Finished), {static_cast<std::uint8_t>(_isFinished ? 1 : 0)});
}

bool IsFinished(const MergeDocument& _body) noexcept
{
  const std::vector<Merge::ValueView> values = _body.ValuesAt(KeyOf(EntryKind::Finished));
  return !values.empty() && std::ranges::all_of(values, [](Merge::ValueView _value) { return _value.size() == 1 && _value.front() == 1; });
}

} // namespace Neuron::WorkspaceCore
