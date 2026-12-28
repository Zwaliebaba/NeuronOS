// Views/SigningText.cpp
#include "pch.h"
#include "Views/SigningText.h"

#include "Encoding/Approval.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/KeyEvent.h"
#include "Encoding/Keys.h"
#include "Encoding/RecoveryNumbers.h"
#include "Views/NameWords.h"
#include "Views/WhatStops.h"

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
  std::string_view whose = "of yours";
};
constexpr KindOfThing DEVICES{.one = "device", .nameIs = "is called", .unnamed = "A device without a name"};
constexpr KindOfThing TASKS{.one = "task", .nameIs = "says", .unnamed = "A task without a goal"};
constexpr KindOfThing APPS{.one = "app", .nameIs = "calls itself", .unnamed = "An app without a name"};
constexpr KindOfThing PUBLISHERS{
  .one = "publisher", .nameIs = "calls itself", .unnamed = "A publisher without a name", .whose = "you know"};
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
    AddWarning(_text, Filled(isSame ? "Another {} {} {} the same: {}, {}" : "This is not the {} {} that {} {}, {}",
                             {_kind.one, _kind.whose, _kind.nameIs, QuotedStart(*alike), ShortWords(other.thing)}));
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

void AddTask(QuestionText& _text, const Crypto::Hash256& _task, const ShownWorkspace& _workspace, std::string_view _label = "Task") noexcept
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
  AddThing(_text, _label, known, what, TASKS, others);
}

void AddObject(QuestionText& _text, std::string_view _label, const Crypto::Hash256& _object, const ShownWorkspace& _workspace,
               std::string_view _more = {}) noexcept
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
  AddThing(_text, _label, KnownAs(_workspace, _object), what + std::string(_more), OBJECTS, NamedThings(_workspace, false));
}

/// So many of each kind that stops are named in a question. The page it was asked from has more of them.
constexpr std::size_t STOPPING_NAMED_MAX = 8;

/// What ends with a root key, as the broker found it. The event itself names none of it, and no list is ever whole: what
/// another device was told lately may not be here yet.
void AddWhatStops(QuestionText& _text, const WhatStops& _stops, const ShownWorkspace& _workspace) noexcept
{
  _text.lines.push_back({.label = "What only it approved",
                         .text = _stops.IsNothing()
                                   ? "Nothing that this device has heard of"
                                   : "Stops, and waits until you approve it again. This is what this device has heard of:"});
  const auto add = [&_text](std::size_t _count, std::string_view _label, std::string_view _more, const auto& _addOne)
  {
    for (std::size_t index = 0; index < std::min(_count, STOPPING_NAMED_MAX); ++index)
    {
      _addOne(index);
    }
    if (_count > STOPPING_NAMED_MAX)
    {
      _text.lines.push_back(
        {.label = std::string(_label), .text = Filled("And {} {}", {std::to_string(_count - STOPPING_NAMED_MAX), _more})});
    }
  };
  add(_stops.tasks.size(), "Sensitive again", "more tasks",
      [&](std::size_t _index) { AddTask(_text, _stops.tasks[_index], _workspace, "Sensitive again"); });
  add(_stops.runs.size(), "May not run any more", "more objects on nodes",
      [&](std::size_t _index)
      {
        const StoppingRun& run = _stops.runs[_index];
        AddObject(_text, "May not run any more", run.object, _workspace,
                  Filled(run.isHosted ? ", on {}" : ", on {}, where it does not run now", {DeviceWords(_workspace, run.host)}));
      });
  add(_stops.amounts.size(), "May not be spent any more", "more amounts",
      [&](std::size_t _index)
      {
        const StoppingAmount& amount = _stops.amounts[_index];
        const ShownTask* const task = FindTask(_workspace, amount.task);
        _text.lines.push_back(
          {.label = "May not be spent any more",
           .text = Filled("{}\nIn {}\n{}", {AmountWords(amount.spending, _workspace),
                                            task != nullptr && !task->goals.empty() ? QuotedStart(task->goals.front()) : TASKS.unnamed,
                                            LongWords(amount.task)})});
      });
  if (_stops.unlistedCount != 0)
  {
    AddWarning(_text, Filled("{} more may stop that can’t be listed here.", {std::to_string(_stops.unlistedCount)}));
  }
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
[[nodiscard]] bool SayEvent(QuestionText& _text, const Encoding::KeyEvent& _event, const ShownWorkspace& _workspace,
                            const Encoding::WhatRestsOn* _resting) noexcept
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
  if (const auto* replace = std::get_if<Encoding::ReplaceRootKey>(&_event.body); replace != nullptr && _resting != nullptr)
  {
    _text.title = "Replace one of your root keys?";
    _text.lines = {{.label = "This key stops counting", .text = LongWords(replace->removedKey)}};
    _text.approveLabel = "Replace it";
    const bool isKey = AddKeyLine(_text, "This key counts from now on", replace->addedKey);
    if (const std::string_view warning = LastLockWords(_workspace, replace->removedKey); !warning.empty())
    {
      AddWarning(_text, std::string(warning));
    }
    // Whatever it signed that this event had not seen is void (Rules, ADR-033).
    _text.lines.push_back({.label = "What it signed elsewhere",
                           .text = "Counts only where this device has heard of it, also that a stolen device was removed. Let your devices "
                                   "sync first."});
    AddWhatStops(_text, WhatStopsOf(*_resting), _workspace);
    return isKey;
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
                                           const ShownWorkspace& _workspace, const Encoding::WhatRestsOn* _resting) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event);
  if (!event)
  {
    return std::nullopt;
  }
  QuestionText text;
  text.isSigned = true;
  if (!SayEvent(text, *event, _workspace, _resting))
  {
    return std::nullopt;
  }
  text.lines.push_back(KeyLine(_rootKey));
  return text;
}

