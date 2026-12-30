// Views/WorkspaceView.cpp
#include "pch.h"
#include "Views/WorkspaceView.h"

#include "CoreLibrary/PlainText.h"
#include "Encoding/AddressText.h"
#include "Encoding/ServiceAnswer.h"
#include "Drawing/Utf8.h"
#include "Platform/Input.h"
#include "Views/NameWords.h"
#include "Views/PageParts.h"
#include "WorkspaceCore/Names.h"
#include "WorkspaceCore/Tasks.h"

#include <algorithm>
#include <cstddef>
#include <string_view>

namespace Neuron::Views
{
namespace
{

using Drawing::ItemState;
using Platform::Key;

constexpr std::uint32_t WINDOW_PANEL = 1;
constexpr std::uint32_t SIDE_PANEL = 2;
constexpr std::uint32_t TASKS_PANEL = 3;
constexpr std::uint32_t MAIN_PANEL = 4;

constexpr std::int32_t ROOM_WIDTH_MIN = 480;
constexpr std::int32_t ROOM_HEIGHT_MIN = 240;
constexpr std::int32_t SIDE_WIDTH = 280;
constexpr std::int32_t CONTENT_WIDTH_MAX = 900;
constexpr std::int32_t TASK_ROW = 54;
constexpr std::int32_t FRAME_HEIGHT = 340;
constexpr std::int32_t NOTICE_UNITS = 40;

struct Tones
{
  Drawing::Color ground;
  Drawing::Color ink;
};

[[nodiscard]] Tones TonesOf(StateKind _kind) noexcept
{
  switch (_kind)
  {
  case StateKind::ReadyOffline:
  case StateKind::RestoreVerified:
    return {Palette::GOOD_SOFT, Palette::GOOD};
  case StateKind::NotYetSynced:
  case StateKind::NotConfirmed:
  case StateKind::NotAvailableOffline:
  case StateKind::NotReadyOffline:
  case StateKind::Pending:
  case StateKind::BackupAge:
    return {Palette::NEUTRAL_SOFT, Palette::INK};
  case StateKind::WaitingForApproval:
    return {Palette::SOFT, Palette::ACTION};
  case StateKind::HeldForReview:
  case StateKind::Suspended:
  case StateKind::Removed:
  case StateKind::Forked:
  case StateKind::WrongClock:
  case StateKind::NeedsChecking:
  case StateKind::Contested:
  case StateKind::RestoreStale:
  case StateKind::RestoreIncomplete:
  case StateKind::RestoreUnknown:
  case StateKind::BackupFailed:
  case StateKind::Unreadable:
    break;
  }
  return {Palette::DANGER_SOFT, Palette::DANGER};
}

/// Marks beside each other, and on the next row where there is no room. Returns the height they take.
[[nodiscard]] std::int32_t DrawStates(ListMaker& _maker, const ShownWorkspace& _workspace, const std::vector<ShownState>& _states,
                                      std::int32_t _x, std::int32_t _y, std::int32_t _width) noexcept
{
  if (_states.empty())
  {
    return 0;
  }
  std::int32_t x = 0;
  std::int32_t y = 0;
  for (const ShownState& state : _states)
  {
    const std::string words = StateWords(_workspace, state);
    const std::int32_t width = WidthAtMost(words, 12, 700) + 16;
    if (x != 0 && x + width > _width)
    {
      x = 0;
      y += MARK_UNITS + 6;
    }
    const Tones tones = TonesOf(state.kind);
    x += _maker.Mark(words, _x + x, _y + y, tones.ground, tones.ink) + 6;
  }
  return y + MARK_UNITS + 6;
}

[[nodiscard]] bool IsField(Control _control) noexcept
{
  return _control == Control::NewTaskField || _control == Control::GoalField || _control == Control::NameField ||
         _control == Control::NodeAddressField || _control == Control::NodeNumberField || _control == Control::NodeConfirmationField ||
         _control == Control::DeviceCodeField || _control == Control::RoomField || _control == Control::JoinAddressField ||
         _control == Control::JoinNumberField || _control == Control::SecondNumberField || _control == Control::JoinCodeField ||
         _control == Control::RegionField || _control == Control::CostField || _control == Control::PaperIdentityField ||
         _control == Control::PaperAddressField || _control == Control::PaperNodeField || _control == Control::ComeIdentityField ||
         _control == Control::ComeBackupAddressField || _control == Control::ComeBackupNumberField ||
         _control == Control::ComeCheckpointAddressField || _control == Control::ComeCheckpointNumberField;
}

/// What is typed into a field is done with this, so that Enter does it too.
[[nodiscard]] Control ActOf(Control _field) noexcept
{
  switch (_field)
  {
  case Control::NewTaskField:
    return Control::CreateTask;
  case Control::GoalField:
    return Control::SaveGoal;
  case Control::NodeAddressField:
  case Control::NodeNumberField:
    return Control::AskNode;
  case Control::NodeConfirmationField:
    return Control::ConfirmNode;
  case Control::DeviceCodeField:
    return Control::TypeDeviceCode;
  case Control::RoomField:
    return Control::GiveRoom;
  case Control::JoinAddressField:
  case Control::JoinNumberField:
    return Control::AskToJoin;
  case Control::SecondNumberField:
    return Control::BringSecondNumber;
  case Control::JoinCodeField:
    return Control::TypeJoinCode;
  case Control::RegionField:
    return Control::SaveRegion;
  case Control::CostField:
    return Control::SaveCost;
  case Control::PaperIdentityField:
  case Control::PaperAddressField:
  case Control::PaperNodeField:
    return Control::ComparePaper;
  case Control::ComeIdentityField:
  case Control::ComeBackupAddressField:
  case Control::ComeBackupNumberField:
  case Control::ComeCheckpointAddressField:
  case Control::ComeCheckpointNumberField:
    return Control::ComeBack;
  default:
    return Control::SaveName;
  }
}

/// Whole gigabytes, as they are counted on a disk's box.
[[nodiscard]] std::optional<std::uint64_t> ReadRoom(std::string_view _text) noexcept
{
  std::uint64_t value = 0;
  for (const char character : _text)
  {
    if (character < '0' || character > '9' || _text.size() > 5)
    {
      return std::nullopt;
    }
    value = value * 10 + static_cast<std::uint64_t>(character - '0');
  }
  return value == 0 ? std::nullopt : std::optional(value * ROOM_UNIT_BYTES);
}

[[nodiscard]] std::string_view NodeRefusalWords(std::uint32_t _detail) noexcept
{
  switch (static_cast<Encoding::ServiceDetail>(_detail))
  {
  case Encoding::ServiceDetail::NodeKeysRefused:
    return "What answered there is one of your own devices, or shows keys that your devices don’t accept. It can’t be your storage node.";
  case Encoding::ServiceDetail::NodeIsOutside:
    return "You wrote that machine down as one that isn’t yours. It can’t be your storage node as long as it is on that list.";
  case Encoding::ServiceDetail::NodeHasOtherUse:
    return "That node already does the other of the two. The backup and the note of which one was the latest have to be on two machines.";
  default:
    return "What answered there can’t be your storage node.";
  }
}

[[nodiscard]] std::string_view RoleWords(const ShownDevice& _device) noexcept
{
  switch (_device.role)
  {
  case Encoding::DeviceRole::Cache:
    return "Keeps a part of your work";
  case Encoding::DeviceRole::Node:
    return "A node: runs what you let it run";
  case Encoding::DeviceRole::Home:
    break;
  }
  return _device.isInteractive ? "Keeps all your work, and you sit at it" : "Keeps all your work";
}

[[nodiscard]] bool MayHost(const ShownDevice& _device) noexcept
{
  return !_device.isRemoved && !_device.isSuspended;
}

} // namespace

void WorkspaceView::SetRoom(const Room& _room) noexcept
{
  // In a window that is smaller, the rest is outside it.
  m_room = {.width = std::max(_room.width, ROOM_WIDTH_MIN), .height = std::max(_room.height, ROOM_HEIGHT_MIN)};
}

void WorkspaceView::CloseApp() noexcept
{
  m_app.reset();
}

void WorkspaceView::Say(std::string _words, bool _isBad) noexcept
{
  m_words = std::move(_words);
  m_isBadNews = _isBad;
}

void WorkspaceView::OpenTask(const Crypto::Hash256& _task) noexcept
{
  if (m_task != _task)
  {
    m_app.reset();
  }
  m_task = _task;
  m_isTaskAwaited = true;
  m_page = Page::Task;
  m_main.at = 0;
  StopTyping();
}

std::optional<WorkspaceWish> WorkspaceView::TakeWish() noexcept
{
  return std::exchange(m_wish, std::nullopt);
}

WorkspaceView::Scroll& WorkspaceView::ScrollOf(std::uint32_t _panel) noexcept
{
  return _panel == SIDE_PANEL || _panel == TASKS_PANEL ? m_side : m_main;
}

std::uint32_t WorkspaceView::NumberOfText(const std::string& _text) noexcept
{
  const auto found = std::ranges::find(m_texts, _text);
  const auto number = static_cast<std::uint32_t>(found - m_texts.begin());
  if (found == m_texts.end())
  {
    m_texts.push_back(_text);
  }
  return number;
}

const std::string* WorkspaceView::TextOf(std::uint32_t _number) const noexcept
{
  return _number < m_texts.size() ? &m_texts[_number] : nullptr;
}

// ── Drawing ──

std::optional<WorkspacePicture> WorkspaceView::Draw(const ShownWorkspace& _workspace) noexcept
{
  if (m_task && FindTask(_workspace, *m_task) != nullptr)
  {
    m_isTaskAwaited = false;
  }
  else if (_workspace.isLoaded && !m_isTaskAwaited)
  {
    m_task.reset();
  }
  if (!m_task && !_workspace.tasks.empty())
  {
    m_task = _workspace.tasks.front().task;
  }
  // Nobody can write before it is settled, so it is the first thing that is seen.
  if (_workspace.restore && _workspace.restore->isReadOnly && !std::exchange(m_isRestoreSeen, true))
  {
    m_page = Page::Restore;
  }
  if (!_workspace.lock)
  {
    m_typedForLock.Wipe();
    m_isLockSeen = false;
  }
  else if (!std::exchange(m_isLockSeen, true))
  {
    Focus({.control = Control::LockPinField});
  }
  // A second time where what is there now is shorter than what was scrolled to.
  for (int pass = 0;; ++pass)
  {
    WorkspacePicture picture;
    ListMaker maker(m_numbers);
    maker.SetFocus(m_focus, m_pointed);
    maker.Begin({.control = Control::Panel, .number = WINDOW_PANEL}, Units(0, 0, m_room.width, m_room.height),
                Plain(Drawing::Role::Window, "Neuron OS"));
    maker.Fill(Units(0, 0, m_room.width, m_room.height), 0, Palette::GROUND);
    // A machine that is no device of anyone's has no tasks beside it, and a locked device shows none.
    const bool isAlone = _workspace.machine || _workspace.lock;
    const std::int32_t side = isAlone ? 0 : std::min(SIDE_WIDTH, m_room.width / 2);
    if (!isAlone)
    {
      DrawSide(maker, _workspace, side);
    }
    DrawMain(maker, _workspace, side, picture);
    maker.End();
    m_stops = maker.Stops();
    const std::int32_t sideMost = std::max(0, m_side.content - m_side.visible);
    const std::int32_t mainMost = std::max(0, m_main.content - m_main.visible);
    if (pass == 0 && (m_side.at > sideMost || m_main.at > mainMost))
    {
      m_side.at = std::min(m_side.at, sideMost);
      m_main.at = std::min(m_main.at, mainMost);
      continue;
    }
    auto list = maker.Take();
    if (!list)
    {
      return std::nullopt;
    }
    picture.list = *std::move(list);
    return picture;
  }
}

void WorkspaceView::DrawSide(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  _maker.Begin({.control = Control::Panel, .number = SIDE_PANEL}, Units(0, 0, _width, m_room.height),
               Plain(Drawing::Role::Group, "Your tasks", ItemState::CLIPS));
  _maker.Fill(Units(0, 0, _width, m_room.height), 0, Palette::SIDE);
  const std::int32_t inside = _width - 32;
  _maker.Line("YOUR TASKS", 16, 18, inside, SECTION);
  const Target field{.control = Control::NewTaskField};
  constexpr std::string_view ADD = "Add";
  const std::int32_t addWidth = WidthAtMost(ADD, 14, 700) + 24;
  _maker.Field(field, m_fields[field], "A new task", Units(16, 42, inside - addWidth - 8, FIELD_UNITS));
  _maker.Button({.control = Control::CreateTask}, ADD, 16 + inside - addWidth, 44, ButtonLook::Main);

  const std::int32_t top = 92;
  const bool isReadOnly = _workspace.restore && _workspace.restore->isReadOnly;
  const std::int32_t foot = (isReadOnly ? 3 : 2) * (BUTTON_UNITS + 8) + 16;
  const std::int32_t height = std::max(0, m_room.height - top - foot);
  m_side.top = top;
  m_side.visible = height;
  _maker.Begin(
    {.control = Control::Panel, .number = TASKS_PANEL}, Units(0, top, _width, height),
    {.role = Drawing::Role::List, .states = ItemState::CLIPS, .name = "Tasks", .value = {}, .scrollUnits = m_side.at, .contentUnits = 0});
  std::int32_t y = 0;
  for (const ShownTask& task : _workspace.tasks)
  {
    const Target target{.control = Control::OpenTask, .first = task.task};
    const bool isOpen = m_page == Page::Task && m_task == task.task;
    const std::string words = TaskWords(task);
    _maker.Begin(target, Units(8, y, _width - 16, TASK_ROW),
                 Plain(Drawing::Role::ListItem, words, ItemState::ACTIONABLE | ItemState::FOCUSABLE | (isOpen ? ItemState::SELECTED : 0u)));
    if (isOpen || m_pointed == target)
    {
      _maker.Fill(Units(0, 0, _width - 16, TASK_ROW - 4), 8, isOpen ? Palette::CARD : Palette::SOFT);
    }
    _maker.Line(words, 10, 7, _width - 36, task.isFinished ? TextLook{.sizeUnits = 15, .weight = 400, .color = Palette::QUIET} : BOLD);
    // The first thing that stands out on it. All of them are on the task itself.
    std::string under = task.isFinished ? "Finished" : task.isSensitive ? "Sensitive" : "Not sensitive";
    std::size_t marked =
      task.states.size() - static_cast<std::size_t>(std::ranges::count(task.states, StateKind::ReadyOffline, &ShownState::kind));
    for (const ShownObject& object : task.objects)
    {
      marked += object.states.size();
    }
    under += Filled(" · {} {}", {std::to_string(task.objects.size()), task.objects.size() == 1 ? "object" : "objects"});
    if (marked != 0)
    {
      under += Filled(" · {} to look at", {std::to_string(marked)});
    }
    if (_workspace.package.step == PackageStep::Arrived && _workspace.package.task == task.task)
    {
      under = "An app waits for you";
    }
    _maker.Line(under, 10, 28, _width - 36, QUIET);
    if (m_focus == target)
    {
      _maker.Border(Units(0, 0, _width - 16, TASK_ROW - 4), 8, Palette::INK, 2);
    }
    _maker.End();
    y += TASK_ROW;
  }
  // The list itself is an object like any other.
  y += DrawStates(_maker, _workspace, _workspace.states, 16, y + 8, inside);
  if (_workspace.tasks.empty())
  {
    y += _maker.Paragraph(_workspace.isLoaded ? "Nothing here yet. Write above what you want to get done." : "Reading your workspace …", 16,
                          y + 8, inside, QUIET);
  }
  _maker.SetContent(y);
  _maker.End();
  m_side.content = y;

  const std::int32_t footTop = m_room.height - foot + 8;
  _maker.Button({.control = Control::OpenNames}, "Names", 16, footTop, m_page == Page::Names ? ButtonLook::Main : ButtonLook::Plain);
  _maker.Button({.control = Control::OpenDevices}, "Your devices", 16, footTop + BUTTON_UNITS + 8,
                m_page == Page::Devices || m_page == Page::Description || m_page == Page::Backup || m_page == Page::AddNode ||
                    m_page == Page::AddDevice || m_page == Page::RecoveryKey || m_page == Page::RootKey || m_page == Page::Switch
                  ? ButtonLook::Main
                  : ButtonLook::Plain);
  if (isReadOnly)
  {
    _maker.Button({.control = Control::OpenRestore}, "Only reading …", 16, footTop + 2 * (BUTTON_UNITS + 8),
                  m_page == Page::Restore ? ButtonLook::Main : ButtonLook::Danger);
  }
  _maker.End();
}

void WorkspaceView::DrawMain(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _left,
                             WorkspacePicture& _outPicture) noexcept
{
  const std::int32_t noticeHeight = m_words.empty() ? 0 : NOTICE_UNITS;
  const std::int32_t panelWidth = m_room.width - _left;
  const std::int32_t stepHeight = _workspace.keyStep ? KeyStepHeight(*_workspace.keyStep, panelWidth) : 0;
  const std::int32_t height = std::max(0, m_room.height - noticeHeight - stepHeight);
  const std::int32_t width = std::min(panelWidth - 2 * MARGIN, CONTENT_WIDTH_MAX);
  m_main.top = 0;
  m_main.visible = height;
  _maker.Begin(
    {.control = Control::Panel, .number = MAIN_PANEL}, Units(_left, 0, panelWidth, height),
    {.role = Drawing::Role::Group, .states = ItemState::CLIPS, .name = {}, .value = {}, .scrollUnits = m_main.at, .contentUnits = 0});
  std::int32_t content = 0;
  switch (_workspace.lock ? Page::Lock : _workspace.machine ? Page::Machine : m_page)
  {
  case Page::Lock:
    if (_workspace.lock)
    {
      content = DrawLock(_maker, *_workspace.lock, width);
    }
    break;
  case Page::Machine:
    if (_workspace.machine)
    {
      content = DrawMachine(_maker, *_workspace.machine, width);
    }
    break;
  case Page::Names:
    content = DrawNames(_maker, _workspace, width);
    break;
  case Page::Devices:
    content = DrawDevices(_maker, _workspace, width);
    break;
  case Page::Description:
  {
    // Where the device is gone meanwhile, the list of them.
    const ShownDevice* const described = m_described ? FindDevice(_workspace, *m_described) : nullptr;
    content = described != nullptr ? DrawDescription(_maker, _workspace, *described, width) : DrawDevices(_maker, _workspace, width);
    break;
  }
  case Page::Backup:
    content = DrawBackup(_maker, _workspace, width);
    break;
  case Page::AddNode:
    content = DrawAddNode(_maker, _workspace, width);
    break;
  case Page::Numbers:
    content = DrawNumbers(_maker, _workspace, width);
    break;
  case Page::Restore:
    content = DrawRestore(_maker, _workspace, width);
    break;
  case Page::AddDevice:
    content = DrawAddDevice(_maker, _workspace, width);
    break;
  case Page::RecoveryKey:
    content = DrawRecoveryKey(_maker, _workspace, width);
    break;
  case Page::RootKey:
    content = m_rootKey ? DrawRootKey(_maker, _workspace, *m_rootKey, width) : DrawDevices(_maker, _workspace, width);
    break;
  case Page::Switch:
    content = _workspace.rootKeySwitch ? DrawSwitch(_maker, _workspace, *_workspace.rootKeySwitch, m_switchEventsAt, width)
                                       : DrawDevices(_maker, _workspace, width);
    break;
  case Page::Task:
    if (const ShownTask* task = m_task ? FindTask(_workspace, *m_task) : nullptr)
    {
      content = DrawTask(_maker, _workspace, *task, width, _outPicture);
    }
    else if (_workspace.isLoaded && !m_task)
    {
      content = MARGIN + _maker.Paragraph("Your workspace is empty", MARGIN, MARGIN, width, TITLE);
      content += _maker.Paragraph("A task holds what you want to get done, with everything that belongs to it. It is on all your devices.",
                                  MARGIN, content + 8, width, TEXT);
    }
    break;
  }
  content += MARGIN;
  _maker.SetContent(content);
  _maker.End();
  m_main.content = content;
  if (noticeHeight != 0)
  {
    _maker.Begin({.control = Control::Card}, Units(_left, height, panelWidth, noticeHeight),
                 Plain(m_isBadNews ? Drawing::Role::Alert : Drawing::Role::Status, m_words));
    _maker.Fill(Units(0, 0, panelWidth, noticeHeight), 0, m_isBadNews ? Palette::DANGER_SOFT : Palette::SOFT);
    _maker.Line(m_words, MARGIN, 10, panelWidth - 2 * MARGIN,
                {.sizeUnits = 14, .weight = 700, .color = m_isBadNews ? Palette::DANGER : Palette::ACTION});
    _maker.End();
  }
  if (_workspace.keyStep)
  {
    DrawKeyStep(_maker, *_workspace.keyStep, _left, height + noticeHeight, panelWidth);
  }
}

std::int32_t WorkspaceView::DrawNaming(ListMaker& _maker, const ShownWorkspace& _workspace, const Crypto::Hash256& _target, std::int32_t _y,
                                       std::int32_t _width) noexcept
{
  if (m_naming != _target)
  {
    return 0;
  }
  const Target field{.control = Control::NameField, .first = _target};
  const std::int32_t fieldWidth = std::clamp(_width - 200, 120, 320);
  _maker.Field(field, m_fields[field], "A name for it", Units(CARD_PADDING, _y, fieldWidth, FIELD_UNITS));
  ButtonRow row(_maker, CARD_PADDING + fieldWidth + 8, _y + 2, _width - fieldWidth - 2 * CARD_PADDING - 8);
  row.Add({.control = Control::SaveName, .first = _target}, "Save", ButtonLook::Main);
  row.Add({.control = Control::Cancel}, "Cancel");
  std::int32_t y = std::max(row.Below(), _y + FIELD_UNITS + 8);
  ButtonRow old(_maker, CARD_PADDING, y, _width - 2 * CARD_PADDING);
  for (const ShownName& name : _workspace.names)
  {
    if (std::ranges::contains(name.targets, _target))
    {
      old.Add({.control = Control::ClearName, .first = _target, .number = NumberOfText(name.name)},
              Filled("Drop “{}”", {Readable(name.name)}));
    }
  }
  y = old.Below();
  return y - _y;
}

std::int32_t WorkspaceView::DrawTask(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task, std::int32_t _width,
                                     WorkspacePicture& _outPicture) noexcept
{
  std::int32_t y = MARGIN;
  const Target goalField{.control = Control::GoalField, .first = _task.task};
  if (m_isChangingGoal)
  {
    _maker.Field(goalField, m_fields[goalField], "What do you want to get done?", Units(MARGIN, y, _width, FIELD_UNITS));
    y += FIELD_UNITS + 8;
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::SaveGoal, .first = _task.task}, "Save", ButtonLook::Main);
    row.Add({.control = Control::Cancel}, "Cancel");
    y = row.Below();
  }
  else if (_task.goals.size() > 1)
  {
    // Written apart on two devices. Both stand here until one is chosen.
    y +=
      _maker.Paragraph("This goal was written on two devices while they were apart. Which one do you mean?", MARGIN, y, _width, TEXT) + 8;
    const auto count = static_cast<std::int32_t>(std::min<std::size_t>(_task.goals.size(), 3));
    const std::int32_t cardWidth = (_width - (count - 1) * GAP) / count;
    std::int32_t tallest = 0;
    for (const std::string& goal : _task.goals)
    {
      tallest = std::max(tallest, LinesAtMost(goal, cardWidth - 2 * CARD_PADDING, BOLD) * LineHeight(BOLD.sizeUnits));
    }
    const std::int32_t cardHeight = tallest + BUTTON_UNITS + 3 * CARD_PADDING;
    for (std::uint32_t index = 0; index < _task.goals.size(); ++index)
    {
      const auto column = static_cast<std::int32_t>(index) % count;
      const auto line = static_cast<std::int32_t>(index) / count;
      _maker.Begin({.control = Control::Card, .first = _task.task, .number = index + 1},
                   Units(MARGIN + column * (cardWidth + GAP), y + line * (cardHeight + GAP), cardWidth, cardHeight),
                   Plain(Drawing::Role::Group, Readable(_task.goals[index])));
      _maker.Fill(Units(0, 0, cardWidth, cardHeight), 10, Palette::CARD);
      static_cast<void>(_maker.Paragraph(Readable(_task.goals[index]), CARD_PADDING, CARD_PADDING, cardWidth - 2 * CARD_PADDING, BOLD));
      _maker.Button({.control = Control::KeepGoal, .first = _task.task, .number = NumberOfText(_task.goals[index])}, "Keep this one",
                    CARD_PADDING, cardHeight - CARD_PADDING - BUTTON_UNITS, ButtonLook::Plain);
      _maker.End();
    }
    y += ((static_cast<std::int32_t>(_task.goals.size()) - 1) / count + 1) * (cardHeight + GAP);
  }
  else
  {
    y += _maker.Paragraph(TaskWords(_task), MARGIN, y, _width, TITLE) + 8;
  }

  // How the task stands, and what can be done with it.
  const Tones tones = _task.isSensitive ? Tones{Palette::SOFT, Palette::ACTION} : Tones{Palette::NEUTRAL_SOFT, Palette::INK};
  std::int32_t x = MARGIN + _maker.Mark(_task.isSensitive ? "Sensitive" : "Not sensitive", MARGIN, y, tones.ground, tones.ink) + 6;
  if (_task.isFinished)
  {
    x += _maker.Mark("Finished", x, y, Palette::GOOD_SOFT, Palette::GOOD) + 6;
  }
  if (!_task.isDecidedHere)
  {
    _maker.Line(Filled("Decided on {}", {DeviceWords(_workspace, _task.decidedBy)}), x + 4, y + 3, MARGIN + _width - x - 4, QUIET);
  }
  y += MARK_UNITS + 8;
  y += DrawStates(_maker, _workspace, _task.states, MARGIN, y, _width);
  ButtonRow row(_maker, MARGIN, y, _width);
  if (_task.goals.size() < 2 && !m_isChangingGoal)
  {
    row.Add({.control = Control::StartGoal, .first = _task.task}, "Change the goal");
  }
  row.Add({.control = _task.isFinished ? Control::ReopenTask : Control::FinishTask, .first = _task.task},
          _task.isFinished ? "Open it again" : "Mark finished");
  if (_task.isDecidedHere)
  {
    row.Add({.control = _task.isSensitive ? Control::MarkNotSensitive : Control::MarkSensitive, .first = _task.task},
            _task.isSensitive ? "Mark not sensitive …" : "Mark sensitive …");
    if (_task.isSensitive && std::ranges::contains(_task.states, ShownState{.kind = StateKind::WaitingForApproval}))
    {
      row.Add({.control = Control::MarkSensitive, .first = _task.task}, "Leave it sensitive …");
    }
  }
  y = row.Below() + 12;

  // Before the objects: what someone opens a task for is mostly in here, and a frame below them is out of sight.
  y = DrawApps(_maker, _workspace, _task, y, _width);
  if (const ShownView* open = m_app ? FindView(_task, *m_app) : nullptr; open != nullptr && CanBeOpened(*open))
  {
    const Target frame{.control = Control::AppFrame, .first = open->app, .second = _task.task};
    _maker.Fill(Units(MARGIN, y, _width, FRAME_HEIGHT), 0, Palette::CARD);
    _maker.Border(Units(MARGIN - 1, y - 1, _width + 2, FRAME_HEIGHT + 2), 0, Palette::QUIET);
    _maker.Begin(frame, Units(MARGIN, y, _width, FRAME_HEIGHT), Plain(Drawing::Role::Group, "An app", ItemState::CLIPS));
    _maker.End();
    _outPicture.frameItem = m_numbers.NumberOf(frame);
    _outPicture.app = m_app;
    _outPicture.task = _task.task;
    _outPicture.frame = {.width = _width, .height = FRAME_HEIGHT};
    y += FRAME_HEIGHT + GAP;
  }

  _maker.Line("OBJECTS", MARGIN, y, _width, SECTION);
  y += 24;
  if (_task.objects.empty())
  {
    y += _maker.Paragraph("Nothing belongs to this task yet.", MARGIN, y, _width, QUIET) + 8;
  }
  for (const ShownObject& object : _task.objects)
  {
    y += DrawObject(_maker, _workspace, _task, object, y, _width) + GAP;
  }
  return y;
}

