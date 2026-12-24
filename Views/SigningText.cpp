// Views/SigningText.cpp
#include "pch.h"
#include "Views/SigningText.h"

#include "Encoding/Approval.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"

#include <algorithm>
#include <string_view>
#include <variant>

namespace Neuron::Views
{
namespace
{

[[nodiscard]] std::string WithNumber(std::string_view _words, const Crypto::Hash256& _name) noexcept
{
  return Filled("{}\n{}", {_words, LongWords(_name)});
}

[[nodiscard]] std::string DeviceInFull(const ShownWorkspace& _workspace, const Crypto::Hash256& _device) noexcept
{
  std::string words = DeviceWords(_workspace, _device);
  if (const ShownDevice* device = FindDevice(_workspace, _device); device != nullptr && device->isThisDevice)
  {
    words += " (this device)";
  }
  return WithNumber(words, _device);
}

[[nodiscard]] std::string TaskInFull(const ShownWorkspace& _workspace, const Crypto::Hash256& _task) noexcept
{
  const ShownTask* task = FindTask(_workspace, _task);
  return WithNumber(task != nullptr ? Filled("“{}”", {TaskWords(*task)}) : "A task that is not in your workspace", _task);
}

[[nodiscard]] std::string ObjectInFull(const ShownWorkspace& _workspace, const Crypto::Hash256& _object) noexcept
{
  for (const ShownTask& task : _workspace.tasks)
  {
    if (const auto found = std::ranges::find(task.objects, _object, &ShownObject::object); found != task.objects.end())
    {
      return WithNumber(ObjectWords(_workspace, *found), _object);
    }
  }
  std::string names = NamesOf(_workspace, _object);
  return WithNumber(names.empty() ? "An object that is not in your workspace" : std::move(names), _object);
}

[[nodiscard]] QuestionLine KeyLine(const Crypto::Hash256& _rootKey) noexcept
{
  return {.label = "Signed with", .text = Filled("Your root key {}", {LongWords(_rootKey)})};
}

[[nodiscard]] bool AddKeyLine(QuestionText& _text, std::string_view _label, const Encoding::KeyGroup& _keys) noexcept
{
  const auto name = Encoding::NameOf(_keys);
  if (name)
  {
    _text.lines.push_back({.label = std::string(_label), .text = LongWords(*name)});
  }
  return name.has_value();
}

[[nodiscard]] std::string LinkWords(const Encoding::ItemLink& _link) noexcept
{
  return Filled("Number {} of what it signed", {std::to_string(_link.number)});
}

/// What becomes of the work a device did while it was suspended.
[[nodiscard]] std::string
AcceptedWords(const std::variant<Encoding::AcceptNothing, Encoding::AcceptEverything, Encoding::AcceptUpTo>& _accepted) noexcept
{
  if (const auto* upTo = std::get_if<Encoding::AcceptUpTo>(&_accepted))
  {
    return Filled("It counts up to number {} of what it signed", {std::to_string(upTo->last.number)});
  }
  return std::holds_alternative<Encoding::AcceptEverything>(_accepted) ? "All of it counts" : "Nothing of it counts";
}

[[nodiscard]] std::string RoleWords(const Encoding::AddDevice& _added) noexcept
{
  switch (_added.role)
  {
  case Encoding::DeviceRole::Cache:
    return "A device that keeps a part of your work";
  case Encoding::DeviceRole::Node:
    return _added.nodePlace == Encoding::NodePlace::Rented ? "A node on a rented machine" : "A node on your premises";
  case Encoding::DeviceRole::Home:
    break;
  }
  return "A device that keeps all your work";
}

/// Puts what an event does into the question. False if it is an event that is not asked for on a screen yet: an identity's
/// first one, a suspension, the switch to new root keys, the accepted algorithms and the recovery key.
[[nodiscard]] bool SayEvent(QuestionText& _text, const Encoding::KeyEvent& _event, const ShownWorkspace& _workspace) noexcept
{
  if (const auto* added = std::get_if<Encoding::AddDevice>(&_event.body))
  {
    _text.title = "Add a device to your identity?";
    _text.lines = {{.label = "Role", .text = RoleWords(*added)},
                   {.label = "Someone sits at it", .text = added->isInteractive ? "Yes: it may give approvals and publish apps" : "No"}};
    _text.approveLabel = "Add it";
    // Compare it with what the new device shows: nothing else says which machine this is.
    return AddKeyLine(_text, "Its key", added->signingKeys);
  }
  if (const auto* lift = std::get_if<Encoding::LiftSuspension>(&_event.body))
  {
    _text.title = "End the suspension of a device?";
    _text.lines = {{.label = "Device", .text = DeviceInFull(_workspace, lift->device)},
                   {.label = "Work it did meanwhile", .text = AcceptedWords(lift->accepted)}};
    _text.approveLabel = "End the suspension";
    return true;
  }
  if (const auto* remove = std::get_if<Encoding::RemoveDevice>(&_event.body))
  {
    _text.title = "Remove a device for good?";
    _text.lines = {{.label = "Device", .text = DeviceInFull(_workspace, remove->device)},
                   {.label = "What it signed counts", .text = Filled("Up to {}", {LinkWords(remove->cut)})},
                   {.label = "What it decided",
                    .text = remove->heir ? Filled("Is decided from now on by {}", {DeviceInFull(_workspace, remove->heir->device)})
                                         : std::string("Is frozen until you name a device that takes over")}};
    if (!remove->keeps.empty())
    {
      _text.lines.push_back({.label = "Suspensions it gave", .text = Filled("{} of them stay", {std::to_string(remove->keeps.size())})});
    }
    _text.approveLabel = "Remove it";
    return true;
  }
  if (const auto* named = std::get_if<Encoding::NameHeir>(&_event.body))
  {
    _text.title = "Let a device take over from a removed one?";
    _text.lines = {{.label = "Removed device", .text = DeviceInFull(_workspace, named->removedDevice)},
                   {.label = "Taken over by", .text = DeviceInFull(_workspace, named->heir.device)},
                   {.label = "From", .text = LinkWords(named->heir.start)}};
    _text.approveLabel = "Let it take over";
    return true;
  }
  if (const auto* replace = std::get_if<Encoding::ReplaceRootKey>(&_event.body))
  {
    _text.title = "Replace one of your root keys?";
    _text.lines = {{.label = "This key stops counting", .text = LongWords(replace->removedKey)},
                   {.label = "What it approved", .text = "Ends with it"}};
    _text.approveLabel = "Replace it";
    return AddKeyLine(_text, "This key counts from now on", replace->addedKey);
  }
  if (const auto* lower = std::get_if<Encoding::LowerTimeFloor>(&_event.body))
  {
    _text.title = "Accept an earlier time?";
    _text.lines = {{.label = "Times count from", .text = TimeWords(lower->timeNanoseconds)}};
    _text.approveLabel = "Accept it";
    return true;
  }
  if (const auto* accept = std::get_if<Encoding::AcceptHeldWork>(&_event.body))
  {
    _text.title = "Accept work that was held for review?";
    _text.lines = {{.label = "Device", .text = DeviceInFull(_workspace, accept->device)},
                   {.label = "Its work counts", .text = Filled("Up to {}", {LinkWords(accept->last)})}};
    _text.approveLabel = "Accept it";
    return true;
  }
  return false;
}

} // namespace

std::optional<QuestionText> TextOfKeyEvent(std::span<const std::uint8_t> _event, const Crypto::Hash256& _rootKey,
                                           const ShownWorkspace& _workspace) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event);
  if (!event)
  {
    return std::nullopt;
  }
  QuestionText text;
  text.isSigned = true;
  if (!SayEvent(text, *event, _workspace))
  {
    return std::nullopt;
  }
  text.lines.push_back(KeyLine(_rootKey));
  return text;
}

