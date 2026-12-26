// Views/SwitchPage.cpp
//
// The switch to new root keys (ADR-078), for when a root key was stolen or something was signed that the person did
// not sign: which root keys and which of what they signed were not theirs, which keys are theirs afterwards, and, once
// the broker has said so, what the switch would do and which devices it holds back (ADR-148).
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Views/PageParts.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace Neuron::Views
{
namespace
{

constexpr TextLook BAD{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};
/// The switch names two root keys (ADR-078).
constexpr std::ptrdiff_t ROOT_KEYS_AFTER = 2;
/// So many events are on the page, and so many devices of one kind. The rest is counted.
constexpr std::size_t EVENTS_MAX = 300;
constexpr std::size_t DEVICES_MAX = 100;

[[nodiscard]] bool IsNoneOfYours(const ShownSwitchKey& _key) noexcept
{
  return _key.isNotYours || _key.isOfNotYours;
}

[[nodiscard]] bool CanSign(const ShownSwitchKey& _key) noexcept
{
  return _key.isHere && !_key.isNew && !IsNoneOfYours(_key);
}

/// What an event did, as far as its kind and what it is about say it.
[[nodiscard]] std::string EventWords(const ShownWorkspace& _workspace, const ShownSwitchEvent& _event) noexcept
{
  switch (_event.kind)
  {
  case 2:
    return Filled("Added the device {}", {DeviceWords(_workspace, _event.subject)});
  case 4:
    return Filled("Lifted the suspension of {}", {DeviceWords(_workspace, _event.subject)});
  case 5:
    return Filled("Removed the device {}", {DeviceWords(_workspace, _event.subject)});
  case 6:
    return "Named an heir";
  case 7:
    return Filled("Replaced the root key {}", {ShortWords(_event.subject)});
  case 8:
    return "Switched to other root keys";
  case 9:
    return "Lowered the time before which nothing counts";
  case 10:
    return "Accepted work that was held";
  case 11:
    return "Set which ways of signing count";
  case 12:
    return "Replaced the recovery key";
  default:
    return Filled("An event of a kind that this screen doesn’t know, {}", {ShortWords(_event.event)});
  }
}

} // namespace

std::int32_t WorkspaceView::DrawSwitch(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownSwitch& _switch,
                                       std::int32_t _width) noexcept
{
  std::int32_t y = MARGIN + _maker.Paragraph("Switch to new root keys", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const auto inside = [&](std::string_view _words, const TextLook& _look)
  { y += _maker.Paragraph(_words, MARGIN + CARD_PADDING, y, _width - CARD_PADDING, _look) + 4; };
  const auto section = [&](std::string_view _words)
  {
    _maker.Line(_words, MARGIN, y + 6, _width, SECTION);
    y += 30;
  };
  if (_switch.stage == SwitchStage::Taken)
  {
    say("The switch counts here. Your other devices hear of it as they sync, and a device that it brought back is told by one that "
        "counts.",
        TEXT);
    say("The fallback key you used is spent. Keep the one you wrote down where the old one was.", TEXT);
    say("What the old root keys approved has ended with them. A device that was removed for a reason and is back now is to be removed "
        "again.",
        TEXT);
    ButtonRow done(_maker, MARGIN, y, _width);
    done.Add({.control = Control::StopSwitch}, "Back");
    return done.Below();
  }
  say("For when a root key was stolen, or something was signed with one that you did not sign. You say what was not yours. The switch "
      "leaves that out, and what it took away comes back. It takes your fallback key, which is spent with it.",
      TEXT);
  if (_switch.isContested)
  {
    say("Your identity is contested now: root keys signed what can’t both count.", BAD);
  }
  if (_switch.isAsking && _switch.keys.empty())
  {
    say("This device is looking up what it has heard of …", QUIET);
    ButtonRow stop(_maker, MARGIN, y, _width);
    stop.Add({.control = Control::StopSwitch}, "Stop");
    return stop.Below();
  }

  section("ROOT KEYS THIS DEVICE HAS HEARD OF");
  for (const ShownSwitchKey& key : _switch.keys)
  {
    say(LongWords(key.rootKey), BOLD);
    if (key.isNew)
    {
      inside("New, made for this switch.", TEXT);
    }
    else if (key.counts)
    {
      inside(key.isHere ? "Counts now, and can be asked here." : "Counts now.", TEXT);
    }
    else
    {
      inside(key.isHere ? "Counts no more, and can be asked here." : "Counts no more.", TEXT);
    }
    if (key.broughtInBy != Crypto::Hash256{})
    {
      inside(Filled("Brought in by the root key {}.", {ShortWords(key.broughtInBy)}), QUIET);
    }
    if (key.isOfNotYours)
    {
      inside("None of yours: what brought it in was not yours.", BAD);
    }
    else if (key.isNotYours)
    {
      inside("Not yours, you said. Say below which of what it signed was not yours either.", BAD);
    }
    else if (key.stays && !key.counts && !key.isNew)
    {
      // Nothing but the person can tell whether a key that was replaced is to come back (ADR-146).
      inside("This key was replaced, and the switch makes it a root key again. Do that only if you hold it and nobody else does.", BAD);
    }
    ButtonRow row(_maker, MARGIN + CARD_PADDING, y, _width - CARD_PADDING);
    if (!IsNoneOfYours(key))
    {
      row.Add({.control = Control::SwitchKeep, .first = key.rootKey, .number = key.stays ? 0U : 1U},
              key.stays ? "Not one of mine afterwards" : "One of mine afterwards");
    }
    if (!key.isNew && !key.isOfNotYours)
    {
      row.Add({.control = Control::SwitchKeyNotYours, .first = key.rootKey, .number = key.isNotYours ? 0U : 1U},
              key.isNotYours ? "It was mine after all" : "It was not mine");
    }
    y = row.Below() + 6;
  }
  const std::ptrdiff_t stayCount = std::ranges::count(_switch.keys, true, &ShownSwitchKey::stays);
  const bool canSign = std::ranges::any_of(_switch.keys, CanSign);
  if (stayCount != ROOT_KEYS_AFTER)
  {
    say(Filled("{} of them are yours afterwards, as it stands. It takes two: make new ones for those you don’t trust any more.",
               {std::to_string(stayCount)}),
        TEXT);
  }
  if (!canSign)
  {
    say("None of your root keys can be asked here. The switch is signed by one of them and by the fallback key, so it can’t be made "
        "at this screen.",
        BAD);
  }
  if (_workspace.isNewKeyUnsure)
  {
    say("The new key was not made: one of your root keys was not here to compare, and this device doesn’t know it. Go on only if you "
        "are sure that the new one is on another security key.",
        BAD);
  }
  if (!_workspace.keyStep) // else what is to be done stands below the page
  {
    ButtonRow make(_maker, MARGIN, y, _width);
    make.Add({.control = Control::SwitchNewKey}, "Make a new root key");
    if (_workspace.isNewKeyUnsure)
    {
      make.Add({.control = Control::SwitchNewKey, .number = 1}, "I’m sure, make it anyway");
    }
    y = make.Below();
  }

  section("WHAT ROOT KEYS SIGNED");
  if (_switch.events.empty())
  {
    say("Nothing that a switch can leave out.", QUIET);
  }
  for (std::size_t index = 0; index < std::min(_switch.events.size(), EVENTS_MAX); ++index)
  {
    const ShownSwitchEvent& event = _switch.events[index];
    say(EventWords(_workspace, event), BOLD);
    inside(Filled(event.counts ? "Signed by the root key {}. It counts now." : "Signed by the root key {}. It does not count now.",
                  {ShortWords(event.signer)}),
           QUIET);
    if (event.isOfNotYours)
    {
      inside("None of yours: it is by a key that was not yours, or it brought one in.", BAD);
      y += 6;
      continue;
    }
    if (event.isNotYours)
    {
      inside("Not yours, you said. The switch leaves it out.", BAD);
    }
    ButtonRow row(_maker, MARGIN + CARD_PADDING, y, _width - CARD_PADDING);
    row.Add({.control = Control::SwitchEventNotYours, .first = event.event, .number = event.isNotYours ? 0U : 1U},
            event.isNotYours ? "It was mine after all" : "It was not mine");
    y = row.Below() + 6;
  }
  if (_switch.events.size() > EVENTS_MAX)
  {
    say(Filled("And {} more that can’t be listed here. The switch keeps them unless their key is none of yours.",
               {std::to_string(_switch.events.size() - EVENTS_MAX)}),
        BAD);
  }

  if (_switch.stage == SwitchStage::Prepared && _switch.prepared)
  {
    const Encoding::SwitchPrepared& prepared = *_switch.prepared;
    section("WHAT THE SWITCH WOULD DO");
    say("This is what this device worked out, from what it has heard of.", TEXT);
    if (!prepared.isViewFresh)
    {
      say("It has not heard from your other devices lately. What it has not heard of is void after the switch too. Let your devices sync "
          "first where you can.",
          BAD);
    }
    const auto devices = [&](std::string_view _one, std::string_view _many, const std::vector<Crypto::Hash256>& _devices, bool _isHeld)
    {
      if (_devices.empty())
      {
        return;
      }
      say(Filled("{} {}", {std::to_string(_devices.size()), _devices.size() == 1 ? _one : _many}), BOLD);
      for (std::size_t index = 0; index < std::min(_devices.size(), DEVICES_MAX); ++index)
      {
        inside(DeviceWords(_workspace, _devices[index]), TEXT);
        if (_isHeld)
        {
          ButtonRow row(_maker, MARGIN + CARD_PADDING, y, _width - CARD_PADDING);
          row.Add({.control = Control::SwitchBringBack, .first = _devices[index], .number = 1}, "Bring it back all the same");
          y = row.Below() + 4;
        }
      }
      if (_devices.size() > DEVICES_MAX)
      {
        inside(Filled("and {} more", {std::to_string(_devices.size() - DEVICES_MAX)}), TEXT);
      }
      y += 6;
    };
    for (const Crypto::Hash256& ended : prepared.rootKeysEnded)
    {
      say(Filled("The root key {} stops counting, and what it approved ends with it.", {ShortWords(ended)}), TEXT);
    }
    devices("device is yours again", "devices are yours again", prepared.devicesBack, false);
    devices("device is no device of yours any more", "devices are no devices of yours any more", prepared.devicesLost, false);
    if (!prepared.devicesHeld.empty())
    {
      say("These were removed or suspended when something that is left out took them away, or took away what held them. They stay "
          "out unless you say otherwise. Bring one back only if you know that it is yours and in your hands.",
          TEXT);
    }
    devices("device is not brought back", "devices are not brought back", prepared.devicesHeld, true);
    if (!_switch.broughtBack.empty())
    {
      say(Filled("{} brought back because you said so:", {std::to_string(_switch.broughtBack.size())}), BOLD);
      for (std::size_t index = 0; index < std::min(_switch.broughtBack.size(), DEVICES_MAX); ++index)
      {
        inside(DeviceWords(_workspace, _switch.broughtBack[index]), TEXT);
        ButtonRow row(_maker, MARGIN + CARD_PADDING, y, _width - CARD_PADDING);
        row.Add({.control = Control::SwitchBringBack, .first = _switch.broughtBack[index], .number = 0}, "Leave it out after all");
        y = row.Below() + 4;
      }
    }
    if (!prepared.eventsVoided.empty())
    {
      say(Filled("{} events in all are void afterwards.", {std::to_string(prepared.eventsVoided.size())}), TEXT);
    }
    if (prepared.endsContest)
    {
      say("Your identity is contested now, and is not after the switch.", TEXT);
    }
  }

  if (_switch.isAsking)
  {
    say("Asking this device …", QUIET);
  }
  ButtonRow row(_maker, MARGIN, y + 8, _width);
  const bool canGoOn = !_switch.isAsking && !_workspace.keyStep;
  if (canGoOn && _switch.stage == SwitchStage::Prepared && _switch.prepared)
  {
    row.Add({.control = Control::SignSwitch}, "Sign the switch …", ButtonLook::Main);
  }
  else if (canGoOn && _switch.stage == SwitchStage::Choosing && stayCount == ROOT_KEYS_AFTER && canSign)
  {
    row.Add({.control = Control::PrepareSwitch}, "Go on with the fallback key …", ButtonLook::Main);
  }
  row.Add({.control = Control::StopSwitch}, "Stop");
  return row.Below();
}

bool WorkspaceView::ActOnSwitch(const Target& _target) noexcept
{
  switch (_target.control)
  {
  case Control::OpenSwitch:
    StopTyping();
    m_page = Page::Switch;
    m_main.at = 0;
    m_wish = BeginSwitchWish{};
    return true;
  case Control::StopSwitch:
    StopTyping();
    m_page = Page::Devices;
    m_main.at = 0;
    m_wish = StopSwitchWish{};
    return true;
  case Control::SwitchKeyNotYours:
    m_wish = SwitchKeyWish{.rootKey = _target.first, .isNotYours = _target.number != 0};
    return true;
  case Control::SwitchEventNotYours:
    m_wish = SwitchEventWish{.event = _target.first, .isNotYours = _target.number != 0};
    return true;
  case Control::SwitchKeep:
    m_wish = SwitchKeepWish{.rootKey = _target.first, .stays = _target.number != 0};
    return true;
  case Control::SwitchNewKey:
    m_wish = SwitchNewKeyWish{.isUnsureAllowed = _target.number != 0};
    return true;
  case Control::SwitchBringBack:
    m_wish = SwitchBringBackWish{.device = _target.first, .comesBack = _target.number != 0};
    return true;
  case Control::PrepareSwitch:
    m_wish = PrepareSwitchWish{};
    return true;
  case Control::SignSwitch:
    m_wish = SignSwitchWish{};
    return true;
  default:
    return false;
  }
}

} // namespace Neuron::Views
