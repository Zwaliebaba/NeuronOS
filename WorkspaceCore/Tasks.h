// WorkspaceCore/Tasks.h
//
// The tasks of the workspace, and what the body of one holds (Design/Workspace.md, "Tasks, not apps"; ADR-087).
//
// A task is two objects. The one that is its name was made by its deciding device and never changes that; what may
// only be decided in one place is decided for it by that device's broker (ADR-086). The other is its body, a merge
// object that every device you own edits: the goal, what it owns, what it refers to, the apps. The workspace lists
// the first and leads to the second.
//
// Nothing in a body grants or protects anything. Which task owns an object is in the object's creation, and whether a
// task is sensitive comes from approvals; the body lists objects so that a person can be shown them.
#pragma once

#include "Crypto/Hash256.h"
#include "WorkspaceCore/MergeDocument.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::WorkspaceCore
{

inline constexpr std::size_t GOAL_BYTES_MAX = 4096;

struct ListedTask
{
  Crypto::Hash256 task{};
  std::vector<Crypto::Hash256> bodies; // one, unless two devices gave it a body while apart; in ascending order

  bool operator==(const ListedTask&) const = default;
};

struct Reference
{
  Crypto::Hash256 object{};
  std::vector<Crypto::Hash256> owners; // the task it is said to belong to, in which it opens; as a rule one

  bool operator==(const Reference&) const = default;
};

// ── The workspace ──

/// False, with nothing added to the edit, when either name is zeros.
[[nodiscard]] bool ListTask(Edit& _edit, const Crypto::Hash256& _task, const Crypto::Hash256& _body) noexcept;
/// Takes a task out of the workspace's list. The task and everything it owns stay as they are.
void UnlistTask(Edit& _edit, const Crypto::Hash256& _task) noexcept;
[[nodiscard]] std::vector<ListedTask> TasksIn(const MergeDocument& _workspace) noexcept;

// ── The body of a task ──

/// False, with nothing added to the edit, when the goal is empty, longer than `GOAL_BYTES_MAX` or not plain text.
[[nodiscard]] bool SetGoal(Edit& _edit, std::string_view _goal) noexcept;
/// The goal in your words: none, one, or each of those that were written apart, for a person to choose from.
[[nodiscard]] std::vector<std::string> GoalsOf(const MergeDocument& _body) noexcept;

void AddOwnedObject(Edit& _edit, const Crypto::Hash256& _object) noexcept;
[[nodiscard]] std::vector<Crypto::Hash256> OwnedObjectsOf(const MergeDocument& _body) noexcept;

/// Refers to an object of another task. The object stays that task's, with that task's sensitivity.
void AddReference(Edit& _edit, const Crypto::Hash256& _object, const Crypto::Hash256& _owner) noexcept;
void RemoveReference(Edit& _edit, const Crypto::Hash256& _object) noexcept;
[[nodiscard]] std::vector<Reference> ReferencesOf(const MergeDocument& _body) noexcept;

/// The apps used in the task, by their app objects.
void AddApp(Edit& _edit, const Crypto::Hash256& _app) noexcept;
void RemoveApp(Edit& _edit, const Crypto::Hash256& _app) noexcept;
[[nodiscard]] std::vector<Crypto::Hash256> AppsOf(const MergeDocument& _body) noexcept;

void SetFinished(Edit& _edit, bool _isFinished) noexcept;
/// Whether every device that said so said finished. One that opened it again while apart keeps it unfinished, and so
/// keeps its objects on every home and cache device.
[[nodiscard]] bool IsFinished(const MergeDocument& _body) noexcept;

} // namespace Neuron::WorkspaceCore