std::int32_t WorkspaceView::DrawObject(ListMaker& _maker, const ShownWorkspace& _workspace, const ShownTask& _task,
                                       const ShownObject& _object, std::int32_t _y, std::int32_t _width) noexcept
{
  const std::int32_t inside = _width - 2 * CARD_PADDING;
  const Target card{.control = Control::Card, .first = _object.object, .second = _task.task};
  _maker.Begin(card, Units(MARGIN, _y, _width, 1), Plain(Drawing::Role::Group, ObjectWords(_workspace, _object)));
  // Under everything on the card, whose height is known at the end.
  const std::size_t ground = _maker.Reserve();
  std::int32_t y = CARD_PADDING;
  const bool hasName = !NamesOf(_workspace, _object.object).empty();
  _maker.Line(ObjectWords(_workspace, _object), CARD_PADDING, y, inside, BOLD);
  y += LineHeight(BOLD.sizeUnits) + 2;
  std::string under = hasName ? Filled("{} {}", {KindWords(_object), ShortWords(_object.object)}) : std::string("It has no name yet");
  if (_object.ownedBy)
  {
    const ShownTask* owner = FindTask(_workspace, *_object.ownedBy);
    under += Filled(" · belongs to {}", {owner != nullptr ? Filled("“{}”", {TaskWords(*owner)}) : "another task"});
  }
  _maker.Line(under, CARD_PADDING, y, inside, QUIET);
  y += LineHeight(QUIET.sizeUnits) + 8;
  y += DrawStates(_maker, _workspace, _object.states, CARD_PADDING, y, inside);

  for (const ShownHosting& hosting : _object.hostings)
  {
    constexpr std::string_view STOP = "Stop …";
    const std::int32_t stopWidth = _task.isDecidedHere ? WidthAtMost(STOP, 14, 700) + 24 : 0;
    _maker.Line(Filled("Runs on {} until {}{}", {DeviceWords(_workspace, hosting.host), TimeWords(hosting.expiresAtNanoseconds),
                                                 hosting.isByApproval ? ", as you approved" : ""}),
                CARD_PADDING, y + 6, inside - stopWidth - 8, TEXT);
    if (stopWidth != 0)
    {
      _maker.Button({.control = Control::StopHosting, .first = _object.object, .second = hosting.host}, STOP,
                    CARD_PADDING + inside - stopWidth, y, ButtonLook::Danger);
    }
    y += BUTTON_UNITS + 6;
  }
  y = DrawPlacement(_maker, _workspace, _object, y, inside);
  const std::int32_t naming = DrawNaming(_maker, _workspace, _object.object, y, _width);
  y += naming;
  ButtonRow row(_maker, CARD_PADDING, y, inside);
  if (naming == 0)
  {
    row.Add({.control = Control::StartNaming, .first = _object.object}, hasName ? "Names …" : "Give it a name");
  }
  for (const ShownState& state : _object.states)
  {
    if (state.kind == StateKind::WaitingForApproval && _task.isDecidedHere &&
        !std::ranges::contains(_object.hostings, state.device, &ShownHosting::host))
    {
      row.Add({.control = Control::StopHosting, .first = _object.object, .second = state.device},
              Filled("Leave it stopped on {} …", {DeviceWords(_workspace, state.device)}));
    }
  }
  if (_object.isActive && _task.isDecidedHere && !_object.ownedBy)
  {
    for (const ShownDevice& device : _workspace.devices)
    {
      // The broker refuses any other place for an object that one device decides, and it would only say so after the
      // person has approved it.
      const bool isItsPlace = !_object.hasOnePlace || device.isThisDevice;
      if (isItsPlace && MayHost(device) && !std::ranges::contains(_object.hostings, device.device, &ShownHosting::host))
      {
        row.Add({.control = Control::Host, .first = _object.object, .second = device.device},
                Filled("Let {} run it{}", {DeviceWords(_workspace, device.device),
                                           device.role == Encoding::DeviceRole::Node && _task.isSensitive ? " …" : ""}));
      }
    }
  }
  y = row.Below() + CARD_PADDING - 8;
  _maker.Resize(_width, y);
  _maker.FillReserved(ground, Units(0, 0, _width, y), 10, Palette::CARD);
  _maker.End();
  return y;
}

