// Views/MachinePage.cpp
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Encoding/RecoveryNumbers.h"
#include "Views/NameWords.h"
#include "Views/PageParts.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace Neuron::Views
{

std::int32_t WorkspaceView::DrawMachine(ListMaker& _maker, const ShownMachine& _machine, std::int32_t _width) noexcept
{
  const bool isServing = !_machine.served.empty();
  std::int32_t y = MARGIN +
                   _maker.Paragraph(isServing ? "This machine is a storage node" : "This machine is no device of yours yet", MARGIN, MARGIN,
                                    _width, TITLE) +
                   8;
  if (_machine.joining || (m_isAskingToJoin && !_machine.serving && !isServing))
  {
    return DrawJoining(_maker, _machine, y, _width);
  }
  if (_machine.comingBack || (m_isComingBack && !_machine.serving && !isServing))
  {
    return DrawComingBack(_maker, _machine, y, _width);
  }
  if (_machine.serving)
  {
    return DrawServing(_maker, *_machine.serving, y, _width);
  }
  y += _maker.Paragraph(isServing
                          ? "It keeps the backups of the machines below. All of it is encrypted, and this machine can’t read it."
                          : "It holds nothing of anyone’s. It can become one of your devices, with your work on it. Or it can become a "
                            "storage node: a machine that keeps a backup for a device, and can’t read it. It is none of your devices "
                            "then, and shows none of your work.",
                        MARGIN, y, _width, TEXT) +
       12;
  ButtonRow row(_maker, MARGIN, y, _width);
  if (!isServing)
  {
    row.Add({.control = Control::OpenJoining}, "Make it one of my devices", ButtonLook::Main);
  }
  row.Add({.control = Control::OpenServing}, isServing ? "Serve another device" : "Serve a device");
  y = row.Below() + 4;
  if (!isServing)
  {
    y += 8;
    y += _maker.Paragraph("Have you lost all your devices, and is there a backup at a storage node?", MARGIN, y, _width, TEXT) + 8;
    ButtonRow back(_maker, MARGIN, y, _width);
    back.Add({.control = Control::OpenComingBack}, "Come back from a backup");
    return back.Below();
  }
  if (_machine.node)
  {
    y += 8;
    y += _maker.Paragraph("The number of this node", MARGIN, y, _width, BOLD) + 4;
    y += _maker.Paragraph(Encoding::WriteNumberText(Encoding::NodeNumberOf(*_machine.node)), MARGIN, y, _width,
                          {.sizeUnits = 20, .weight = 700, .color = Palette::INK}) +
         4;
    y +=
      _maker.Paragraph("Who has a backup here has this number on paper, beside the address of this machine. Compare it, and the identity "
                       "number below.",
                       MARGIN, y, _width, QUIET) +
      8;
  }
  _maker.Line("MACHINES IT SERVES", MARGIN, y + 8, _width, SECTION);
  y += 32;
  const std::int32_t inside = _width - 2 * CARD_PADDING;
  for (const ShownServed& served : _machine.served)
  {
    _maker.Begin({.control = Control::Card, .first = served.machine}, Units(MARGIN, y, _width, 1),
                 Plain(Drawing::Role::Group, MachineWords(served.machine)));
    const std::size_t ground = _maker.Reserve();
    std::int32_t inner = CARD_PADDING;
    _maker.Line(MachineWords(served.machine), CARD_PADDING, inner, inside, BOLD);
    inner += LineHeight(BOLD.sizeUnits) + 2;
    inner += _maker.Paragraph(Filled("Identity number: {}", {Encoding::WriteNumberText(Encoding::IdentityNumberOf(served.identity))}),
                              CARD_PADDING, inner, inside, TEXT) +
             4;
    const std::string words = served.right == Encoding::MachineRight::Store
                                ? Filled("Keeps its backup here, up to {}.", {RoomWords(served.roomBytes)})
                              : served.right == Encoding::MachineRight::Checkpoint
                                ? Filled("Keeps here only which backup was the latest, up to {}.", {RoomWords(served.roomBytes)})
                                : std::string("May read the whole backup of that identity, for a while.");
    inner += _maker.Paragraph(words, CARD_PADDING, inner, inside, TEXT) + 4;
    if (served.usedBytes)
    {
      inner += _maker.Paragraph(*served.usedBytes != 0 ? Filled("It uses {} now.", {RoomWords(*served.usedBytes)})
                                                       : std::string("It never stored anything here. If its device has not added this node "
                                                                     "either, you can stop serving it."),
                                CARD_PADDING, inner, inside, QUIET) +
               4;
    }
    inner += 4;
    ButtonRow stop(_maker, CARD_PADDING, inner, inside);
    stop.Add({.control = Control::StopServing, .first = served.machine}, "Stop serving it …", ButtonLook::Danger);
    inner = stop.Below() + CARD_PADDING - 8;
    _maker.Resize(_width, inner);
    _maker.FillReserved(ground, Units(0, 0, _width, inner), 10, Palette::CARD);
    _maker.End();
    y += inner + GAP;
  }
  return y;
}

std::int32_t WorkspaceView::DrawRestore(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  using Encoding::BackupVerdict;
  std::int32_t y = MARGIN + _maker.Paragraph("What came back from the backup", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  if (!_workspace.restore)
  {
    say("This device didn’t come back from a backup.", QUIET);
    return y;
  }
  const Encoding::RecoveryState& restore = *_workspace.restore;
  const auto state = RestoreStateOf(restore.verdict);
  say(state ? StateWords(_workspace, {.kind = *state}) : std::string("The backup is being read"), BOLD);
  switch (restore.verdict)
  {
  case BackupVerdict::NotYet:
    say(restore.trouble == Encoding::BackupTrouble::None ? "What it holds comes to this device now." : TroubleWords(restore.trouble), TEXT);
    break;
  case BackupVerdict::Verified:
    say("Everything it holds is here, and no later backup was made.", TEXT);
    break;
  case BackupVerdict::Stale:
    say("Everything it holds is here. But a later backup was made, and that one was not found.", TEXT);
    break;
  case BackupVerdict::Incomplete:
    say("A part of it is gone or damaged. The rest is here.", TEXT);
    break;
  case BackupVerdict::Unknown:
    say("Everything that was found is here. But no node could say that this backup is the latest.", TEXT);
    break;
  }
  for (const Encoding::RecoveredDevice& device : restore.devices)
  {
    say(Filled("{}: backed up {}", {DeviceWords(_workspace, device.device), TimeWords(device.takenAtNanoseconds)}), QUIET);
  }
  for (const Crypto::Hash256& device : restore.suspended)
  {
    say(Filled("{} was suspended. What it backed up after that is left out.", {DeviceWords(_workspace, device)}), TEXT);
  }
  if (restore.withoutContentCount != 0)
  {
    say(WithoutContentWords(restore.withoutContentCount), TEXT);
  }
  if (restore.areLocksCut)
  {
    say("The node held more locks of the recovery key than this device takes. The one that opens may be missing.", TEXT);
  }
  if (restore.isReadOnly)
  {
    say("Until this is settled, this device only reads: nothing you do here is written, and it speaks to no other device.", TEXT);
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::ContinueFromBackup}, "Go on from it as it is …", ButtonLook::Danger);
    return row.Below();
  }
  const bool isAlone =
    std::ranges::none_of(_workspace.devices, [](const ShownDevice& _device) { return !_device.isThisDevice && !_device.isRemoved; });
  say("What to do next", BOLD);
  if (restore.verdict != BackupVerdict::NotYet && restore.lockRecordCount == 0)
  {
    say("No backup that was found brought a lock of the recovery key. What was encrypted for your lost devices alone doesn’t open again.",
        {.sizeUnits = 14, .weight = 700, .color = Palette::DANGER});
  }
  else if (_workspace.recoveryKey)
  {
    say("Open the recovery key, so that this device can open what was encrypted for the lost ones. It stays open for an hour at most. What "
        "wasn’t opened by then needs it again.",
        TEXT);
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::OpenRecoveryKeyPage}, "The recovery key");
    y = row.Below();
  }
  if (!isAlone)
  {
    say("Remove the devices you lost, on the page of your devices. Whoever has one can use its keys until then.", TEXT);
  }
  say(_workspace.backup && !_workspace.backup->nodes.empty()
        ? "This device makes its own backup now."
        : "This device itself isn’t backed up yet. Add a storage node on the page of its backup: also the one you came back from serves it "
          "only once it was added.",
      TEXT);
  return y;
}

