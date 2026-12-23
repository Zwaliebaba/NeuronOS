// Views/SigningText.cpp
#include "pch.h"
#include "Views/SigningText.h"

#include "Encoding/Approval.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"

#include <algorithm>
#include <format>
#include <string_view>
#include <variant>

namespace Neuron::Views
{
namespace
{

template <class... Fns> struct Overloaded : Fns...
{
  using Fns::operator()...;
};

[[nodiscard]] std::string WithNumber(std::string _words, const Crypto::Hash256& _name) noexcept
{
  return std::format("{}\n{}", std::move(_words), LongWords(_name));
}

[[nodiscard]] std::string DeviceInFull(const ShownWorkspace& _workspace, const Crypto::Hash256& _device) noexcept
{
  std::string words = DeviceWords(_workspace, _device);
  if (const ShownDevice* device = FindDevice(_workspace, _device); device != nullptr && device->isThisDevice)
  {
    words += " (this device)";
  }
  return WithNumber(std::move(words), _device);
}

[[nodiscard]] std::string TaskInFull(const ShownWorkspace& _workspace, const Crypto::Hash256& _task) noexcept
{
  const ShownTask* task = FindTask(_workspace, _task);
  return WithNumber(task != nullptr ? std::format("“{}”", TaskWords(*task)) : "A task that is not in your workspace", _task);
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
  return {.label = "Signed with", .text = std::format("Your root key {}", LongWords(_rootKey))};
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
  return std::format("Number {} of what it signed", _link.number);
}

/// What becomes of the work a device did while it was suspended.
[[nodiscard]] std::string AcceptedWords(
  const std::variant<Encoding::AcceptNothing, Encoding::AcceptEverything, Encoding::AcceptUpTo>& _accepted) noexcept
{
  return std::visit(Overloaded{[](const Encoding::AcceptNothing&) -> std::string { return "Nothing of it counts"; },
                               [](const Encoding::AcceptEverything&) -> std::string { return "All of it counts"; },
                               [](const Encoding::AcceptUpTo& _upTo)
                               { return std::format("It counts up to number {} of what it signed", _upTo.last.number); }},
                    _accepted);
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
  const bool isSaid = std::visit(
    Overloaded{
      [&](const Encoding::AddDevice& _added)
      {
        text.title = "Add a device to your identity?";
        text.lines = {{.label = "Role", .text = RoleWords(_added)},
                      {.label = "Someone sits at it", .text = _added.isInteractive ? "Yes: it may give approvals and publish apps" : "No"}};
        text.approveLabel = "Add it";
        // Compare it with what the new device shows: nothing else says which machine this is.
        return AddKeyLine(text, "Its key", _added.signingKeys);
      },
      [&](const Encoding::LiftSuspension& _lift)
      {
        text.title = "End the suspension of a device?";
        text.lines = {{.label = "Device", .text = DeviceInFull(_workspace, _lift.device)},
                      {.label = "Work it did meanwhile", .text = AcceptedWords(_lift.accepted)}};
        text.approveLabel = "End the suspension";
        return true;
      },
      [&](const Encoding::RemoveDevice& _remove)
      {
        text.title = "Remove a device for good?";
        text.lines = {{.label = "Device", .text = DeviceInFull(_workspace, _remove.device)},
                      {.label = "What it signed counts", .text = std::format("Up to {}", LinkWords(_remove.cut))},
                      {.label = "What it decided",
                       .text = _remove.heir ? std::format("Is decided from now on by {}", DeviceInFull(_workspace, _remove.heir->device))
                                            : std::string("Is frozen until you name a device that takes over")}};
        if (!_remove.keeps.empty())
        {
          text.lines.push_back({.label = "Suspensions it gave", .text = std::format("{} of them stay", _remove.keeps.size())});
        }
        text.approveLabel = "Remove it";
        return true;
      },
      [&](const Encoding::NameHeir& _named)
      {
        text.title = "Let a device take over from a removed one?";
        text.lines = {{.label = "Removed device", .text = DeviceInFull(_workspace, _named.removedDevice)},
                      {.label = "Taken over by", .text = DeviceInFull(_workspace, _named.heir.device)},
                      {.label = "From", .text = LinkWords(_named.heir.start)}};
        text.approveLabel = "Let it take over";
        return true;
      },
      [&](const Encoding::ReplaceRootKey& _replace)
      {
        text.title = "Replace one of your root keys?";
        text.lines = {{.label = "This key stops counting", .text = LongWords(_replace.removedKey)},
                      {.label = "What it approved", .text = "Ends with it"}};
        text.approveLabel = "Replace it";
        return AddKeyLine(text, "This key counts from now on", _replace.addedKey);
      },
      [&](const Encoding::LowerTimeFloor& _lower)
      {
        text.title = "Accept an earlier time?";
        text.lines = {{.label = "Times count from", .text = TimeWords(_lower.timeNanoseconds)}};
        text.approveLabel = "Accept it";
        return true;
      },
      [&](const Encoding::AcceptHeldWork& _accept)
      {
        text.title = "Accept work that was held for review?";
        text.lines = {{.label = "Device", .text = DeviceInFull(_workspace, _accept.device)},
                      {.label = "Its work counts", .text = std::format("Up to {}", LinkWords(_accept.last))}};
        text.approveLabel = "Accept it";
        return true;
      },
      // An identity's first event, a suspension, the switch to new root keys, the accepted algorithms and the recovery key
      // are not asked for on a screen yet, so a request for one is no request of yours.
      [](const auto&) { return false; }},
    event->body);
  if (!isSaid)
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
  std::visit(Overloaded{[&](const Encoding::AllowHosting& _allow)
                        {
                          text.title = "Let a node work on a sensitive task?";
                          text.lines.push_back({.label = "Node", .text = DeviceInFull(_workspace, _allow.host)});
                          for (const Crypto::Hash256& object : _allow.objects)
                          {
                            text.lines.push_back({.label = "It may run and read", .text = ObjectInFull(_workspace, object)});
                          }
                          text.lines.push_back({.label = "Until", .text = TimeWords(_allow.expiresAtNanoseconds)});
                          text.approveLabel = "Allow it";
                        },
                        [&](const Encoding::MarkNotSensitive&)
                        {
                          text.title = "Mark a task as not sensitive?";
                          text.lines.push_back({.label = "This means",
                                                .text = "Your nodes may work on everything the task holds, and ever held, without "
                                                        "asking you, until you mark it sensitive again."});
                          text.approveLabel = "Mark it not sensitive";
                        }},
             approval->body);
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