std::int32_t WorkspaceView::DrawNames(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  std::int32_t y = MARGIN + _maker.Paragraph("Names", MARGIN, MARGIN, _width, TITLE) + 4;
  y += _maker.Paragraph("The names you gave, on every device of yours. A name says what something is to you, and allows nothing.", MARGIN,
                        y, _width, QUIET) +
       12;
  const auto wordsOf = [&_workspace](const Crypto::Hash256& _target) -> std::string
  {
    if (const ShownDevice* device = FindDevice(_workspace, _target))
    {
      return Filled("{} {}", {device->role == Encoding::DeviceRole::Node ? "Node" : "Device", ShortWords(_target)});
    }
    if (const ShownTask* task = FindTask(_workspace, _target))
    {
      return Filled("Task: {}", {TaskWords(*task)});
    }
    for (const ShownTask& task : _workspace.tasks)
    {
      const auto found = std::ranges::find(task.objects, _target, &ShownObject::object);
      if (found != task.objects.end())
      {
        return Filled("{} {} in “{}”", {KindWords(*found), ShortWords(_target), TaskWords(task)});
      }
      if (std::ranges::contains(task.apps, _target))
      {
        return Filled("App {} in “{}”", {ShortWords(_target), TaskWords(task)});
      }
    }
    return Filled("Something that is in none of your tasks, {}", {ShortWords(_target)});
  };
  for (const ShownName& name : _workspace.names)
  {
    if (name.targets.size() == 1)
    {
      _maker.Line(Filled("“{}”", {Readable(name.name)}), MARGIN, y, _width / 3 - 8, BOLD);
      _maker.Line(wordsOf(name.targets.front()), MARGIN + _width / 3, y + 1, _width - _width / 3, TEXT);
      y += 30;
      continue;
    }
    // One name for several things, given apart. Side by side, and nothing is chosen for you.
    y += 4;
    y += _maker.Paragraph(Filled("“{}” leads to {} things. It was given on devices that were apart. Which one do you mean?",
                                 {Readable(name.name), std::to_string(name.targets.size())}),
                          MARGIN, y, _width, BOLD) +
         8;
    const auto count = static_cast<std::int32_t>(std::min<std::size_t>(name.targets.size(), 3));
    const std::int32_t cardWidth = (_width - (count - 1) * GAP) / count;
    std::int32_t tallest = 0;
    for (const Crypto::Hash256& target : name.targets)
    {
      tallest = std::max(tallest, LinesAtMost(wordsOf(target), cardWidth - 2 * CARD_PADDING, TEXT) * LineHeight(TEXT.sizeUnits));
    }
    const std::int32_t cardHeight = tallest + BUTTON_UNITS + 3 * CARD_PADDING;
    std::int32_t column = 0;
    for (const Crypto::Hash256& target : name.targets)
    {
      if (column == count)
      {
        column = 0;
        y += cardHeight + GAP;
      }
      _maker.Begin({.control = Control::Card, .first = target, .number = NumberOfText(name.name) + 1},
                   Units(MARGIN + column * (cardWidth + GAP), y, cardWidth, cardHeight), Plain(Drawing::Role::Group, wordsOf(target)));
      _maker.Fill(Units(0, 0, cardWidth, cardHeight), 10, Palette::CARD);
      static_cast<void>(_maker.Paragraph(wordsOf(target), CARD_PADDING, CARD_PADDING, cardWidth - 2 * CARD_PADDING, TEXT));
      _maker.Button({.control = Control::KeepTarget, .first = target, .number = NumberOfText(name.name)}, "It means this one", CARD_PADDING,
                    cardHeight - CARD_PADDING - BUTTON_UNITS, ButtonLook::Plain);
      _maker.End();
      ++column;
    }
    y += cardHeight + 16;
  }
  if (_workspace.names.empty())
  {
    y += _maker.Paragraph("You gave no names yet.", MARGIN, y, _width, QUIET);
  }
  return y;
}

