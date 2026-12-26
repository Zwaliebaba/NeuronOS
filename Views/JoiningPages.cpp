// Views/JoiningPages.cpp
//
// How a machine becomes one of your devices, at both screens (ADR-076, "Pairing by code"): the page of the machine that
// asks to join, and the page of the device that adds it.
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Encoding/AddressText.h"
#include "Views/NameWords.h"
#include "Views/PageParts.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace Neuron::Views
{
namespace
{

constexpr std::int32_t FIELD_WIDTH_MAX = 360;
constexpr TextLook BAD{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};

[[nodiscard]] std::string_view UseWords(Control _use) noexcept
{
  switch (_use)
  {
  case Control::UseForPart:
    return "Someone sits at it. It keeps the part of your work that is used there, and fetches the rest.";
  case Control::UseAsNode:
    return "Nobody sits at it. It keeps your work moving while your other devices are off, and works on a sensitive task only after an "
           "approval.";
  case Control::UseAsRentedNode:
    return "The machine is somebody else’s, who could look into it. It never works on a sensitive task.";
  default:
    return "Someone sits at it. It keeps everything, and may give approvals and publish apps.";
  }
}

} // namespace

std::int32_t WorkspaceView::DrawField(ListMaker& _maker, Control _control, std::string_view _hint, std::int32_t _y,
                                      std::int32_t _width) noexcept
{
  _maker.Field({.control = _control}, m_fields[{.control = _control}], _hint,
               Units(MARGIN, _y, std::min(_width, FIELD_WIDTH_MAX), FIELD_UNITS));
  return _y + FIELD_UNITS + 8;
}

std::int32_t WorkspaceView::DrawJoining(ListMaker& _maker, const ShownMachine& _machine, std::int32_t _y, std::int32_t _width) noexcept
{
  using Encoding::JoinStage;
  std::int32_t y = _y;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const Encoding::JoinState joining = _machine.joining.value_or(Encoding::JoinState{});
  const auto act = [&](Control _main, std::string_view _label, std::string_view _stop)
  {
    ButtonRow row(_maker, MARGIN, y, _width);
    if (!_label.empty())
    {
      row.Add({.control = _main}, _label, ButtonLook::Main);
    }
    row.Add({.control = Control::StopJoining}, _stop);
    return row.Below();
  };
  switch (joining.stage)
  {
  case JoinStage::Asking:
    say("Asking your device …", TEXT);
    say("If this takes long, look whether the number is typed right. With no address typed, your device is looked for on this network: "
        "both machines have to be on it.",
        QUIET);
    return act(Control::StopJoining, {}, "Stop");
  case JoinStage::CodeShown:
    say("Type this code at your device:", TEXT);
    say(DigitWords(joining.code, 6), CODE);
    say("When it matches, that device shows a second number. Type it here. If the code doesn’t match, stop: something else answered in "
        "your device’s place.",
        TEXT);
    y = DrawField(_maker, Control::SecondNumberField, "The second number, six digits", y, _width);
    return act(Control::BringSecondNumber, "Go on", "Stop");
  case JoinStage::Confirmed:
    say("The numbers match. Now add this machine at your device, with a root key.", BOLD);
    say("This window closes when that is done, and opens again with your work.", TEXT);
    return y;
  case JoinStage::Ended:
    say("It has ended, and nothing was added here: the five minutes were over, something else answered, or a number was wrong too often. "
        "Begin again at your device, which shows a new number.",
        BAD);
    break;
  case JoinStage::EndedTwoAnswered:
    say("It has ended, and nothing was added here: two machines on this network say that they showed the number. One of them is not "
        "your device, and this machine asked neither. Begin again at your device. If it happens again, type your device’s address below.",
        BAD);
    break;
  case JoinStage::NotAsked:
    break;
  }
  say("At a device of yours, choose “Add a device” on the page of your devices. It shows a number of eight digits, for five minutes.",
      TEXT);
  y = DrawField(_maker, Control::JoinNumberField, "The number it shows", y, _width);
  say("Your device is looked for on this network. Only if it is somewhere else, type its address too.", QUIET);
  y = DrawField(_maker, Control::JoinAddressField, "Its address, if it is not on this network", y, _width);
  y = act(Control::AskToJoin, "Ask it", "Back") + 8;
  say("If your device answers that it suspended or removed this machine, make new keys here first. It then comes as another machine. The "
      "window closes and opens again.",
      QUIET);
  ButtonRow row(_maker, MARGIN, y, _width);
  row.Add({.control = Control::MakeNewKeys}, "Make new keys");
  return row.Below();
}

std::int32_t WorkspaceView::DrawAddDevice(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  std::int32_t y = MARGIN + _maker.Paragraph("Add a device", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  if (!_workspace.pairing)
  {
    say("A new machine shows that it is no device of yours yet. It becomes one by numbers that you type at both, and a root key.", TEXT);
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::OpenPairing}, "Begin", ButtonLook::Main);
    row.Add({.control = Control::OpenDevices, .number = 1}, "Back");
    return row.Below();
  }
  const ShownPairing& pairing = *_workspace.pairing;
  const auto end = [&](std::string_view _label, ButtonLook _look)
  {
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::EndPairing}, _label, _look);
    return row.Below();
  };
  const auto saySecond = [&]
  {
    if (pairing.admitted)
    {
      say("Type this second number at the new machine, if you haven’t:", TEXT);
      say(DigitWords(pairing.admitted->confirmation, 6), CODE);
    }
  };
  const auto sayKnown = [&]
  {
    if (pairing.admitted && pairing.admitted->device)
    {
      say(DeviceWords(_workspace, *pairing.admitted->device), BOLD);
    }
  };
  switch (pairing.step)
  {
  case PairingStep::Number:
  {
    say("At the new machine, choose “Make it one of my devices”, and type this number there:", TEXT);
    say(DigitWords(pairing.number, 8), CODE);
    say("It is good for five minutes. The new machine finds this device by it when both are on one network. Otherwise it asks for "
        "this device’s address too. The new machine then shows a code. Type that here.",
        TEXT);
    y = DrawField(_maker, Control::JoinCodeField, "The code, six digits", y, _width);
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::TypeJoinCode}, "Compare", ButtonLook::Main);
    row.Add({.control = Control::EndPairing}, "Stop");
    return row.Below();
  }
  case PairingStep::Waiting:
    say("Waiting for the new machine …", TEXT);
    return end("Stop", ButtonLook::Plain);
  case PairingStep::Matches:
  {
    say("The code matches.", BOLD);
    saySecond();
    say("What is the new machine?", BOLD);
    ButtonRow uses(_maker, MARGIN, y, _width);
    const auto use = [&](Control _use, std::string_view _label)
    { uses.Add({.control = _use}, _label, m_newDeviceUse == _use ? ButtonLook::Main : ButtonLook::Plain); };
    use(Control::UseForAll, "A device with all my work");
    use(Control::UseForPart, "A device with a part of it");
    use(Control::UseAsNode, "A node at my place");
    use(Control::UseAsRentedNode, "A rented node");
    y = uses.Below();
    if (m_newDeviceUse)
    {
      say(UseWords(*m_newDeviceUse), QUIET);
    }
    ButtonRow row(_maker, MARGIN, y, _width);
    if (m_newDeviceUse)
    {
      row.Add({.control = Control::AddDevice}, "Add it …", ButtonLook::Main);
    }
    row.Add({.control = Control::EndPairing}, "Stop");
    return row.Below();
  }
  case PairingStep::Added:
    say("It is one of your devices now.", BOLD);
    saySecond();
    say("It opens your work once both are done. If it says that it has ended, begin again at both.", TEXT);
    return end("Done", ButtonLook::Main);
  case PairingStep::Suspended:
    say("Not added. This is a device of yours that you suspended:", BAD);
    sayKnown();
    say("To let it back in, end its suspension on the page of your devices. There you say which of its work counts.", TEXT);
    return end("Your devices", ButtonLook::Main);
  case PairingStep::Removed:
    say("Not added. This is a device that you removed:", BAD);
    sayKnown();
    say(
      "With the keys it has it can’t come back. If you want it back, and it is really in your hands: where it says that it is no device of "
      "yours yet, make new keys there and begin again. Otherwise delete NeuronCore’s data on it first. Work that was only there is lost "
      "with that data.",
      TEXT);
    break;
  case PairingStep::Ended:
    say("It has ended: the five minutes were over, or a code was wrong too often. Nothing was added since.", TEXT);
    break;
  }
  return end("Done", ButtonLook::Main);
}