std::optional<QuestionText> TextOfApproval(std::span<const std::uint8_t> _approval, const ShownWorkspace& _workspace) noexcept
{
  const auto approval = Encoding::ReadApproval(_approval);
  if (!approval)
  {
    return std::nullopt;
  }
  QuestionText text;
  text.isSigned = true;
  text.lines.push_back({.label = "Task", .text = TaskInFull(_workspace, approval->task)});
  if (const auto* allow = std::get_if<Encoding::AllowHosting>(&approval->body))
  {
    text.title = "Let a node work on a sensitive task?";
    text.lines.push_back({.label = "Node", .text = DeviceInFull(_workspace, allow->host)});
    for (const Crypto::Hash256& object : allow->objects)
    {
      text.lines.push_back({.label = "It may run and read", .text = ObjectInFull(_workspace, object)});
    }
    text.lines.push_back({.label = "Until", .text = TimeWords(allow->expiresAtNanoseconds)});
    text.approveLabel = "Allow it";
  }
  else if (std::holds_alternative<Encoding::MarkNotSensitive>(approval->body))
  {
    text.title = "Mark a task as not sensitive?";
    text.lines.push_back({.label = "This means",
                          .text = "Your nodes may work on everything the task holds, and ever held, without "
                                  "asking you, until you mark it sensitive again."});
    text.approveLabel = "Mark it not sensitive";
  }
  else
  {
    return std::nullopt; // nothing is asked for that can't be said
  }
  text.lines.push_back(KeyLine(approval->approvedBy));
  return text;
}

QuestionText TextOfSuspension(const Encoding::AskSuspend& _request, const ShownWorkspace& _workspace) noexcept
{
  return {.title = "Suspend a device?",
          .lines = {{.label = "Device", .text = DeviceInFull(_workspace, _request.device)},
                    {.label = "This means",
                     .text = "Your other devices stop syncing with it, and what it does from now on is held for review. Only a root "
                             "key ends a suspension."}},
          .approveLabel = "Suspend it",
          .isSigned = false};
}

QuestionText TextOfStop(const Encoding::StopHosting& _request, const ShownWorkspace& _workspace) noexcept
{
  return {.title = "Stop a device from running an object?",
          .lines = {{.label = "Object", .text = ObjectInFull(_workspace, _request.object)},
                    {.label = "Device", .text = DeviceInFull(_workspace, _request.host)},
                    {.label = "This means",
                     .text = "If you approved it together with other objects, the device stops running those too. To let it run them "
                             "again takes a new approval."}},
          .approveLabel = "Stop it",
          .isSigned = false};
}

QuestionText TextOfMarking(const Encoding::MarkSensitive& _request, const ShownWorkspace& _workspace) noexcept
{
  return {.title = "Mark a task as sensitive?",
          .lines = {{.label = "Task", .text = TaskInFull(_workspace, _request.task)},
                    {.label = "This means",
                     .text = "Nodes stop working on it unless you approve each one. What a node has read already, it has read."}},
          .approveLabel = "Mark it sensitive",
          .isSigned = false};
}

} // namespace Neuron::Views