std::int32_t WorkspaceView::DrawDevices(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  std::int32_t y = MARGIN + _maker.Paragraph("Your devices", MARGIN, MARGIN, _width, TITLE) + 8;
  y += DrawStates(_maker, _workspace, _workspace.identityStates, MARGIN, y, _width);
  const std::int32_t inside = _width - 2 * CARD_PADDING;
  for (const ShownDevice& device : _workspace.devices)
  {
    const bool hasName = !NamesOf(_workspace, device.device).empty();
    _maker.Begin({.control = Control::Card, .first = device.device}, Units(MARGIN, y, _width, 1),
                 Plain(Drawing::Role::Group, DeviceWords(_workspace, device.device)));
    const std::size_t ground = _maker.Reserve();
    std::int32_t inner = CARD_PADDING;
    _maker.Line(Filled("{}{}", {DeviceWords(_workspace, device.device), device.isThisDevice ? "  (this device)" : ""}), CARD_PADDING, inner,
                inside, BOLD);
    inner += LineHeight(BOLD.sizeUnits) + 2;
    _maker.Line(Filled("{}{}", {RoleWords(device), hasName ? Filled(" · {}", {ShortWords(device.device)}) : ""}), CARD_PADDING, inner,
                inside, QUIET);
    inner += LineHeight(QUIET.sizeUnits) + 8;
    if (const std::string described = DescriptionWords(device.description); !described.empty())
    {
      _maker.Line(described, CARD_PADDING, inner, inside, QUIET);
      inner += LineHeight(QUIET.sizeUnits) + 8;
    }
    if (device.isThisDevice && _workspace.hasLockOfATest)
    {
      // Wherever its lock is spoken of, it is said (ADR-144).
      inner += _maker.Paragraph("Its lock is a test’s, which protects nothing.", CARD_PADDING, inner, inside, QUIET) + 8;
    }
    inner += DrawStates(_maker, _workspace, device.states, CARD_PADDING, inner, inside);
    const std::int32_t naming = DrawNaming(_maker, _workspace, device.device, inner, _width);
    inner += naming;
    ButtonRow row(_maker, CARD_PADDING, inner, inside);
    if (naming == 0)
    {
      row.Add({.control = Control::StartNaming, .first = device.device}, hasName ? "Names …" : "Give it a name");
    }
    if (!device.isRemoved)
    {
      row.Add({.control = Control::OpenDescription, .first = device.device}, "What is known of it");
    }
    if (device.isThisDevice && _workspace.restore)
    {
      row.Add({.control = Control::OpenRestore}, "What came back");
    }
    if (device.isThisDevice && _workspace.backup)
    {
      row.Add({.control = Control::OpenBackup}, "Its backup");
    }
    if (device.isThisDevice && _workspace.canBeLocked)
    {
      row.Add({.control = Control::LockNow}, "Lock it");
    }
    if (!device.isRemoved && !device.isThisDevice)
    {
      if (device.isSuspended)
      {
        row.Add({.control = Control::LiftAndAccept, .first = device.device}, "End it, and accept its work …");
        row.Add({.control = Control::Lift, .first = device.device}, "End it, without its work …");
      }
      else
      {
        row.Add({.control = Control::Suspend, .first = device.device}, "Suspend …", ButtonLook::Danger);
      }
      row.Add({.control = Control::Remove, .first = device.device}, "Remove …", ButtonLook::Danger);
    }
    inner = row.Below() + CARD_PADDING - 8;
    _maker.Resize(_width, inner);
    _maker.FillReserved(ground, Units(0, 0, _width, inner), 10, Palette::CARD);
    _maker.End();
    y += inner + GAP;
  }
  ButtonRow add(_maker, MARGIN, y, _width);
  add.Add({.control = Control::OpenPairing}, _workspace.pairing ? "Go on adding a device" : "Add a device");
  y = add.Below();
  if (!_workspace.rootKeys.empty())
  {
    y += 8;
    if (_workspace.rootKeys.size() == 1)
    {
      y += _maker.Paragraph("You have one root key left. If you lose it, you can no longer remove a device or replace a key.", MARGIN, y,
                            _width, {.sizeUnits = 14, .weight = 700, .color = Palette::DANGER}) +
           8;
    }
    _maker.Line("ROOT KEYS THAT COUNT", MARGIN, y, _width, SECTION);
    y += 24;
    for (const Crypto::Hash256& key : _workspace.rootKeys)
    {
      _maker.Line(LongWords(key), MARGIN, y, _width, TEXT);
      y += 24;
      ButtonRow row(_maker, MARGIN, y, _width);
      row.Add({.control = Control::OpenRootKey, .first = key}, "Replace it …");
      y = row.Below() + 4;
    }
    y += _maker.Paragraph("If a root key was stolen, or something was signed with one that you did not sign, replacing it is not enough.",
                          MARGIN, y, _width, TEXT) +
         8;
    ButtonRow away(_maker, MARGIN, y, _width);
    away.Add({.control = Control::OpenSwitch}, _workspace.rootKeySwitch ? "Go on with the switch …" : "Switch to new root keys …");
    y = away.Below() + 4;
    if (_workspace.recoveryKey)
    {
      if (const std::size_t count = RootKeysWithoutLock(_workspace); count != 0)
      {
        y += _maker.Paragraph(Filled("{} of them can’t open your work after you lost every device: no lock of the recovery key is known "
                                     "for it.",
                                     {std::to_string(count)}),
                              MARGIN, y, _width, {.sizeUnits = 14, .weight = 700, .color = Palette::DANGER}) +
             8;
      }
      ButtonRow row(_maker, MARGIN, y, _width);
      row.Add({.control = Control::OpenRecoveryKeyPage}, "The recovery key");
      y = row.Below();
    }
  }
  return DrawWeights(_maker, _workspace, y + 8, _width);
}

