// Views/SigningText.cpp
#include "pch.h"
#include "Views/SigningText.h"

#include "Encoding/Approval.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Views/NameWords.h"

#include <algorithm>
#include <string_view>
#include <utility>
#include <variant>

namespace Neuron::Views
{
namespace
{

/// What goes on one page at most, so that a long name can be read whole, page after page.
constexpr std::size_t LINE_LETTER_COUNT_MAX = 250;
constexpr std::size_t WARNING_COUNT_MAX = 3;

/// A thing that a question is about, or another one of its kind.
struct Known
{
  Crypto::Hash256 thing{};
  std::vector<std::string> names; // as they were given
};

/// How the things of one kind are spoken of.
struct KindOfThing
{
  std::string_view one;     // "device"
  std::string_view nameIs;  // "is called"
  std::string_view unnamed; // "No name"
};
constexpr KindOfThing DEVICES{.one = "device", .nameIs = "is called", .unnamed = "A device without a name"};
constexpr KindOfThing TASKS{.one = "task", .nameIs = "says", .unnamed = "A task without a goal"};
constexpr KindOfThing OBJECTS{.one = "object", .nameIs = "is called", .unnamed = "An object without a name"};

[[nodiscard]] std::string Quoted(std::string_view _name) noexcept
{
  return Filled("“{}”", {Unmistakable(_name)});
}

/// Enough of a name to know which one is meant, where the thing's number stands beside it.
[[nodiscard]] std::string QuotedStart(std::string_view _name) noexcept
{
  std::string_view start = _name.substr(0, PageOf(_name, 60));
  if (start.size() == _name.size())
  {
    return Quoted(_name);
  }
  if (start.ends_with(' '))
  {
    start.remove_suffix(1);
  }
  return Quoted(start) + " and more";
}

void AddWarning(QuestionText& _text, std::string _words) noexcept
{
  _text.lines.push_back({.label = "Look twice", .text = std::move(_words), .isWarning = true});
}

/// Says a thing with all its names, what it is and its number, and then which others have a name that looks like one of
/// its own. `_others` may hold the thing itself, which is passed over.
void AddThing(QuestionText& _text, std::string_view _label, const Known& _thing, std::string_view _what, const KindOfThing& _kind,
              const std::vector<Known>& _others) noexcept
{
  std::string words;
  for (const std::string& name : _thing.names)
  {
    words += Filled("{}{}", {words.empty() ? "" : ", ", Quoted(name)});
  }
  if (words.empty())
  {
    words = _kind.unnamed;
  }
  std::string_view left = words;
  std::string_view label = _label;
  for (std::size_t page = PageOf(left, LINE_LETTER_COUNT_MAX); page < left.size(); page = PageOf(left, LINE_LETTER_COUNT_MAX))
  {
    _text.lines.push_back({.label = std::string(label), .text = std::string(left.substr(0, page))});
    left.remove_prefix(page);
    label = "It goes on";
  }
  _text.lines.push_back({.label = std::string(label), .text = Filled("{}\n{}\n{}", {left, _what, LongWords(_thing.thing)})});

  if (std::ranges::any_of(_thing.names, MixesAlphabets))
  {
    AddWarning(_text, "A word in this name has letters of two alphabets.");
  }
  std::size_t alikeCount = 0;
  for (const Known& other : _others)
  {
    if (other.thing == _thing.thing)
    {
      continue;
    }
    const auto isLike = [&_thing](const std::string& _name)
    {
      const std::string trace = TraceOf(_name);
      return std::ranges::any_of(_thing.names,
                                 [&](const std::string& _own) { return _own == _name || (!trace.empty() && TraceOf(_own) == trace); });
    };
    const auto alike = std::ranges::find_if(other.names, isLike);
    if (alike == other.names.end())
    {
      continue;
    }
    if (++alikeCount > WARNING_COUNT_MAX)
    {
      continue;
    }
    const bool isSame = std::ranges::contains(_thing.names, *alike);
    AddWarning(_text, Filled(isSame ? "Another {} of yours {} the same: {}, {}" : "This is not the {} of yours that {} {}, {}",
                             {_kind.one, _kind.nameIs, QuotedStart(*alike), ShortWords(other.thing)}));
  }
  if (alikeCount > WARNING_COUNT_MAX)
  {
    AddWarning(_text, Filled("{} more have a name that looks like it.", {std::to_string(alikeCount - WARNING_COUNT_MAX)}));
  }
}

/// The things that names lead to: the devices, or everything else.
[[nodiscard]] std::vector<Known> NamedThings(const ShownWorkspace& _workspace, bool _areDevices) noexcept
{
  std::vector<Known> things;
  for (const ShownName& name : _workspace.names)
  {
    for (const Crypto::Hash256& target : name.targets)
    {
      if ((FindDevice(_workspace, target) != nullptr) != _areDevices)
      {
        continue;
      }
      const auto found = std::ranges::find(things, target, &Known::thing);
      Known& thing = found != things.end() ? *found : things.emplace_back(Known{.thing = target, .names = {}});
      thing.names.push_back(name.name);
    }
  }
  return things;
}

[[nodiscard]] Known KnownAs(const ShownWorkspace& _workspace, const Crypto::Hash256& _thing) noexcept
{
  Known known{.thing = _thing, .names = {}};
  for (const ShownName& name : _workspace.names)
  {
    if (std::ranges::contains(name.targets, _thing))
    {
      known.names.push_back(name.name);
    }
  }
  return known;
}

[[nodiscard]] std::string_view RoleWords(Encoding::DeviceRole _role) noexcept
{
  switch (_role)
  {
  case Encoding::DeviceRole::Cache:
    return "Device that keeps a part of your work";
  case Encoding::DeviceRole::Node:
    return "Node";
  case Encoding::DeviceRole::Home:
    break;
  }
  return "Device that keeps all your work";
}

void AddDevice(QuestionText& _text, std::string_view _label, const Crypto::Hash256& _device, const ShownWorkspace& _workspace) noexcept
{
  const ShownDevice* device = FindDevice(_workspace, _device);
  const std::string what = device == nullptr ? std::string("Not one of the devices you know")
                                             : Filled("{}{}{}", {RoleWords(device->role), device->isThisDevice ? ", this one" : "",
                                                                 device->isRemoved     ? ", removed"
                                                                 : device->isSuspended ? ", suspended"
                                                                                       : ""});
  AddThing(_text, _label, KnownAs(_workspace, _device), what, DEVICES, NamedThings(_workspace, true));
}

void AddTask(QuestionText& _text, const Crypto::Hash256& _task, const ShownWorkspace& _workspace) noexcept
{
  Known known{.thing = _task, .names = {}};
  std::vector<Known> others;
  for (const ShownTask& task : _workspace.tasks)
  {
    others.push_back({.thing = task.task, .names = task.goals});
    if (task.task == _task)
    {
      known.names = task.goals;
    }
  }
  const std::string_view what = FindTask(_workspace, _task) == nullptr ? "New: not in your workspace"
                                : known.names.size() > 1               ? "Task, with goals that your devices wrote apart"
                                                                       : "Task in your workspace";
  AddThing(_text, "Task", known, what, TASKS, others);
}

void AddObject(QuestionText& _text, std::string_view _label, const Crypto::Hash256& _object, const ShownWorkspace& _workspace) noexcept
{
  // What it is and where it belongs. Nothing here knows since when: a change carries no time that can be believed.
  std::string what = "New: in no task of yours";
  for (const ShownTask& task : _workspace.tasks)
  {
    if (const auto found = std::ranges::find(task.objects, _object, &ShownObject::object); found != task.objects.end())
    {
      what = Filled("{} in {}", {KindWords(*found), task.goals.empty() ? Filled("a task without a goal, {}", {ShortWords(task.task)})
                                                                       : QuotedStart(task.goals.front())});
      break;
    }
  }
  AddThing(_text, _label, KnownAs(_workspace, _object), what, OBJECTS, NamedThings(_workspace, false));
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

/// What the person at a device may do there (BrokerCore/Authority.cpp).
[[nodiscard]] std::string SittingWords(const Encoding::AddDevice& _added) noexcept
{
  if (!_added.isInteractive)
  {
    return "No";
  }
  return _added.role == Encoding::DeviceRole::Home ? "Yes: it may give approvals and publish apps"
                                                   : "Yes: it may suspend your other devices and begin to add one. It gives no approvals";
}

/// Puts what an event does into the question. False if it is an event that is not asked for on a screen yet: an identity's
/// first one, a suspension, the switch to new root keys, the accepted algorithms and the recovery key.
[[nodiscard]] bool SayEvent(QuestionText& _text, const Encoding::KeyEvent& _event, const ShownWorkspace& _workspace) noexcept
{
  if (const auto* added = std::get_if<Encoding::AddDevice>(&_event.body))
  {
    _text.title = "Add a device to your identity?";
    _text.lines = {{.label = "Role", .text = RoleWords(*added)}, {.label = "Someone sits at it", .text = SittingWords(*added)}};
    _text.approveLabel = "Add it";
    // Which machine this is was settled by the code that was typed. The key is what the signature is for.
    return AddKeyLine(_text, "Its key", added->signingKeys);
  }
  if (const auto* lift = std::get_if<Encoding::LiftSuspension>(&_event.body))
  {
    _text.title = "End the suspension of a device?";
    AddDevice(_text, "Device", lift->device, _workspace);
    _text.lines.push_back({.label = "Work it did meanwhile", .text = AcceptedWords(lift->accepted)});
    _text.approveLabel = "End the suspension";
    return true;
  }
  if (const auto* remove = std::get_if<Encoding::RemoveDevice>(&_event.body))
  {
    _text.title = "Remove a device for good?";
    AddDevice(_text, "Device", remove->device, _workspace);
    _text.lines.push_back({.label = "What it signed counts", .text = Filled("Up to {}", {LinkWords(remove->cut)})});
    if (remove->heir)
    {
      AddDevice(_text, "What it decided is decided from now on by", remove->heir->device, _workspace);
    }
    else
    {
      _text.lines.push_back({.label = "What it decided", .text = "Is frozen until you name a device that takes over"});
    }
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
    AddDevice(_text, "Removed device", named->removedDevice, _workspace);
    AddDevice(_text, "Taken over by", named->heir.device, _workspace);
    _text.lines.push_back({.label = "From", .text = LinkWords(named->heir.start)});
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
    AddDevice(_text, "Device", accept->device, _workspace);
    _text.lines.push_back({.label = "Its work counts", .text = Filled("Up to {}", {LinkWords(accept->last)})});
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
  AddTask(text, approval->task, _workspace);
  if (const auto* allow = std::get_if<Encoding::AllowHosting>(&approval->body))
  {
    text.title = "Let a node work on a sensitive task?";
    AddDevice(text, "Node", allow->host, _workspace);
    for (const Crypto::Hash256& object : allow->objects)
    {
      AddObject(text, "It may run and read", object, _workspace);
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
  QuestionText text{.title = "Suspend a device?", .lines = {}, .approveLabel = "Suspend it", .isSigned = false};
  AddDevice(text, "Device", _request.device, _workspace);
  text.lines.push_back({.label = "This means",
                        .text = "Your other devices stop syncing with it, and what it does from now on is held for review. Only a root "
                                "key ends a suspension."});
  return text;
}

QuestionText TextOfStop(const Encoding::StopHosting& _request, const ShownWorkspace& _workspace) noexcept
{
  QuestionText text{.title = "Stop a device from running an object?", .lines = {}, .approveLabel = "Stop it", .isSigned = false};
  AddObject(text, "Object", _request.object, _workspace);
  AddDevice(text, "Device", _request.host, _workspace);
  text.lines.push_back({.label = "This means",
                        .text = "If you approved it together with other objects, the device stops running those too. To let it run them "
                                "again takes a new approval."});
  return text;
}

QuestionText TextOfContinuing(const Encoding::RecoveryState& _restore) noexcept
{
  using Encoding::BackupVerdict;
  QuestionText text{.title = "Go on from the backup as it is?", .lines = {}, .approveLabel = "Go on", .isSigned = false};
  std::string found;
  switch (_restore.verdict)
  {
  case BackupVerdict::NotYet:
    found = "It is still being read. What is not on this device yet is missing for good if you go on now. That can be a removal or a "
            "suspension too, and then that device counts again.";
    break;
  case BackupVerdict::Verified:
    found = "It is whole, and the latest there is.";
    break;
  case BackupVerdict::Stale:
    found = "It is not the latest one. A later backup was made, and what is only in that one is missing. That can be a removal or a "
            "suspension too, and then that device counts again.";
    break;
  case BackupVerdict::Incomplete:
    found = "A part of it is gone or damaged. You may lack work, and also a removal or a suspension that was only in that part. Then "
            "that device counts again.";
    break;
  case BackupVerdict::Unknown:
    found = "Whether it is the latest can’t be told. A later one may have been made, and then what is only in that one is missing. "
            "That can be a removal or a suspension too, and then that device counts again.";
    break;
  }
  text.lines.push_back({.label = "What was found", .text = std::move(found), .isWarning = _restore.verdict != BackupVerdict::Verified});
  for (const Crypto::Hash256& device : _restore.suspended)
  {
    text.lines.push_back({.label = "Look twice",
                          .text = Filled("Device {} was suspended, and what it backed up after that is left out. If you didn’t suspend it, "
                                         "someone else may have.",
                                         {LongWords(device)}),
                          .isWarning = true});
  }
  text.lines.push_back({.label = "This means",
                        .text = "This device writes and decides again, from what is on it now. That can’t be taken back here. The storage "
                                "node keeps what it has."});
  return text;
}

QuestionText TextOfOpeningRecoveryKey(const Crypto::Hash256& _rootKey) noexcept
{
  return {.title = "Open the recovery key?",
          .lines = {{.label = "With root key", .text = LongWords(_rootKey)},
                    {.label = "This means",
                     .text = "For an hour at most, this device can open everything that was encrypted for your devices, the lost ones "
                             "too. It keeps the keys of what it opens."},
                    {.label = "Look twice",
                     .text = "Do it only at a device that is in your hands. You need it after losing devices, and to lock it for another "
                             "root key.",
                     .isWarning = true}},
          .approveLabel = "Open it",
          .isSigned = true};
}

QuestionText TextOfLockingRecoveryKey(const Crypto::Hash256& _rootKey, const ShownWorkspace& _workspace) noexcept
{
  QuestionText text{.title = "Lock the recovery key for this root key?",
                    .lines = {{.label = "Root key", .text = LongWords(_rootKey)},
                              {.label = "This means", .text = "After you lost every device, this root key can open your work again."}},
                    .approveLabel = "Lock it",
                    .isSigned = true};
  const std::vector<Encoding::ShownLock> locks =
    _workspace.recoveryKey ? _workspace.recoveryKey->locks : std::vector<Encoding::ShownLock>{};
  const auto isOwn = [&](const Encoding::ShownLock& _lock) { return !_lock.ofDevice; };
  if (std::ranges::any_of(locks, [&](const Encoding::ShownLock& _lock) { return isOwn(_lock) && _lock.rootKey == _rootKey; }))
  {
    text.lines.push_back({.label = "The lock it has here", .text = "Is replaced by the new one."});
  }
  if (std::ranges::any_of(locks, [&](const Encoding::ShownLock& _lock) { return isOwn(_lock) && !_lock.isOfRootKey; }))
  {
    text.lines.push_back({.label = "Locks of keys that are no root keys any more", .text = "Are left out from now on."});
  }
  return text;
}

QuestionText TextOfForgetting(const Encoding::AskForgetNode& _request, const ShownWorkspace& _workspace) noexcept
{
  QuestionText text{.title = "Stop using a storage node?", .lines = {}, .approveLabel = "Stop using it", .isSigned = false};
  const std::vector<ShownNode> nodes = _workspace.backup ? _workspace.backup->nodes : std::vector<ShownNode>{};
  const auto node = std::ranges::find(nodes, _request.node, &ShownNode::node);
  text.lines.push_back({.label = "Storage node", .text = LongWords(_request.node)});
  if (node == nodes.end())
  {
    text.lines.push_back({.label = "Look twice", .text = "This device no longer has it on its list.", .isWarning = true});
    return text;
  }
  text.lines.push_back({.label = "At", .text = AddressWords(node->address)});
  text.lines.push_back({.label = "This means",
                        .text = node->role == Encoding::NodeRole::Backup
                                  ? "This device makes no backup until you give it another node. If you lose your devices, what "
                                    "you do from now on is lost with them."
                                  : "After a loss it can’t be told whether the backup you come back from is the latest one."});
  text.lines.push_back({.label = "What it holds", .text = "Stays there, encrypted. Whoever runs the node can erase it, and you can’t."});
  return text;
}

QuestionText TextOfStopServing(const Encoding::AskStopServing& _request, const ShownMachine& _machine) noexcept
{
  QuestionText text{.title = "Stop serving this machine?", .lines = {}, .approveLabel = "Stop serving it", .isSigned = false};
  text.lines.push_back({.label = "Machine", .text = LongWords(_request.machine)});
  const auto served = std::ranges::find(_machine.served, _request.machine, &ShownServed::machine);
  if (served != _machine.served.end())
  {
    text.lines.push_back({.label = "Of identity", .text = LongWords(served->identity)});
  }
  text.lines.push_back({.label = "This means", .text = "It can send no backup here any more, and can’t read back what it sent."});
  text.lines.push_back({.label = "What it stored", .text = "Stays here."});
  return text;
}

QuestionText TextOfMarking(const Encoding::MarkSensitive& _request, const ShownWorkspace& _workspace) noexcept
{
  QuestionText text{.title = "Mark a task as sensitive?", .lines = {}, .approveLabel = "Mark it sensitive", .isSigned = false};
  AddTask(text, _request.task, _workspace);
  text.lines.push_back(
    {.label = "This means", .text = "Nodes stop working on it unless you approve each one. What a node has read already, it has read."});
  return text;
}

} // namespace Neuron::Views