std::optional<QuestionText> TextOfAddingThisMachine(std::span<const std::uint8_t> _event, const Crypto::Hash256& _identity,
                                                    const Crypto::Hash256& _rootKey) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_event);
  if (!event || !std::holds_alternative<Encoding::AddDevice>(event->body))
  {
    return std::nullopt;
  }
  QuestionText text;
  text.isSigned = true;
  if (!SayEvent(text, *event, {}, nullptr))
  {
    return std::nullopt;
  }
  text.title = "Add this machine to your identity?";
  text.lines.insert(text.lines.begin(),
                    {{.label = "Of the identity", .text = Encoding::WriteNumberText(Encoding::IdentityNumberOf(_identity))},
                     {.label = "Compare", .text = "That number has to be the one on your paper."}});
  text.lines.push_back(KeyLine(_rootKey));
  return text;
}

std::optional<QuestionText> TextOfSwitch(const Encoding::SwitchPrepared& _prepared, const Crypto::Hash256& _rootKey,
                                         const ShownWorkspace& _workspace) noexcept
{
  const auto event = Encoding::ReadKeyEvent(_prepared.event);
  const auto* change = event ? std::get_if<Encoding::SwitchRootKeys>(&event->body) : nullptr;
  if (change == nullptr)
  {
    return std::nullopt;
  }
  QuestionText text;
  text.isSigned = true;
  text.title = "Switch to these root keys?";
  text.approveLabel = "Switch";
  bool areKeys = true;
  for (const Encoding::KeyGroup& rootKey : change->rootKeys)
  {
    // A key that the log knows and that counts no more comes back with this switch. Nothing but the person can tell
    // whether that is right (ADR-146), so it is said where they stop to read.
    const auto name = Encoding::NameOf(rootKey);
    const bool comesBack = name && _workspace.rootKeySwitch &&
                           std::ranges::any_of(_workspace.rootKeySwitch->keys, [&name](const ShownSwitchKey& _key)
                                               { return _key.rootKey == *name && !_key.counts && !_key.isNew; });
    areKeys = AddKeyLine(text, comesBack ? "A root key again, which was replaced" : "Your root key from now on", rootKey) && areKeys;
  }
  areKeys = AddKeyLine(text, "With the fallback key", change->fallbackKey) && areKeys;
  if (!areKeys)
  {
    return std::nullopt;
  }
  text.lines.push_back(
    {.label = "That key is spent", .text = "The next one is the one you wrote down just now. Keep it where the old one was."});
  AddWarning(text, "No root key undoes a switch. If nobody holds the keys above, nothing changes your identity again.");
  // From here on it is what this device's broker worked out, and not what is signed.
  for (const Crypto::Hash256& ended : _prepared.rootKeysEnded)
  {
    text.lines.push_back({.label = "This key stops counting", .text = LongWords(ended)});
  }
  for (const Crypto::Hash256& device : _prepared.devicesLost)
  {
    AddDevice(text, "No device of yours any more", device, _workspace);
  }
  for (const Crypto::Hash256& device : _prepared.devicesBack)
  {
    AddDevice(text, "A device of yours again", device, _workspace);
  }
  if (!_prepared.devicesHeld.empty())
  {
    text.lines.push_back({.label = "Not brought back",
                          .text = Filled("{} of your devices, which were removed or suspended when a forged event took them away.",
                                         {std::to_string(_prepared.devicesHeld.size())})});
  }
  if (!_prepared.eventsVoided.empty())
  {
    text.lines.push_back(
      {.label = "Made void",
       .text = Filled("{} events in all, by what this device has heard of.", {std::to_string(_prepared.eventsVoided.size())})});
  }
  if (_prepared.endsContest)
  {
    text.lines.push_back({.label = "Your identity", .text = "Is contested now, and is not after the switch."});
  }
  if (!_prepared.isViewFresh)
  {
    AddWarning(text, "This device has not heard from your other devices lately. What it has not heard of is void after the switch too. "
                     "Let your devices sync first where you can.");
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

namespace
{

/// At most so many of a list go into a question about an app, and then how many more there are.
constexpr std::size_t APP_LINES_MAX = 8;

[[nodiscard]] Known& KnownIn(std::vector<Known>& _all, const Crypto::Hash256& _thing) noexcept
{
  const auto found = std::ranges::find(_all, _thing, &Known::thing);
  return found != _all.end() ? *found : _all.emplace_back(Known{.thing = _thing, .names = {}});
}

/// Who made the app: a key, and what its holder calls itself.
void AddPublisher(QuestionText& _text, const Encoding::AppPublisher& _publisher, const PackageFacts& _facts) noexcept
{
  std::vector<Known> others;
  for (const Encoding::AppPublisher& known : _facts.knownPublishers)
  {
    KnownIn(others, known.keys).names.push_back(known.name);
  }
  AddThing(_text, "Made by", {.thing = _publisher.keys, .names = {_publisher.name}},
           _facts.isPublisherKnown ? "That is its own word. One of your devices published something with this key before:"
                                   : "That is its own word. Its key:",
           PUBLISHERS, others);
  if (!_facts.isPublisherKnown)
  {
    AddWarning(_text, "None of the apps you have is by this publisher.");
    return;
  }
  const Known& same = KnownIn(others, _publisher.keys);
  if (!same.names.empty() && !std::ranges::contains(same.names, _publisher.name))
  {
    AddWarning(_text, Filled("The holder of this key called itself {} before.", {QuotedStart(same.names.front())}));
  }
}

/// Which app it is a version of, or that it is a new one.
void AddPlaceOfVersion(QuestionText& _text, const PackageFacts& _facts) noexcept
{
  if (!_facts.app)
  {
    _text.lines.push_back({.label = "Which app it is", .text = "A new one, that you don’t have yet"});
    if (!_facts.candidates.empty())
    {
      AddWarning(_text, "You have an app like it that nobody signed either. This becomes a second one beside it. If it is meant to be a "
                        "version of that one, answer “Not now” and say so first.");
    }
  }
  else
  {
    _text.lines.push_back({.label = "Which app it is", .text = Filled("A version of one that you have:\n{}", {LongWords(*_facts.app)})});
    for (const PackageVersion& before : _facts.before)
    {
      _text.lines.push_back(
        {.label = "Takes the place of",
         .text = Filled("{}, version {}\n{}", {QuotedStart(before.name), std::to_string(before.version), LongWords(before.number)})});
    }
    if (!_facts.manifest.publisher && !_facts.isFromStore)
    {
      AddWarning(_text, "You said that it is a version of this app. Nothing shows that it is by the same maker.");
    }
    if (_facts.isLowerThanYours)
    {
      AddWarning(_text, "By its maker’s own count it is older than what you have.");
    }
    if (!_facts.isFromStore && _facts.candidates.size() > 1)
    {
      AddWarning(_text, Filled("You have this app {} times. It becomes a version of the one above, and not of the others.",
                               {std::to_string(_facts.candidates.size())}));
    }
  }
  if (_facts.unreadAppCount != 0)
  {
    AddWarning(_text, Filled("Of your apps, {} can’t be read here now. It may be a version of one of those.",
                             {std::to_string(_facts.unreadAppCount)}));
  }
}

/// What a yes hands to its code.
void AddWhatItGets(QuestionText& _text, const PackageFacts& _facts, const ShownWorkspace& _workspace) noexcept
{
  if (!_facts.app)
  {
    _text.lines.push_back({.label = "Your yes gives it",
                           .text = "Nothing yet. What it may reach is decided when you open it, or when an object is made for it."});
    AddTask(_text, _facts.task, _workspace);
    return;
  }
  _text.lines.push_back({.label = "Your yes gives it",
                         .text = "Everything that the objects you made for this app may reach. Its code runs in them from now on, on every "
                                 "device that runs them, and in those that are made later.",
                         .isWarning = true});
  // Those that could not be read stand last.
  const auto readCount = static_cast<std::size_t>(std::ranges::count(_facts.objects, true, &PackageObject::isRead));
  const std::size_t namedCount = std::min(readCount, APP_LINES_MAX);
  const std::span<const PackageObject> read = std::span(_facts.objects).first(readCount);
  for (const PackageObject& object : read.first(namedCount))
  {
    AddObject(_text, "It runs in", object.object, _workspace);
    if (object.isTaskSensitive || object.mayRunOnNode)
    {
      AddWarning(_text, object.isTaskSensitive && object.mayRunOnNode ? "That task is sensitive, and a node may run this object."
                        : object.isTaskSensitive                      ? "That task is sensitive."
                                                                      : "A node may run this object.");
    }
  }
  if (const auto more = read.subspan(namedCount); !more.empty())
  {
    const auto sensitiveCount = std::ranges::count(more, true, &PackageObject::isTaskSensitive);
    const auto nodeCount = std::ranges::count(more, true, &PackageObject::mayRunOnNode);
    _text.lines.push_back({.label = "And in",
                           .text = Filled("{} more objects. In sensitive tasks: {}. A node may run: {}.",
                                          {std::to_string(more.size()), std::to_string(sensitiveCount), std::to_string(nodeCount)}),
                           .isWarning = sensitiveCount != 0 || nodeCount != 0});
  }
  if (readCount == 0)
  {
    _text.lines.push_back({.label = "It runs in", .text = "No object that this device knows of"});
  }
  if (readCount != _facts.objects.size())
  {
    AddWarning(_text, Filled("Of the objects in your tasks, {} can’t be read here now. It runs in those of them too that were made for it.",
                             {std::to_string(_facts.objects.size() - readCount)}));
  }
}

} // namespace

std::optional<QuestionText> TextOfPackage(const PackageFacts& _facts, const ShownWorkspace& _workspace) noexcept
{
  QuestionText text;
  text.title = !_facts.app          ? "Bring in an app?"
               : _facts.isFromStore ? "Publish this version of an app once more?"
                                    : "Bring in another version of an app?";
  text.approveLabel = _facts.isFromStore ? "Publish it" : "Bring it in";
  // First what a forger would rather not have you read.
  if (!_facts.manifest.publisher)
  {
    AddWarning(text, "Nobody signed this, so nobody says who made it. With your yes it counts as your own.");
  }
  for (std::size_t index = 0; index < std::min(_facts.bearsMarkOf.size(), WARNING_COUNT_MAX); ++index)
  {
    const PackageApp& app = _facts.bearsMarkOf[index];
    AddWarning(text, Filled("It bears the mark of an app that you have, and is not by that app’s maker: {}, {}",
                            {QuotedStart(app.name), ShortWords(app.app)}));
  }
  if (_facts.bearsMarkOf.size() > WARNING_COUNT_MAX)
  {
    AddWarning(text, Filled("It bears the mark of {} more.", {std::to_string(_facts.bearsMarkOf.size() - WARNING_COUNT_MAX)}));
  }

  std::vector<Known> others;
  others.reserve(_facts.knownApps.size());
  for (const PackageAppNames& app : _facts.knownApps)
  {
    if (app.app != _facts.app)
    {
      others.push_back({.thing = app.app, .names = app.names});
    }
  }
  AddThing(text, "App", {.thing = _facts.number, .names = {_facts.manifest.name}},
           Filled("Version {} by its maker’s count. The number of {}:",
                  {std::to_string(_facts.manifest.version), _facts.isFromStore ? "that version" : "the package, which HandIn printed too"}),
           APPS, others);
  AddPlaceOfVersion(text, _facts);
  if (_facts.manifest.publisher)
  {
    AddPublisher(text, *_facts.manifest.publisher, _facts);
  }
  for (const PackageImport& import : _facts.imports)
  {
    auto words = ImportWords(import, _workspace);
    if (!words)
    {
      return std::nullopt;
    }
    text.lines.push_back(
      {.label = import.isNew ? "Asks for what it didn’t before" : "Asks for", .text = *std::move(words), .isWarning = import.isNew});
  }
  if (_facts.imports.empty())
  {
    text.lines.push_back({.label = "Asks for", .text = "Nothing"});
  }
  AddWhatItGets(text, _facts, _workspace);
  text.lines.push_back(
    {.label = "Security key", .text = "None was touched for this. Whoever uses this device can answer it as well as you."});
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
  if (_restore.withoutContentCount != 0)
  {
    text.lines.push_back({.label = "Old versions", .text = WithoutContentWords(_restore.withoutContentCount), .isWarning = true});
  }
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

std::optional<QuestionText> TextOfPermits(std::span<const std::vector<std::uint8_t>> _permits) noexcept
{
  QuestionText text{.title = "Let this machine read your backup?", .lines = {}, .approveLabel = "Let it read", .isSigned = true};
  std::optional<Encoding::BackupPermit> first;
  for (const std::vector<std::uint8_t>& bytes : _permits)
  {
    const auto permit = Encoding::ReadBackupPermit(bytes);
    // A fallback key beside the root key is for the switch to new ones, which is not asked for on a screen.
    if (!permit || permit->fallbackKey || (first && (permit->identity != first->identity || permit->reader != first->reader)))
    {
      return std::nullopt;
    }
    if (!first)
    {
      first = *permit;
      text.lines.push_back({.label = "Of the identity", .text = Encoding::WriteNumberText(Encoding::IdentityNumberOf(permit->identity))});
    }
    text.lines.push_back({.label = "At the storage node",
                          .text = Filled("{}\nUntil {}", {Encoding::WriteNumberText(Encoding::NodeNumberOf(permit->node)),
                                                          TimeWords(permit->expiresAtNanoseconds)})});
  }
  if (!first)
  {
    return std::nullopt;
  }
  text.lines.push_back({.label = "Compare", .text = "These numbers have to be the ones on your paper."});
  text.lines.push_back({.label = "This machine", .text = LongWords(first->reader)});
  text.lines.push_back({.label = "This means",
                        .text = "It gets all that your lost devices stored there. What was encrypted for them alone opens with the "
                                "recovery key, later."});
  text.lines.push_back({.label = "Signed with", .text = "Any of your root keys, whichever you still have."});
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