std::int32_t WorkspaceView::DrawBackup(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  using Encoding::BackupStanding;
  std::int32_t y = MARGIN + _maker.Paragraph("The backup of this device", MARGIN, MARGIN, _width, TITLE) + 4;
  if (!_workspace.backup)
  {
    return y + _maker.Paragraph("How it stands is not known yet.", MARGIN, y, _width, QUIET);
  }
  const ShownBackup& backup = *_workspace.backup;
  y += _maker.Paragraph("It holds every object, name and approval that is on this device, encrypted. It doesn’t hold what you typed and "
                        "did not save, or what is running. Each of your devices makes its own.",
                        MARGIN, y, _width, QUIET) +
       12;
  std::vector<ShownState> states{{.kind = StateKind::BackupAge, .timeNanoseconds = backup.doneAtNanoseconds}};
  if (backup.standing == BackupStanding::Failed)
  {
    states.push_back({.kind = StateKind::BackupFailed});
  }
  y += DrawStates(_maker, _workspace, states, MARGIN, y, _width);
  std::string words;
  switch (backup.standing)
  {
  case BackupStanding::NoNode:
    words =
      "This device has no storage node for its backup, so nothing of it is backed up. If you lose all your devices, everything is lost.";
    break;
  case BackupStanding::Never:
    words = "The first backup has not begun yet.";
    break;
  case BackupStanding::Done:
    words = "The storage node gave back all that it was sent. The next backup is made within the hour.";
    break;
  case BackupStanding::Running:
    words = "A backup is being made now.";
    break;
  case BackupStanding::Failed:
    words = Filled("{} It is tried again in a few minutes.", {TroubleWords(backup.trouble)});
    break;
  }
  y += _maker.Paragraph(words, MARGIN, y, _width, TEXT) + 8;
  if (backup.standing != BackupStanding::NoNode && backup.standing != BackupStanding::Running)
  {
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::BackUpNow}, "Back up now", ButtonLook::Main);
    y = row.Below();
  }
  y += 12;
  _maker.Line("STORAGE NODES", MARGIN, y, _width, SECTION);
  y += 24;
  const std::int32_t inside = _width - 2 * CARD_PADDING;
  for (const ShownNode& node : backup.nodes)
  {
    _maker.Begin({.control = Control::Card, .first = node.node}, Units(MARGIN, y, _width, 1),
                 Plain(Drawing::Role::Group, NodeWords(node.node)));
    const std::size_t ground = _maker.Reserve();
    std::int32_t inner = CARD_PADDING;
    _maker.Line(NodeWords(node.node), CARD_PADDING, inner, inside, BOLD);
    inner += LineHeight(BOLD.sizeUnits) + 2;
    _maker.Line(Filled("At {}", {AddressWords(node.address)}), CARD_PADDING, inner, inside, QUIET);
    inner += LineHeight(QUIET.sizeUnits) + 4;
    inner += _maker.Paragraph(node.role == Encoding::NodeRole::Backup
                                ? "Keeps the backup. It can’t read it."
                                : "Keeps only which backup was the latest, so that an old one can’t pass for it.",
                              CARD_PADDING, inner, inside, TEXT) +
             8;
    ButtonRow row(_maker, CARD_PADDING, inner, inside);
    row.Add({.control = Control::ForgetNode, .first = node.node}, "Stop using it …", ButtonLook::Danger);
    inner = row.Below() + CARD_PADDING - 8;
    _maker.Resize(_width, inner);
    _maker.FillReserved(ground, Units(0, 0, _width, inner), 10, Palette::CARD);
    _maker.End();
    y += inner + GAP;
  }
  if (backup.nodes.empty())
  {
    y +=
      _maker.Paragraph("None. A storage node is a machine that keeps what you send it and can’t read it. NeuronCore runs on it, and it is "
                       "none of your devices.",
                       MARGIN, y, _width, QUIET);
  }
  else if (std::ranges::find(backup.nodes, Encoding::NodeRole::Checkpoint, &ShownNode::role) == backup.nodes.end())
  {
    y += _maker.Paragraph("No node keeps which backup was the latest. After a loss it can’t be told whether the one you find is it.",
                          MARGIN, y, _width, TEXT);
  }
  y += 8;
  if (!backup.nodes.empty() && !IsWrittenDown(_workspace))
  {
    y += _maker.Paragraph("If you lose all your devices, you can’t come back without the numbers of your identity and of these nodes. You "
                          "have not shown yet that they are on your paper.",
                          MARGIN, y, _width, {.sizeUnits = 14, .weight = 700, .color = Palette::DANGER}) +
         8;
  }
  ButtonRow add(_maker, MARGIN, y, _width);
  if (!backup.nodes.empty())
  {
    add.Add({.control = Control::OpenNumbers}, "What to write down", IsWrittenDown(_workspace) ? ButtonLook::Plain : ButtonLook::Main);
  }
  add.Add({.control = Control::AddNode}, _workspace.introduction ? "Go on adding a node" : "Add a storage node");
  return add.Below();
}

