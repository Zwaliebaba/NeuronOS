// Views/ComingBackPages.cpp
//
// What you write down for the day every device is lost, and what you type then (ADR-131, "What you write down"): the page
// of the device that shows the numbers and has them typed back, and the page of the empty machine that takes them.
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "Encoding/AddressText.h"
#include "Encoding/RecoveryNumbers.h"
#include "Views/NameWords.h"
#include "Views/PageParts.h"

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Neuron::Views
{
namespace
{

constexpr TextLook NUMBER{.sizeUnits = 20, .weight = 700, .color = Palette::INK};
constexpr TextLook BAD{.sizeUnits = 14, .weight = 700, .color = Palette::DANGER};
constexpr std::string_view NO_ADDRESS = "That is no address. One looks like 192.168.1.20:4100 or [2001:db8::4]:4100.";
constexpr std::string_view NO_IDENTITY_NUMBER =
  "The identity number has 25 letters and digits, and what you typed isn’t one. Look at each sign again.";

[[nodiscard]] std::string_view UseWords(Encoding::NodeRole _role) noexcept
{
  return _role == Encoding::NodeRole::Backup ? "The node with the backup" : "The node that knows which backup was the latest";
}

/// Why coming back ended, at the machine that has nothing but what was typed.
[[nodiscard]] std::string_view EndWords(const ShownComingBack& _comingBack) noexcept
{
  using Encoding::BackupTrouble;
  const bool isAtCheckpoint = _comingBack.troubleAt == Encoding::NodeRole::Checkpoint;
  switch (_comingBack.trouble)
  {
  case BackupTrouble::Unreachable:
    if (isAtCheckpoint)
    {
      return "The node that knows which backup was the latest did not answer. Is it on, and is its address right?";
    }
    if (_comingBack.troubleAt)
    {
      return "The node with the backup did not answer. Is it on, and is its address right?";
    }
    // It was found, so what failed is the reading. The node named the root keys that were offered to sign with.
    return "The node with the backup was found, and then gave nothing. It is gone, or it doesn’t take the signature. That need not be your "
           "security key’s fault: the node itself says which root keys it knows, and one that lies leaves yours out. Look at this "
           "machine’s "
           "clock too, and at your other storage node.";
  case BackupTrouble::NotYourNode:
    return isAtCheckpoint
             ? "What answered at the address of the node that knows which backup was the latest is not the one you wrote down. "
               "Either the address or the number is of another one, or somebody else answers in its place."
             : "What answered at the address of the node with the backup is not the one you wrote down. Either the address or the "
               "number is of another one, or somebody else answers in its place.";
  case BackupTrouble::Refused:
    return isAtCheckpoint
             ? "The node that knows which backup was the latest keeps nothing for an identity with the number you typed. The other one "
               "does."
             : "The node with the backup answered, but it keeps nothing for an identity with the number you typed. Look at the identity "
               "number again.";
  case BackupTrouble::Damaged:
    return "What the node holds is not the record of your identity, or the security key that signed is none of its root keys. Nothing was "
           "added. The node may be at fault, and not the key.";
  case BackupTrouble::StoreFailed:
    return "This machine could not keep what it needs to become your device. Is there room on its disk?";
  case BackupTrouble::None:
  case BackupTrouble::Full:
  case BackupTrouble::TooLarge:
  case BackupTrouble::Changing:
    break;
  }
  return "It ended early, and nothing was added. Begin again.";
}

} // namespace

bool IsWrittenDown(const ShownWorkspace& _workspace) noexcept
{
  const auto isThere = [&_workspace](const WorkspaceCore::WrittenDown& _thing)
  { return std::ranges::contains(_workspace.writtenDown, _thing); };
  // With the address that this device uses now: one that moved is on the paper where nobody is any more.
  return _workspace.backup && isThere({.thing = _workspace.backup->identity, .address = {}}) &&
         std::ranges::all_of(_workspace.backup->nodes,
                             [&isThere](const ShownNode& _node) { return isThere({.thing = _node.node, .address = _node.address}); });
}

// ── At a device ──

std::int32_t WorkspaceView::DrawNumbers(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  std::int32_t y = MARGIN + _maker.Paragraph("What to write down", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  if (!_workspace.backup || _workspace.backup->nodes.empty())
  {
    m_isCheckingNumbers = false;
    say("There is nothing to write down yet: this device has no storage node for its backup.", TEXT);
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::OpenBackup}, "Back");
    return row.Below();
  }
  const ShownBackup& backup = *_workspace.backup;
  if (m_isCheckingNumbers)
  {
    say("Type them back from your paper. That finds a slip now, while it can still be mended.", TEXT);
    const auto field = [&](const Target& _target, std::string_view _hint)
    {
      _maker.Field(_target, m_fields[_target], _hint, Units(MARGIN, y, std::min(_width, NUMBER_FIELD_WIDTH), FIELD_UNITS));
      y += FIELD_UNITS + 8;
    };
    field({.control = Control::PaperIdentityField}, "Your identity number");
    for (const ShownNode& node : backup.nodes)
    {
      const bool isBackup = node.role == Encoding::NodeRole::Backup;
      say(UseWords(node.role), BOLD);
      field({.control = Control::PaperAddressField, .first = node.node}, isBackup ? "Its address" : "The address of this one");
      field({.control = Control::PaperNodeField, .first = node.node}, isBackup ? "Its number" : "The number of this one");
    }
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::ComparePaper}, "Compare", ButtonLook::Main);
    row.Add({.control = Control::ShowNumbers}, "Show them again");
    return row.Below();
  }
  say("If you lose all your devices, you come back on an empty machine with a root key, its PIN and what is on this page. Write it on "
      "paper, and keep it away from your devices.",
      TEXT);
  say("Your identity number", BOLD);
  say(Encoding::WriteNumberText(Encoding::IdentityNumberOf(backup.identity)), NUMBER);
  for (const ShownNode& node : backup.nodes)
  {
    y += 8;
    say(UseWords(node.role), BOLD);
    say(Filled("Address: {}", {AddressWords(node.address)}), TEXT);
    say(Encoding::WriteNumberText(Encoding::NodeNumberOf(node.node)), NUMBER);
  }
  y += 8;
  say("Compare them with what the storage node shows on its own screen, and with another device of yours. A device that somebody else took "
      "over can show false ones, and a false identity number leads you into somebody else’s identity.",
      TEXT);
  say("They are no secret: they let nobody in without a root key. Who finds the paper learns where your storage nodes are.", QUIET);
  say("Give a storage node an address that stays the same. A router may hand out another one by itself, and then your paper leads nowhere. "
      "When the address changes, name the node to this device again and write the new one down.",
      TEXT);
  say("The identity number never changes. A node’s number does when NeuronCore is installed anew on it. Your other devices may have other "
      "storage nodes: each shows its own.",
      QUIET);
  ButtonRow row(_maker, MARGIN, y, _width);
  row.Add({.control = Control::CheckNumbers}, "I wrote them down", IsWrittenDown(_workspace) ? ButtonLook::Plain : ButtonLook::Main);
  row.Add({.control = Control::OpenBackup}, "Back");
  return row.Below();
}

