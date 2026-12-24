// Views/RootKeyPage.cpp
//
// Replacing a root key (ADR-041, ADR-107): what stops with it, the key that takes its place, and afterwards what is not
// finished yet. And what the person is to do with a security key, which is said below every page while something waits
// for it.
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Views/PageParts.h"
#include "Views/WhatStops.h"

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>

namespace Neuron::Views
{
namespace
{

constexpr TextLook BAD{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};
constexpr TextLook STEP{.sizeUnits = 14, .weight = 700, .color = Palette::ACTION};
constexpr std::int32_t STEP_PADDING = 12;
/// So many of one kind are named on the page. The rest is counted.
constexpr std::size_t NAMED_MAX = 100;

[[nodiscard]] std::string NamedTask(const ShownWorkspace& _workspace, const Crypto::Hash256& _task) noexcept
{
  const ShownTask* const task = FindTask(_workspace, _task);
  return task != nullptr ? Filled("“{}”", {TaskWords(*task)}) : Filled("a task that is not in your workspace, {}", {ShortWords(_task)});
}

[[nodiscard]] std::string NamedObject(const ShownWorkspace& _workspace, const Crypto::Hash256& _object) noexcept
{
  const ShownObject* const object = FindObject(_workspace, _object);
  return object != nullptr ? ObjectWords(_workspace, *object) : Filled("Object {}", {ShortWords(_object)});
}

/// Each kind with how many there are of it, and by name. Returns the first line below.
[[nodiscard]] std::int32_t DrawWhatStops(ListMaker& _maker, const ShownWorkspace& _workspace, const WhatStops& _stops, std::int32_t _y,
                                         std::int32_t _width) noexcept
{
  std::int32_t y = _y;
  const auto draw =
    [&](std::string_view _one, std::string_view _many, std::size_t _count, const std::function<std::string(std::size_t)>& _at)
  {
    if (_count == 0)
    {
      return;
    }
    y += _maker.Paragraph(Filled("{} {}", {std::to_string(_count), _count == 1 ? _one : _many}), MARGIN, y, _width, BOLD) + 4;
    for (std::size_t index = 0; index < std::min(_count, NAMED_MAX); ++index)
    {
      y += _maker.Paragraph(_at(index), MARGIN + CARD_PADDING, y, _width - CARD_PADDING, TEXT) + 4;
    }
    if (_count > NAMED_MAX)
    {
      y += _maker.Paragraph(Filled("and {} more", {std::to_string(_count - NAMED_MAX)}), MARGIN + CARD_PADDING, y, _width - CARD_PADDING,
                            TEXT) +
           4;
    }
    y += 6;
  };
  draw("task is sensitive again", "tasks are sensitive again", _stops.tasks.size(),
       [&](std::size_t _index) { return NamedTask(_workspace, _stops.tasks[_index]); });
  draw("object that a node may run by your approval", "objects that a node may run by your approval", _stops.runs.size(),
       [&](std::size_t _index)
       {
         const StoppingRun& run = _stops.runs[_index];
         return Filled(run.isHosted ? "{} on {}, in {}" : "{} on {}, in {}. It does not run there now",
                       {NamedObject(_workspace, run.object), DeviceWords(_workspace, run.host), NamedTask(_workspace, run.task)});
       });
  draw("amount that may be spent", "amounts that may be spent", _stops.amounts.size(),
       [&](std::size_t _index)
       {
         const StoppingAmount& amount = _stops.amounts[_index];
         return Filled("{}, in {}", {AmountWords(amount.spending, _workspace), NamedTask(_workspace, amount.task)});
       });
  if (_stops.unlistedCount != 0)
  {
    y +=
      _maker.Paragraph(Filled("And {} more that can’t be listed here.", {std::to_string(_stops.unlistedCount)}), MARGIN, y, _width, BAD) +
      8;
  }
  return y;
}

[[nodiscard]] std::string StepWords(const ShownKeyStep& _step) noexcept
{
  std::string words;
  if (_step.stage == RootKeyStage::SwapKeys)
  {
    words = "Take the security key out that is in now, and put the other one in.";
  }
  else if (_step.rootKey)
  {
    words = Filled("Put in the security key that holds your root key {}, and touch it.", {ShortWords(*_step.rootKey)});
  }
  else
  {
    words = "Put in a security key that holds none of your root keys, and touch it.";
  }
  if (_step.step != 0 && _step.step <= _step.stepCount)
  {
    words += Filled(" This is step {} of {}.", {std::to_string(_step.step), std::to_string(_step.stepCount)});
  }
  return words;
}

} // namespace

std::int32_t KeyStepHeight(const ShownKeyStep& _step, std::int32_t _width) noexcept
{
  return LinesAtMost(StepWords(_step), _width - 2 * MARGIN, STEP) * LineHeight(STEP.sizeUnits) + BUTTON_UNITS + 3 * STEP_PADDING;
}

void DrawKeyStep(ListMaker& _maker, const ShownKeyStep& _step, std::int32_t _x, std::int32_t _y, std::int32_t _width) noexcept
{
  const std::int32_t height = KeyStepHeight(_step, _width);
  const std::string words = StepWords(_step);
  _maker.Begin({.control = Control::Label}, Units(_x, _y, _width, height), Plain(Drawing::Role::Alert, words));
  _maker.Fill(Units(0, 0, _width, height), 0, Palette::SOFT);
  static_cast<void>(_maker.Paragraph(words, MARGIN, STEP_PADDING, _width - 2 * MARGIN, STEP));
  ButtonRow row(_maker, MARGIN, height - STEP_PADDING - BUTTON_UNITS, _width - 2 * MARGIN);
  if (_step.stage == RootKeyStage::SwapKeys)
  {
    row.Add({.control = Control::GoOnWithKey}, "The other one is in", ButtonLook::Main);
  }
  if (_step.hasOther)
  {
    row.Add({.control = Control::UseOtherKey}, "I have the other one here");
  }
  row.Add({.control = Control::GiveUpKey}, "Give it up");
  _maker.End();
}

std::int32_t WorkspaceView::DrawRootKey(ListMaker& _maker, const ShownWorkspace& _workspace, const Crypto::Hash256& _rootKey,
                                        std::int32_t _width) noexcept
{
  std::int32_t y = MARGIN + _maker.Paragraph("Replace a root key", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const auto section = [&](std::string_view _words)
  {
    _maker.Line(_words, MARGIN, y + 6, _width, SECTION);
    y += 30;
  };
  say(LongWords(_rootKey), BOLD);
  if (!std::ranges::contains(_workspace.rootKeys, _rootKey))
  {
    say("This key counts no more. Your other devices hear of it as they sync.", TEXT);
    section("NOT FINISHED YET");
    const std::size_t lockless = RootKeysWithoutSureLock(_workspace);
    if (!_workspace.recoveryKey)
    {
      say("Whether the new key has a lock of the recovery key is not known here. Look at a device that keeps all your work.", BAD);
    }
    if (lockless != 0)
    {
      say(Filled("This device made or opened no lock of the recovery key for {} of your root keys. With such a key alone you can’t be sure "
                 "to open your work after losing every device.",
                 {std::to_string(lockless)}),
          BAD);
      ButtonRow row(_maker, MARGIN, y, _width);
      row.Add({.control = Control::OpenRecoveryKeyPage}, "Make the lock", ButtonLook::Main);
      y = row.Below();
    }
    const WhatStops& waiting = _workspace.waiting;
    if (!waiting.IsNothing())
    {
      say("This stopped, and waits until you approve it again. It says so at its task too, where you can also let it be. If somebody else "
          "may have had the old key, don’t approve again what you don’t know.",
          TEXT);
      y = DrawWhatStops(_maker, _workspace, waiting, y, _width);
    }
    if (_workspace.recoveryKey && lockless == 0 && waiting.IsNothing())
    {
      say("Nothing that this device has heard of.", QUIET);
    }
    ButtonRow back(_maker, MARGIN, y, _width);
    back.Add({.control = Control::OpenDevices, .number = 1}, "Back");
    return back.Below();
  }

  say("A new security key takes the place of this one, for good. You approve that with another root key where one can be asked here, and "
      "else with this one. The question says which.",
      TEXT);
  if (const std::string_view warning = LastLockWords(_workspace, _rootKey); !warning.empty())
  {
    say(warning, BAD);
    if (_workspace.recoveryKey)
    {
      ButtonRow row(_maker, MARGIN, y, _width);
      row.Add({.control = Control::OpenRecoveryKeyPage}, "The recovery key");
      y = row.Below();
    }
  }
  section("WHAT STOPS WITH IT");
  if (!_workspace.resting || _workspace.resting->rootKey != _rootKey)
  {
    say("This device is looking up what you approved with this key …", QUIET);
  }
  else if (const WhatStops& stops = _workspace.resting->stops; stops.IsNothing())
  {
    say("Nothing that this device has heard of rests on this key alone.", TEXT);
  }
  else
  {
    say("What only this key approved stops with it, and waits until you approve it again. This is what this device has heard of.", TEXT);
    y = DrawWhatStops(_maker, _workspace, stops, y, _width);
  }
  section("THE NEW KEY");
  if (_workspace.newRootKey)
  {
    say(LongWords(*_workspace.newRootKey), BOLD);
    say("It is made, and is none of your root keys yet.", TEXT);
  }
  else
  {
    say("It is made first, on a security key that holds none of your root keys. That alone changes nothing.", TEXT);
  }
  ButtonRow row(_maker, MARGIN, y, _width);
  if (!_workspace.keyStep) // else what is to be done stands below the page
  {
    if (_workspace.newRootKey)
    {
      row.Add({.control = Control::ReplaceRootKey, .first = _rootKey}, "Replace the old key …", ButtonLook::Main);
    }
    row.Add({.control = Control::MakeRootKey, .first = _rootKey}, _workspace.newRootKey ? "Make another one" : "Make the new key",
            _workspace.newRootKey ? ButtonLook::Plain : ButtonLook::Main);
  }
  row.Add({.control = Control::OpenDevices, .number = 1}, "Back");
  return row.Below();
}

bool WorkspaceView::ActOnRootKey(const Target& _target) noexcept
{
  switch (_target.control)
  {
  case Control::OpenRootKey:
    StopTyping();
    m_rootKey = _target.first;
    m_page = Page::RootKey;
    m_main.at = 0;
    m_wish = LookAtRootKeyWish{.rootKey = _target.first};
    return true;
  case Control::MakeRootKey:
    m_wish = MakeRootKeyWish{.replaced = _target.first};
    return true;
  case Control::ReplaceRootKey:
    m_wish = ReplaceRootKeyWish{.replaced = _target.first};
    return true;
  case Control::GoOnWithKey:
    m_wish = GoOnWithKeyWish{};
    return true;
  case Control::GiveUpKey:
    m_wish = GiveUpKeyWish{};
    return true;
  case Control::UseOtherKey:
    m_wish = UseOtherKeyWish{};
    return true;
  default:
    return false;
  }
}

} // namespace Neuron::Views