std::int32_t WorkspaceView::DrawAddNode(ListMaker& _maker, const ShownWorkspace& _workspace, std::int32_t _width) noexcept
{
  using Encoding::NodeAskStage;
  using Encoding::NodeRole;
  std::int32_t y = MARGIN + _maker.Paragraph("Add a storage node", MARGIN, MARGIN, _width, TITLE) + 8;
  const auto field = [&](Control _control, std::string_view _hint) { y = DrawField(_maker, _control, _hint, y, _width); };
  const ShownIntroduction* introduction = _workspace.introduction ? &*_workspace.introduction : nullptr;
  if (introduction != nullptr && introduction->isWaiting)
  {
    y += _maker.Paragraph("The number is right. The node is added as soon as the backup that is being made now has ended.", MARGIN, y,
                          _width, TEXT) +
         8;
    y += _maker.Paragraph("If this device is switched off before that, begin again at both machines.", MARGIN, y, _width, QUIET) + 8;
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::OpenBackup}, "Back");
    return row.Below();
  }
  if (introduction != nullptr && introduction->standing.stage == NodeAskStage::Asking)
  {
    y += _maker.Paragraph(Filled("Asking {} …", {AddressWords(introduction->asked.address)}), MARGIN, y, _width, TEXT) + 8;
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::StopAdding}, "Stop");
    return row.Below();
  }
  if (introduction != nullptr && introduction->standing.stage == NodeAskStage::CodeShown)
  {
    y += _maker.Paragraph("Type this code at the storage node:", MARGIN, y, _width, TEXT) + 8;
    y += _maker.Paragraph(DigitWords(introduction->standing.code, 6), MARGIN, y, _width, CODE) + 8;
    y +=
      _maker.Paragraph("When it matches, say there how much room this device gets. Then the node shows a second number. Type it here. If "
                       "the code doesn’t match, stop: something else answered in the node’s place.",
                       MARGIN, y, _width, TEXT) +
      8;
    field(Control::NodeConfirmationField, "The second number, six digits");
    ButtonRow row(_maker, MARGIN, y, _width);
    row.Add({.control = Control::ConfirmNode}, "Add it", ButtonLook::Main);
    row.Add({.control = Control::StopAdding}, "Stop");
    return row.Below();
  }
  if (introduction != nullptr)
  {
    // The answer that it was added can be lost on the way, and then the same question says only that it is over.
    const bool isOnList = introduction->standing.stage != NodeAskStage::Refused && _workspace.backup &&
                          std::ranges::any_of(_workspace.backup->nodes,
                                              [&](const ShownNode& _node)
                                              {
                                                return _node.address == introduction->asked.address &&
                                                       _node.role == introduction->asked.use && introduction->nodesBefore &&
                                                       !std::ranges::contains(*introduction->nodesBefore, _node.node);
                                              });
    if (isOnList)
    {
      y += _maker.Paragraph("It has ended, and the node at that address is on your list: nothing is left to be done.", MARGIN, y, _width,
                            TEXT) +
           8;
      ButtonRow row(_maker, MARGIN, y, _width);
      row.Add({.control = Control::StopAdding}, "Done", ButtonLook::Main);
      return row.Below();
    }
    y += _maker.Paragraph(
           introduction->standing.stage == NodeAskStage::Refused
             ? NodeRefusalWords(introduction->standing.detail)
             : std::string_view("It was not added: nothing answered in time, something else answered, or a number was wrong too "
                                "often. Begin again at the node, which shows a new number."),
           MARGIN, y, _width, {.sizeUnits = 14, .weight = 700, .color = Palette::DANGER}) +
         12;
  }
  y += _maker.Paragraph("What is it for?", MARGIN, y, _width, BOLD) + 4;
  ButtonRow uses(_maker, MARGIN, y, _width);
  uses.Add({.control = Control::UseForBackup}, "The backup", m_nodeUse == NodeRole::Backup ? ButtonLook::Main : ButtonLook::Plain);
  uses.Add({.control = Control::UseForCheckpoint}, "Which one was the latest",
           m_nodeUse == NodeRole::Checkpoint ? ButtonLook::Main : ButtonLook::Plain);
  y = uses.Below();
  y += _maker.Paragraph(m_nodeUse == NodeRole::Backup
                          ? "It keeps everything that is on this device, encrypted."
                          : "It keeps only which backup was the latest, so that an old one can’t pass for it. It has to be another machine "
                            "than the one with the backup, best at somebody else’s.",
                        MARGIN, y, _width, QUIET) +
       8;
  if (_workspace.backup)
  {
    if (const auto old = std::ranges::find(_workspace.backup->nodes, m_nodeUse, &ShownNode::role); old != _workspace.backup->nodes.end())
    {
      y += _maker.Paragraph(
             Filled("It takes the place of {} at {}. What that one holds stays there.", {NodeWords(old->node), AddressWords(old->address)}),
             MARGIN, y, _width, TEXT) +
           8;
    }
  }
  y += _maker.Paragraph("At that machine, choose to serve a device. It shows a number of eight digits, for five minutes.", MARGIN, y,
                        _width, TEXT) +
       8;
  field(Control::NodeAddressField, "Its address, like 192.168.1.20:4100");
  field(Control::NodeNumberField, "The number it shows");
  ButtonRow row(_maker, MARGIN, y, _width);
  row.Add({.control = Control::AskNode}, "Ask it", ButtonLook::Main);
  row.Add({.control = Control::OpenBackup}, "Back");
  return row.Below();
}

// ── Input ──

TextField* WorkspaceView::FocusedField() noexcept
{
  if (!m_focus || !IsField(m_focus->control))
  {
    return nullptr;
  }
  return &m_fields[*m_focus];
}

void WorkspaceView::OpenBackup() noexcept
{
  StopTyping();
  m_page = Page::Backup;
  m_main.at = 0;
}

void WorkspaceView::OpenNumbers() noexcept
{
  StopTyping();
  m_isCheckingNumbers = false;
  m_page = Page::Numbers;
  m_main.at = 0;
}

void WorkspaceView::StopTyping() noexcept
{
  m_naming.reset();
  m_isChangingGoal = false;
  std::erase_if(m_fields, [](const auto& _field) { return _field.first.control != Control::NewTaskField; });
  if (m_focus && m_focus->control != Control::NewTaskField && IsField(m_focus->control))
  {
    m_focus.reset();
  }
}

void WorkspaceView::Focus(const Target& _target) noexcept
{
  m_focus = _target;
  if (TextField* field = FocusedField())
  {
    field->caret = static_cast<std::uint32_t>(field->text.size());
    field->anchor = field->caret;
  }
}

void WorkspaceView::MoveFocus(bool _isBack) noexcept
{
  if (m_stops.empty())
  {
    return;
  }
  const auto found = m_focus ? std::ranges::find(m_stops, *m_focus, &ListMaker::Stop::target) : m_stops.end();
  std::size_t next = _isBack ? m_stops.size() - 1 : 0;
  if (found != m_stops.end())
  {
    const auto at = static_cast<std::size_t>(found - m_stops.begin());
    next = (at + (_isBack ? m_stops.size() - 1 : 1)) % m_stops.size();
  }
  const ListMaker::Stop& stop = m_stops[next];
  Focus(stop.target);
  if (stop.panel == TASKS_PANEL || stop.panel == MAIN_PANEL)
  {
    Scroll& scroll = ScrollOf(stop.panel);
    if (stop.top - scroll.top < scroll.at)
    {
      scroll.at = std::max(0, stop.top - scroll.top - GAP);
    }
    else if (stop.bottom - scroll.top > scroll.at + scroll.visible)
    {
      scroll.at = stop.bottom - scroll.top - scroll.visible + GAP;
    }
  }
}