void WorkspaceView::ComparePaper(const ShownBackup& _backup) noexcept
{
  const auto sayBad = [this](std::string_view _words, const Target& _field)
  {
    Say(std::string(_words), true);
    Focus(_field);
  };
  const Target identityField{.control = Control::PaperIdentityField};
  const auto identity = Encoding::ReadIdentityNumberText(m_fields[identityField].text);
  if (!identity)
  {
    sayBad(NO_IDENTITY_NUMBER, identityField);
    return;
  }
  if (*identity != Encoding::IdentityNumberOf(_backup.identity))
  {
    sayBad("That is a number, but not the one of your identity. Look at your paper, and then at the page again.", identityField);
    return;
  }
  NumbersCheckedWish wish{.things = {{.thing = _backup.identity, .address = {}}}};
  for (const ShownNode& node : _backup.nodes)
  {
    const Target addressField{.control = Control::PaperAddressField, .first = node.node};
    const Target numberField{.control = Control::PaperNodeField, .first = node.node};
    const auto address = Encoding::ReadAddressText(Trimmed(m_fields[addressField].text));
    if (!address)
    {
      sayBad(NO_ADDRESS, addressField);
      return;
    }
    if (*address != node.address)
    {
      sayBad("That is not the address this device uses for that node.", addressField);
      return;
    }
    if (Encoding::ReadNodeNumberText(m_fields[numberField].text) != Encoding::NodeNumberOf(node.node))
    {
      sayBad("That is not the number of that node. It has 20 letters and digits.", numberField);
      return;
    }
    wish.things.push_back({.thing = node.node, .address = node.address});
  }
  m_wish = std::move(wish);
  StopTyping();
  m_isCheckingNumbers = false;
  m_page = Page::Backup;
  m_main.at = 0;
}