bool WorkspaceView::ActOnJoining(Control _control, const ShownWorkspace& _workspace) noexcept
{
  const auto digitsOf = [this](Control _field, std::size_t _count) { return ReadDigits(m_fields[{.control = _field}].text, _count); };
  const auto sayBad = [this](std::string_view _words, Control _field)
  {
    Say(std::string(_words), true);
    Focus({.control = _field});
  };
  switch (_control)
  {
  case Control::OpenJoining:
    StopTyping();
    m_isAskingToJoin = true;
    Focus({.control = Control::JoinNumberField});
    return true;
  case Control::AskToJoin:
  {
    std::string_view text = m_fields[{.control = Control::JoinAddressField}].text;
    text.remove_prefix(std::min(text.find_first_not_of(' '), text.size()));
    text.remove_suffix(text.size() - std::min(text.find_last_not_of(' ') + 1, text.size()));
    // No address means: look for the device on this network.
    const bool isOnThisNetwork = text.empty();
    const auto address = Encoding::ReadAddressText(text);
    const auto number = digitsOf(Control::JoinNumberField, 8);
    if (!number)
    {
      sayBad("The number has eight digits.", Control::JoinNumberField);
    }
    else if (!isOnThisNetwork && !address)
    {
      sayBad("That is no address. One looks like 192.168.1.20:4100 or [2001:db8::4]:4100. Leave it empty if your device is on this "
             "network.",
             Control::JoinAddressField);
    }
    else
    {
      m_wish =
        JoinWish{.asked = {.address = address.value_or(Encoding::PeerAddress{}), .number = *number}, .isOnThisNetwork = isOnThisNetwork};
      Focus({.control = Control::SecondNumberField});
    }
    return true;
  }
  case Control::BringSecondNumber:
    if (const auto second = digitsOf(Control::SecondNumberField, 6))
    {
      m_wish = ConfirmJoinWish{.confirmation = *second};
      m_fields.erase({.control = Control::SecondNumberField});
    }
    else
    {
      sayBad("The second number has six digits.", Control::SecondNumberField);
    }
    return true;
  case Control::MakeNewKeys:
    m_wish = MakeNewKeysWish{};
    return true;
  case Control::StopJoining:
    m_wish = StopJoiningWish{};
    m_isAskingToJoin = false;
    StopTyping();
    return true;
  case Control::OpenPairing:
    // One that is under way is gone back to, with the number it has.
    if (!_workspace.pairing)
    {
      m_wish = OpenPairingWish{};
      m_newDeviceUse.reset(); // what the last one was says nothing about this one
    }
    StopTyping();
    m_page = Page::AddDevice;
    m_main.at = 0;
    Focus({.control = Control::JoinCodeField});
    return true;
  case Control::TypeJoinCode:
    if (const auto code = digitsOf(Control::JoinCodeField, 6))
    {
      m_wish = TypeJoinCodeWish{.code = *code};
      m_fields.erase({.control = Control::JoinCodeField});
    }
    else
    {
      sayBad("The code has six digits.", Control::JoinCodeField);
    }
    return true;
  case Control::UseForAll:
  case Control::UseForPart:
  case Control::UseAsNode:
  case Control::UseAsRentedNode:
    m_newDeviceUse = _control;
    return true;
  case Control::AddDevice:
  {
    if (!m_newDeviceUse)
    {
      return true;
    }
    using Encoding::DeviceRole;
    using Encoding::NodePlace;
    AddDeviceWish wish;
    if (m_newDeviceUse == Control::UseForPart)
    {
      wish.role = DeviceRole::Cache;
    }
    else if (m_newDeviceUse != Control::UseForAll)
    {
      wish = {.role = DeviceRole::Node, .nodePlace = m_newDeviceUse == Control::UseAsNode ? NodePlace::OnPremises : NodePlace::Rented};
    }
    m_wish = wish;
    return true;
  }
  case Control::EndPairing:
    m_newDeviceUse.reset();
    m_wish = EndPairingWish{};
    StopTyping();
    m_page = Page::Devices;
    m_main.at = 0;
    return true;
  default:
    return false;
  }
}

} // namespace Neuron::Views