bool WorkspaceView::TakeText(const std::vector<std::uint8_t>& _text) noexcept
{
  if (m_focus && m_focus->control == Control::LockPinField)
  {
    // It goes into no string. What would make it longer than a way in takes is left out.
    const bool isText = std::ranges::none_of(_text, [](std::uint8_t _byte) { return _byte < 0x20 || _byte == 0x7F; });
    return isText && m_typedForLock.Add(_text);
  }
  TextField* field = FocusedField();
  const std::string text(_text.begin(), _text.end());
  if (field == nullptr || !m_focus || !CoreLibrary::IsPlainText(text))
  {
    return false;
  }
  const std::size_t most = m_focus->control == Control::NameField ? WorkspaceCore::NAME_BYTES_MAX : WorkspaceCore::GOAL_BYTES_MAX;
  const auto [first, last] = std::minmax(field->anchor, field->caret);
  if (field->text.size() - (last - first) + text.size() > most)
  {
    return false;
  }
  field->text.replace(first, last - first, text);
  field->caret = first + static_cast<std::uint32_t>(text.size());
  field->anchor = field->caret;
  return true;
}

bool WorkspaceView::TakeKey(const Encoding::KeyPressed& _key, const ShownWorkspace& _workspace) noexcept
{
  const Key key = static_cast<Key>(_key.key);
  if (key == Key::Tab && !_key.hasControl && !_key.hasAlternate)
  {
    MoveFocus(_key.hasShift);
    return true;
  }
  if (key == Key::Escape)
  {
    StopTyping();
    m_typedForLock.Wipe();
    m_words.clear();
    return true;
  }
  if (m_focus && m_focus->control == Control::LockPinField)
  {
    if (key == Key::Backspace)
    {
      m_typedForLock.RemoveLast();
      return true;
    }
    if (key == Key::Enter && !_key.isRepeated && _workspace.lock)
    {
      // The first way in that takes what is typed, which is the one whose button comes first.
      if (const auto way = FirstTypedWay(*_workspace.lock))
      {
        Act({.control = Control::Unlock, .number = static_cast<std::uint32_t>(*way)}, _workspace);
      }
      return true;
    }
    return false;
  }
  if (TextField* field = FocusedField())
  {
    const auto before = [field](std::uint32_t _at)
    {
      _at -= _at != 0 ? 1 : 0;
      while (!Drawing::IsCodePointBoundary(field->text, _at))
      {
        --_at; // the start is one
      }
      return _at;
    };
    const auto after = [field](std::uint32_t _at)
    { return _at >= field->text.size() ? _at : _at + Drawing::CodePointAt(field->text, _at).byteCount; };
    const auto [first, last] = std::minmax(field->anchor, field->caret);
    const auto moveTo = [&](std::uint32_t _at)
    {
      field->caret = _at;
      field->anchor = _key.hasShift ? field->anchor : _at;
      return true;
    };
    const auto cut = [&](std::uint32_t _from, std::uint32_t _to)
    {
      field->text.erase(_from, _to - _from);
      field->caret = _from;
      field->anchor = _from;
      return true;
    };
    switch (key)
    {
    case Key::Left:
      return moveTo(first != last && !_key.hasShift ? first : before(field->caret));
    case Key::Right:
      return moveTo(first != last && !_key.hasShift ? last : after(field->caret));
    case Key::Home:
      return moveTo(0);
    case Key::End:
      return moveTo(static_cast<std::uint32_t>(field->text.size()));
    case Key::Backspace:
      return first != last ? cut(first, last) : cut(before(field->caret), field->caret);
    case Key::Delete:
      return first != last ? cut(first, last) : cut(field->caret, after(field->caret));
    case Key::A:
      if (_key.hasControl)
      {
        field->anchor = 0;
        field->caret = static_cast<std::uint32_t>(field->text.size());
        return true;
      }
      return false;
    case Key::Enter:
      if (!_key.isRepeated && m_focus)
      {
        const Target target = *m_focus;
        Act({.control = ActOf(target.control), .first = target.first}, _workspace);
        return true;
      }
      return false;
    default:
      return false;
    }
  }
  switch (key)
  {
  case Key::Enter:
  case Key::Space:
    if (m_focus && !_key.isRepeated)
    {
      Act(Target(*m_focus), _workspace);
      return true;
    }
    return false;
  case Key::Down:
  case Key::Up:
    MoveFocus(key == Key::Up);
    return true;
  case Key::PageDown:
  case Key::PageUp:
    m_main.at =
      std::clamp(m_main.at + (key == Key::PageDown ? 1 : -1) * m_main.visible * 3 / 4, 0, std::max(0, m_main.content - m_main.visible));
    return true;
  default:
    return false;
  }
}

bool WorkspaceView::Take(const Encoding::ScreenInput& _input, const ShownWorkspace& _workspace) noexcept
{
  const auto targetAt = [this](const Encoding::ScreenPlace& _place)
  { return _place.layer == Encoding::ScreenLayer::Workspace ? m_numbers.TargetOf(_place.item) : std::nullopt; };
  const auto isStop = [this](const Target& _target) { return std::ranges::contains(m_stops, _target, &ListMaker::Stop::target); };
  if (std::holds_alternative<Encoding::PressesLost>(_input))
  {
    m_pressed.reset();
    return false;
  }
  if (const auto* key = std::get_if<Encoding::KeyPressed>(&_input))
  {
    return TakeKey(*key, _workspace);
  }
  if (const auto* typed = std::get_if<Encoding::TextTyped>(&_input))
  {
    return TakeText(typed->text);
  }
  if (const auto* moved = std::get_if<Encoding::PointerMoved>(&_input))
  {
    auto pointed = targetAt(moved->place);
    if (pointed && !isStop(*pointed))
    {
      pointed.reset();
    }
    const bool isOther = pointed != m_pointed;
    m_pointed = pointed;
    return isOther;
  }
  if (const auto* scrolled = std::get_if<Encoding::Scrolled>(&_input))
  {
    const auto target = targetAt(scrolled->place);
    const bool isSide = target && (target->control == Control::OpenTask ||
                                   (target->control == Control::Panel && (target->number == TASKS_PANEL || target->number == SIDE_PANEL)));
    Scroll& scroll = isSide ? m_side : m_main;
    const std::int32_t at =
      std::clamp(scroll.at + scrolled->downSteps / Drawing::STEPS_PER_UNIT, 0, std::max(0, scroll.content - scroll.visible));
    return std::exchange(scroll.at, at) != at;
  }
  if (const auto* pressed = std::get_if<Encoding::PointerPressed>(&_input))
  {
    const auto target = targetAt(pressed->place);
    m_pressed.reset();
    if (!target || !isStop(*target) || pressed->button != Encoding::ScreenButton::Primary)
    {
      return false;
    }
    m_pressed = target;
    Focus(*target);
    if (TextField* field = FocusedField(); field != nullptr && pressed->place.textOffset)
    {
      const auto at = static_cast<std::uint32_t>(std::min<std::size_t>(*pressed->place.textOffset, field->text.size()));
      if (Drawing::IsCodePointBoundary(field->text, at))
      {
        field->caret = at;
        field->anchor = at;
      }
    }
    return true;
  }
  if (const auto* released = std::get_if<Encoding::PointerReleased>(&_input))
  {
    const auto pressedOn = std::exchange(m_pressed, std::nullopt);
    if (pressedOn && released->button == Encoding::ScreenButton::Primary && targetAt(released->place) == pressedOn && isStop(*pressedOn))
    {
      Act(*pressedOn, _workspace);
      return true;
    }
  }
  return false;
}