// ── At a machine that is no device ──

std::int32_t WorkspaceView::DrawComingBack(ListMaker& _maker, const ShownMachine& _machine, std::int32_t _y, std::int32_t _width) noexcept
{
  using Encoding::RecoveryStage;
  std::int32_t y = _y;
  const auto say = [&](std::string_view _words, const TextLook& _look) { y += _maker.Paragraph(_words, MARGIN, y, _width, _look) + 8; };
  const auto act = [&](std::optional<Control> _main, std::string_view _label)
  {
    ButtonRow row(_maker, MARGIN, y, _width);
    if (_main)
    {
      row.Add({.control = *_main}, _label, ButtonLook::Main);
    }
    row.Add({.control = Control::StopComingBack}, "Stop");
    return row.Below();
  };
  const ShownComingBack comingBack = _machine.comingBack.value_or(ShownComingBack{});
  switch (comingBack.stage)
  {
  case RecoveryStage::FindingNodes:
    say(comingBack.hasCheckpoint ? "Looking for your two storage nodes …" : "Looking for your storage node …", TEXT);
    return act(std::nullopt, {});
  case RecoveryStage::AwaitingPermits:
    say(comingBack.hasCheckpoint ? "Your storage nodes are found, and their numbers are the ones you typed."
                                 : "Your storage node is found, and its number is the one you typed.",
        BOLD);
    say("Now a root key has to allow this machine to read the backup.", TEXT);
    return act(Control::LetRead, "Let it read …");
  case RecoveryStage::Reading:
    say("Reading who belongs to your identity …", TEXT);
    return act(std::nullopt, {});
  case RecoveryStage::AwaitingSignature:
    say("The node holds the record of your identity.", BOLD);
    say("Now add this machine to your devices, with the same root key. What the backup holds comes after that.", TEXT);
    return act(Control::BecomeDevice, "Add this machine …");
  case RecoveryStage::Adopting:
  case RecoveryStage::Restoring:
  case RecoveryStage::Done:
    say("This machine becomes your device.", BOLD);
    say("This window closes, and opens again with what comes back from the backup.", TEXT);
    return y;
  case RecoveryStage::Failed:
    say(EndWords(comingBack), BAD);
    if (comingBack.troubleAt == Encoding::NodeRole::Checkpoint)
    {
      say("You can go on without it by leaving its two fields empty. But then nobody notices when the backup is an old one, and whoever "
          "keeps "
          "this machine from reaching that node may want just that. Do it only if you know why it doesn’t answer.",
          TEXT);
    }
    break;
  case RecoveryStage::None:
    break;
  }
  say("Type what you wrote down. You need a root key and its PIN after that.", TEXT);
  const auto field = [&](Control _control, std::string_view _hint)
  {
    _maker.Field({.control = _control}, m_fields[{.control = _control}], _hint,
                 Units(MARGIN, y, std::min(_width, NUMBER_FIELD_WIDTH), FIELD_UNITS));
    y += FIELD_UNITS + 8;
  };
  field(Control::ComeIdentityField, "Your identity number");
  say(UseWords(Encoding::NodeRole::Backup), BOLD);
  field(Control::ComeBackupAddressField, "Its address");
  field(Control::ComeBackupNumberField, "Its number");
  say(UseWords(Encoding::NodeRole::Checkpoint), BOLD);
  field(Control::ComeCheckpointAddressField, "The address of this one");
  field(Control::ComeCheckpointNumberField, "The number of this one");
  say("If you have no second node, leave these two empty. Then nobody can say whether the backup is the latest one.", QUIET);
  ButtonRow row(_maker, MARGIN, y, _width);
  row.Add({.control = Control::ComeBack}, "Look for them", ButtonLook::Main);
  row.Add({.control = Control::StopComingBack}, "Back");
  return row.Below();
}