std::int32_t WorkspaceView::DrawServing(ListMaker& _maker, const ShownServing& _serving, std::int32_t _y, std::int32_t _width) noexcept
{
  std::int32_t y = _y;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const auto type = [&](Control _field, std::string_view _hint, Control _act, std::string_view _label)
  {
    y = DrawField(_maker, _field, _hint, y, _width);
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = _act}, _label, ButtonLook::Main);
    row.Add({.control = Control::EndServing}, "Stop");
    y = row.Below();
  };
  switch (_serving.step)
  {
  case ServingStep::Number:
    say("At the device, choose “Add a storage node” on the page of its backup. Type this machine’s address there, and this number:", TEXT);
    say(DigitWords(_serving.number, 8), CODE);
    say("It is good for five minutes. The device then shows a code. Type that here.", TEXT);
    type(Control::DeviceCodeField, "The code, six digits", Control::TypeDeviceCode, "Compare");
    return y;
  case ServingStep::Waiting:
    say("Waiting for the device …", TEXT);
    break;
  case ServingStep::Asked:
    if (_serving.asked)
    {
      const Encoding::IntroducedDevice& asked = *_serving.asked;
      say("The code matches. This device asks:", TEXT);
      say(MachineWords(Encoding::NameOf(asked.keys).value_or(Crypto::Hash256{})), BOLD);
      say(asked.use == Encoding::NodeRole::Backup ? "To keep its backup here." : "To keep here only which backup was the latest.", TEXT);
      say(asked.sameIdentity.empty() ? Filled("It says it is of identity {}. This machine stores for no other device of that identity.",
                                              {ShortWords(asked.identity)})
                                     : Filled("It says it is of identity {}, for which {} already stores here.",
                                              {ShortWords(asked.identity), MachineWords(asked.sameIdentity.front())}),
          TEXT);
      if (asked.logSays == Encoding::HoldingWord::DoesNotName)
      {
        say("What this machine holds of that identity doesn’t name this device. That can be harmless, since it may be behind. If you don’t "
            "know the device, stop.",
            {.sizeUnits = 14, .weight = 700, .color = Palette::DANGER});
      }
      say("How much room does it get?", BOLD);
      type(Control::RoomField, "In gigabytes", Control::GiveRoom, "Give it room");
    }
    return y;
  case ServingStep::Listed:
    say("It has its room. Type this second number at the device:", TEXT);
    say(DigitWords(_serving.confirmation, 6), CODE);
    say("Only then does it send its backup here.", TEXT);
    break;
  case ServingStep::Ended:
    say("It has ended: the five minutes were over, or a code was wrong too often. If the device is on the list of this machine all the "
        "same, it has its "
        "room: stop serving it there if you don’t want that.",
        TEXT);
    break;
  case ServingStep::Removed:
    say("Refused. That device was removed from the identity it says it is of.", {.sizeUnits = 14, .weight = 700, .color = Palette::DANGER});
    break;
  }
  ButtonRow row(_maker, MARGIN, y, _width);
  row.Add({.control = Control::EndServing}, _serving.step == ServingStep::Waiting ? "Stop" : "Done", ButtonLook::Main);
  return row.Below();
}

} // namespace Neuron::Views