void WorkspaceView::Act(const Target& _target, const ShownWorkspace& _workspace) noexcept
{
  const auto textOf = [this](const Target& _field) { return Trimmed(m_fields[_field].text); };
  const ShownTask* task = FindTask(_workspace, _target.first);
  const auto open = [this](Page _page)
  {
    StopTyping();
    m_page = _page;
    m_main.at = 0;
  };
  m_words.clear();
  if (ActOnLock(_target) || ActOnJoining(_target.control, _workspace) || ActOnComingBack(_target.control, _workspace) ||
      ActOnPackage(_target) || ActOnPlacement(_target, _workspace) || ActOnRootKey(_target) || ActOnSwitch(_target))
  {
    return;
  }
  switch (_target.control)
  {
  case Control::OpenTask:
    OpenTask(_target.first);
    break;
  case Control::OpenNames:
    open(Page::Names);
    break;
  case Control::OpenDevices:
    open(Page::Devices);
    break;
  case Control::OpenBackup:
    open(Page::Backup);
    break;
  case Control::OpenRestore:
    open(Page::Restore);
    break;
  case Control::ContinueFromBackup:
    m_wish = ContinueFromBackupWish{};
    break;
  case Control::OpenRecoveryKeyPage:
    open(Page::RecoveryKey);
    break;
  case Control::OpenRecoveryKey:
    m_wish = OpenRecoveryKeyWish{.rootKey = _target.first};
    break;
  case Control::LockRecoveryKey:
    m_wish = LockRecoveryKeyWish{.rootKey = _target.first};
    break;
  case Control::CloseRecoveryKey:
    m_wish = CloseRecoveryKeyWish{};
    break;
  case Control::BackUpNow:
    m_wish = BackUpNowWish{};
    break;
  case Control::OpenServing:
    m_wish = OpenServingWish{};
    StopTyping();
    Focus({.control = Control::DeviceCodeField});
    break;
  case Control::TypeDeviceCode:
    if (const auto code = ReadDigits(textOf({.control = Control::DeviceCodeField}), 6))
    {
      m_wish = TypeDeviceCodeWish{.code = *code};
      m_fields.erase({.control = Control::DeviceCodeField});
      Focus({.control = Control::RoomField});
    }
    else
    {
      Say("The code has six digits.", true);
      Focus({.control = Control::DeviceCodeField});
    }
    break;
  case Control::GiveRoom:
    if (const auto room = ReadRoom(textOf({.control = Control::RoomField})))
    {
      m_wish = GiveRoomWish{.roomBytes = *room};
    }
    else
    {
      Say("Say how much in whole gigabytes, from 1 to 99999.", true);
      Focus({.control = Control::RoomField});
    }
    break;
  case Control::EndServing:
    m_wish = EndServingWish{};
    StopTyping();
    break;
  case Control::StopServing:
    m_wish = StopServingWish{.machine = _target.first};
    break;
  case Control::AddNode:
    open(Page::AddNode);
    Focus({.control = _workspace.introduction && _workspace.introduction->standing.stage == Encoding::NodeAskStage::CodeShown
                        ? Control::NodeConfirmationField
                        : Control::NodeAddressField});
    break;
  case Control::UseForBackup:
    m_nodeUse = Encoding::NodeRole::Backup;
    break;
  case Control::UseForCheckpoint:
    m_nodeUse = Encoding::NodeRole::Checkpoint;
    break;
  case Control::AskNode:
  {
    const auto address = Encoding::ReadAddressText(textOf({.control = Control::NodeAddressField}));
    const auto number = ReadDigits(textOf({.control = Control::NodeNumberField}), 8);
    if (!address)
    {
      Say("That is no address. One looks like 192.168.1.20:4100 or [2001:db8::4]:4100.", true);
      Focus({.control = Control::NodeAddressField});
    }
    else if (!number)
    {
      Say("The number has eight digits.", true);
      Focus({.control = Control::NodeNumberField});
    }
    else
    {
      m_wish = IntroduceNodeWish{.asked = {.address = *address, .number = *number, .use = m_nodeUse}};
      m_fields.erase({.control = Control::NodeNumberField}); // it is good for one try
      Focus({.control = Control::NodeConfirmationField});
    }
    break;
  }
  case Control::ConfirmNode:
    if (const auto confirmation = ReadDigits(textOf({.control = Control::NodeConfirmationField}), 6))
    {
      m_wish = ConfirmNodeWish{.confirmation = *confirmation};
      m_fields.erase({.control = Control::NodeConfirmationField});
    }
    else
    {
      Say("The second number has six digits.", true);
      Focus({.control = Control::NodeConfirmationField});
    }
    break;
  case Control::StopAdding:
    m_wish = StopAddingWish{};
    open(Page::Backup);
    break;
  case Control::ForgetNode:
    m_wish = ForgetNodeWish{.node = _target.first};
    break;
  case Control::CreateTask:
    if (std::string goal = textOf({.control = Control::NewTaskField}); !goal.empty())
    {
      m_fields.erase({.control = Control::NewTaskField});
      m_wish = CreateTaskWish{.goal = std::move(goal)};
    }
    else
    {
      Focus({.control = Control::NewTaskField});
    }
    break;
  case Control::StartGoal:
    if (task != nullptr)
    {
      const Target field{.control = Control::GoalField, .first = _target.first};
      StopTyping();
      m_isChangingGoal = true;
      m_fields[field].text = task->goals.empty() ? std::string() : task->goals.front();
      Focus(field);
    }
    break;
  case Control::SaveGoal:
    if (std::string goal = textOf({.control = Control::GoalField, .first = _target.first}); !goal.empty())
    {
      m_wish = SetGoalWish{.task = _target.first, .goal = std::move(goal)};
      StopTyping();
    }
    break;
  case Control::KeepGoal:
    if (const std::string* goal = TextOf(_target.number))
    {
      m_wish = SetGoalWish{.task = _target.first, .goal = *goal};
    }
    break;
  case Control::FinishTask:
  case Control::ReopenTask:
    m_wish = FinishWish{.task = _target.first, .isFinished = _target.control == Control::FinishTask};
    break;
  case Control::MarkSensitive:
  case Control::MarkNotSensitive:
    m_wish = MarkSensitiveWish{.task = _target.first, .isSensitive = _target.control == Control::MarkSensitive};
    break;
  case Control::StartNaming:
    StopTyping();
    m_naming = _target.first;
    Focus({.control = Control::NameField, .first = _target.first});
    break;
  case Control::SaveName:
    if (std::string name = textOf({.control = Control::NameField, .first = _target.first}); WorkspaceCore::IsName(name))
    {
      m_wish = GiveNameWish{.name = std::move(name), .target = _target.first};
      StopTyping();
    }
    else
    {
      Say("That can’t be a name.", true);
    }
    break;
  case Control::Cancel:
    StopTyping();
    break;
  case Control::ClearName:
    if (const std::string* name = TextOf(_target.number))
    {
      m_wish = ClearNameWish{.name = *name};
    }
    break;
  case Control::KeepTarget:
    if (const std::string* name = TextOf(_target.number))
    {
      m_wish = GiveNameWish{.name = *name, .target = _target.first};
    }
    break;
  case Control::Host:
    if (m_task)
    {
      m_wish = HostWish{.task = *m_task, .object = _target.first, .host = _target.second};
    }
    break;
  case Control::StopHosting:
    m_wish = StopHostingWish{.object = _target.first, .host = _target.second};
    break;
  case Control::Suspend:
    m_wish = SuspendWish{.device = _target.first};
    break;
  case Control::Lift:
  case Control::LiftAndAccept:
    m_wish = LiftWish{.device = _target.first, .isWorkAccepted = _target.control == Control::LiftAndAccept};
    break;
  case Control::Remove:
    m_wish = RemoveWish{.device = _target.first};
    break;
  case Control::OpenApp:
    m_app = _target.first;
    break;
  case Control::CloseApp:
    m_app.reset();
    break;
  case Control::Panel:
  case Control::Card:
  case Control::Label:
  case Control::LockPinField:
  case Control::Unlock:
  case Control::LockNow:
  case Control::NewTaskField:
  case Control::GoalField:
  case Control::NameField:
  case Control::NodeAddressField:
  case Control::NodeNumberField:
  case Control::NodeConfirmationField:
  case Control::DeviceCodeField:
  case Control::RoomField:
  case Control::OpenJoining:
  case Control::OpenNumbers:
  case Control::ShowNumbers:
  case Control::CheckNumbers:
  case Control::PaperIdentityField:
  case Control::PaperAddressField:
  case Control::PaperNodeField:
  case Control::ComparePaper:
  case Control::OpenComingBack:
  case Control::ComeIdentityField:
  case Control::ComeBackupAddressField:
  case Control::ComeBackupNumberField:
  case Control::ComeCheckpointAddressField:
  case Control::ComeCheckpointNumberField:
  case Control::ComeBack:
  case Control::LetRead:
  case Control::BecomeDevice:
  case Control::StopComingBack:
  case Control::JoinAddressField:
  case Control::JoinNumberField:
  case Control::AskToJoin:
  case Control::SecondNumberField:
  case Control::BringSecondNumber:
  case Control::StopJoining:
  case Control::MakeNewKeys:
  case Control::OpenPairing:
  case Control::JoinCodeField:
  case Control::TypeJoinCode:
  case Control::UseForAll:
  case Control::UseForPart:
  case Control::UseAsNode:
  case Control::UseAsRentedNode:
  case Control::AddDevice:
  case Control::EndPairing:
  case Control::OpenRootKey:
  case Control::MakeRootKey:
  case Control::MakeRootKeyAnyway:
  case Control::ReplaceRootKey:
  case Control::ApproveTaskFirst:
  case Control::ApproveRunFirst:
  case Control::GoOnWithKey:
  case Control::GiveUpKey:
  case Control::UseOtherKey:
  case Control::OpenSwitch:
  case Control::StopSwitch:
  case Control::SwitchKeyNotYours:
  case Control::SwitchEventNotYours:
  case Control::SwitchRestNotYours:
  case Control::SwitchEventsNext:
  case Control::SwitchEventsPrevious:
  case Control::SwitchKeep:
  case Control::SwitchNewKey:
  case Control::SwitchBringBack:
  case Control::PrepareSwitch:
  case Control::SignSwitch:
  case Control::BringInApp:
  case Control::DropPackage:
  case Control::LookAtPackage:
  case Control::PickApp:
  case Control::PickNewApp:
  case Control::OfferVersion:
  case Control::PickForView:
  case Control::MakeForView:
  case Control::Prefer:
  case Control::PreferNone:
  case Control::OpenDescription:
  case Control::RegionField:
  case Control::SaveRegion:
  case Control::KeepRegion:
  case Control::CostField:
  case Control::SaveCost:
  case Control::KeepCost:
  case Control::SetEnergy:
  case Control::SetWeight:
  case Control::UsualWeights:
  case Control::AppFrame:
  case Control::Approve:
  case Control::Decline:
  case Control::NextPage:
  case Control::PreviousPage:
    break;
  }
}

} // namespace Neuron::Views