bool WorkspaceView::ReadWrittenDown() noexcept
{
  const auto sayBad = [this](std::string_view _words, Control _field)
  {
    Say(std::string(_words), true);
    Focus({.control = _field});
    return false;
  };
  const auto textOf = [this](Control _field) { return Trimmed(m_fields[{.control = _field}].text); };
  Encoding::AskBeginRecovery asked;
  const auto identity = Encoding::ReadIdentityNumberText(textOf(Control::ComeIdentityField));
  if (!identity)
  {
    return sayBad(NO_IDENTITY_NUMBER, Control::ComeIdentityField);
  }
  asked.identity = *identity;
  const auto readNode = [&](Control _address, Control _number) -> std::optional<Encoding::SoughtNode>
  {
    const auto address = Encoding::ReadAddressText(textOf(_address));
    if (!address)
    {
      static_cast<void>(sayBad(NO_ADDRESS, _address));
      return std::nullopt;
    }
    const auto number = Encoding::ReadNodeNumberText(textOf(_number));
    if (!number)
    {
      static_cast<void>(
        sayBad("The number of a node has 20 letters and digits, and what you typed isn’t one. Look at each sign again.", _number));
      return std::nullopt;
    }
    return Encoding::SoughtNode{.address = *address, .number = *number};
  };
  const auto backup = readNode(Control::ComeBackupAddressField, Control::ComeBackupNumberField);
  if (!backup)
  {
    return false;
  }
  asked.backup = *backup;
  if (!textOf(Control::ComeCheckpointAddressField).empty() || !textOf(Control::ComeCheckpointNumberField).empty())
  {
    asked.checkpoint = readNode(Control::ComeCheckpointAddressField, Control::ComeCheckpointNumberField);
    if (!asked.checkpoint)
    {
      return false;
    }
    if (asked.checkpoint->address == asked.backup.address || asked.checkpoint->number == asked.backup.number)
    {
      return sayBad("That is the same node twice. The two have to be two machines.", Control::ComeCheckpointAddressField);
    }
  }
  m_wish = ComeBackWish{.asked = asked};
  return true;
}

bool WorkspaceView::ActOnComingBack(Control _control, const ShownWorkspace& _workspace) noexcept
{
  const auto open = [this]
  {
    StopTyping();
    m_page = Page::Numbers;
    m_main.at = 0;
  };
  switch (_control)
  {
  case Control::OpenNumbers:
  case Control::ShowNumbers:
    m_isCheckingNumbers = false;
    open();
    return true;
  case Control::CheckNumbers:
    m_isCheckingNumbers = true;
    open();
    Focus({.control = Control::PaperIdentityField});
    return true;
  case Control::ComparePaper:
    if (_workspace.backup)
    {
      ComparePaper(*_workspace.backup);
    }
    return true;
  case Control::OpenComingBack:
    StopTyping();
    m_isComingBack = true;
    Focus({.control = Control::ComeIdentityField});
    return true;
  case Control::ComeBack:
    static_cast<void>(ReadWrittenDown());
    return true;
  case Control::LetRead:
    m_wish = LetReadWish{};
    return true;
  case Control::BecomeDevice:
    m_wish = BecomeDeviceWish{};
    return true;
  case Control::StopComingBack:
    m_wish = StopComingBackWish{};
    // Where something was under way, what was typed is there again for another try.
    if (!_workspace.machine || !_workspace.machine->comingBack || _workspace.machine->comingBack->stage == Encoding::RecoveryStage::Failed)
    {
      m_isComingBack = false;
      StopTyping();
    }
    return true;
  default:
    return false;
  }
}

} // namespace Neuron::Views
