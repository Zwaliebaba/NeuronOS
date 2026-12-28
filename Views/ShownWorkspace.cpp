// Views/ShownWorkspace.cpp
#include "pch.h"
#include "Views/ShownWorkspace.h"

#include "CoreLibrary/DigitGroups.h"
#include "Encoding/AppManifest.h"
#include "Encoding/Change.h"
#include "Encoding/DeviceScreen.h"
#include "Views/NameWords.h"
#include "WorkspaceCore/Entries.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>
#include <string_view>

namespace Neuron::Views
{
namespace
{

constexpr std::string_view DIGITS = "0123456789abcdef";

[[nodiscard]] std::string Digits(const Crypto::Hash256& _name, std::size_t _byteCount) noexcept
{
  return CoreLibrary::DigitGroups(std::span(_name).first(_byteCount));
}

[[nodiscard]] std::string CountOf(std::uint64_t _count, std::string_view _one, std::string_view _many) noexcept
{
  return Filled("{} {}", {std::to_string(_count), _count == 1 ? _one : _many});
}

} // namespace

void AddHosting(ShownObject& _outObject, const ShownHosting& _hosting) noexcept
{
  const auto known = std::ranges::find(_outObject.hostings, _hosting.host, &ShownHosting::host);
  if (known == _outObject.hostings.end())
  {
    _outObject.hostings.push_back(_hosting);
  }
  else if (known->expiresAtNanoseconds < _hosting.expiresAtNanoseconds)
  {
    *known = _hosting;
  }
}

std::optional<Encoding::DeviceLockKind> FirstTypedWay(const ShownLock& _lock) noexcept
{
  if (std::ranges::contains(_lock.waysIn, Encoding::DeviceLockKind::StandIn))
  {
    return Encoding::DeviceLockKind::StandIn;
  }
  return std::nullopt;
}

const ShownTask* FindTask(const ShownWorkspace& _workspace, const Crypto::Hash256& _task) noexcept
{
  const auto found = std::ranges::find(_workspace.tasks, _task, &ShownTask::task);
  return found == _workspace.tasks.end() ? nullptr : &*found;
}

const ShownDevice* FindDevice(const ShownWorkspace& _workspace, const Crypto::Hash256& _device) noexcept
{
  const auto found = std::ranges::find(_workspace.devices, _device, &ShownDevice::device);
  return found == _workspace.devices.end() ? nullptr : &*found;
}

std::string Filled(std::string_view _pattern, std::initializer_list<std::string_view> _parts) noexcept
{
  std::string filled;
  for (const std::string_view part : _parts)
  {
    const std::size_t place = std::min(_pattern.find("{}"), _pattern.size());
    filled += _pattern.substr(0, place);
    filled += part;
    _pattern.remove_prefix(std::min(place + 2, _pattern.size()));
  }
  filled += _pattern;
  return filled;
}

std::string ShortWords(const Crypto::Hash256& _name) noexcept
{
  return Digits(_name, 4);
}

std::string LongWords(const Crypto::Hash256& _name) noexcept
{
  return Digits(_name, 16);
}

std::string NamesOf(const ShownWorkspace& _workspace, const Crypto::Hash256& _target) noexcept
{
  std::string words;
  for (const ShownName& name : _workspace.names)
  {
    if (std::ranges::contains(name.targets, _target))
    {
      words += Filled("{}“{}”", {words.empty() ? "" : ", ", Readable(name.name)});
    }
  }
  return words;
}

std::string DeviceWords(const ShownWorkspace& _workspace, const Crypto::Hash256& _device) noexcept
{
  if (std::string names = NamesOf(_workspace, _device); !names.empty())
  {
    return names;
  }
  const ShownDevice* device = FindDevice(_workspace, _device);
  if (device == nullptr)
  {
    return Filled("Unknown device {}", {ShortWords(_device)});
  }
  switch (device->role)
  {
  case Encoding::DeviceRole::Cache:
    return Filled("Cache device {}", {ShortWords(_device)});
  case Encoding::DeviceRole::Node:
    return Filled("Node {}", {ShortWords(_device)});
  case Encoding::DeviceRole::Home:
    break;
  }
  return Filled("Device {}", {ShortWords(_device)});
}

std::string KindWords(const ShownObject& _object) noexcept
{
  if (_object.isActive)
  {
    return "Active object";
  }
  switch (_object.objectType)
  {
  case 0:
    return "Object";
  case Encoding::TASK_OBJECT_TYPE:
    return "Task";
  case Encoding::APP_OBJECT_TYPE:
    return "App";
  case WorkspaceCore::WORKSPACE_OBJECT_TYPE:
    return "Workspace";
  case WorkspaceCore::TASK_BODY_OBJECT_TYPE:
    return "Contents of a task";
  case Encoding::DEVICE_SCREEN_OBJECT_TYPE:
    return "Screen of a device";
  case WorkspaceCore::FOLDER_OBJECT_TYPE:
    return "Folder";
  default:
    break;
  }
  return "Document";
}

std::string ObjectWords(const ShownWorkspace& _workspace, const ShownObject& _object) noexcept
{
  if (std::string names = NamesOf(_workspace, _object.object); !names.empty())
  {
    return names;
  }
  return Filled("{} {}", {KindWords(_object), ShortWords(_object.object)});
}

std::string TaskWords(const ShownTask& _task) noexcept
{
  return _task.goals.empty() ? Filled("Task {}", {ShortWords(_task.task)}) : Readable(_task.goals.front());
}

std::string StateWords(const ShownWorkspace& _workspace, const ShownState& _state) noexcept
{
  const auto withCount = [&_state](std::string_view _words, std::string_view _one, std::string_view _many)
  { return _state.count == 0 ? std::string(_words) : Filled("{}: {}", {_words, CountOf(_state.count, _one, _many)}); };
  const auto withDevice = [&](std::string_view _words, std::string_view _before)
  {
    return _state.device == Crypto::Hash256{} ? std::string(_words)
                                              : Filled("{} {} {}", {_words, _before, DeviceWords(_workspace, _state.device)});
  };
  switch (_state.kind)
  {
  case StateKind::NotYetSynced:
    return withDevice(withCount("Not yet synced", "change", "changes"), "to");
  case StateKind::NotConfirmed:
    return withDevice("Not confirmed", "by");
  case StateKind::WaitingForApproval:
    // It stopped when a root key was replaced. A task alone is one that this key had marked not sensitive.
    if (_state.device != Crypto::Hash256{})
    {
      return Filled("Stopped on {}: waiting for your approval", {DeviceWords(_workspace, _state.device)});
    }
    return _state.count == 0 ? std::string("Sensitive again: waiting for your approval")
                             : withCount("Nothing is spent, waiting for your approval", "amount", "amounts");
  case StateKind::NotAvailableOffline:
    return "Not available offline";
  case StateKind::ReadyOffline:
    return "Ready offline";
  case StateKind::NotReadyOffline:
    return withCount("Not ready offline", "piece missing", "pieces missing");
  case StateKind::HeldForReview:
    return withDevice(withCount("Held for review", "change", "changes"), "from");
  case StateKind::Suspended:
    return "Suspended";
  case StateKind::Removed:
    return "Removed";
  case StateKind::Forked:
    return "Forked: it signed two things under one number";
  case StateKind::WrongClock:
    return "Wrong clock: the others refuse its times";
  case StateKind::Pending:
    return withDevice(withCount("Pending", "call", "calls"), "at");
  case StateKind::NeedsChecking:
    return withCount("Needs checking: it is not known whether this happened", "call", "calls");
  case StateKind::Contested:
    return "Contested: your root keys contradict each other";
  case StateKind::BackupAge:
    return _state.timeNanoseconds == 0 ? "No backup was ever made" : Filled("Last backup {}", {TimeWords(_state.timeNanoseconds)});
  case StateKind::BackupFailed:
    return "The last backup failed";
  case StateKind::RestoreVerified:
    return "Restored and verified";
  case StateKind::RestoreStale:
    return "Restored from a backup that is not the latest";
  case StateKind::RestoreIncomplete:
    return withCount("Restored in part", "piece missing", "pieces missing");
  case StateKind::RestoreUnknown:
    return "Restored: whether it was the latest can’t be told";
  case StateKind::Unreadable:
    return "Can’t be opened on this device";
  }
  return "Unknown state";
}

std::string NodeWords(const Crypto::Hash256& _node) noexcept
{
  return Filled("Storage node {}", {ShortWords(_node)});
}

std::string RoomWords(std::uint64_t _bytes) noexcept
{
  return _bytes < ROOM_UNIT_BYTES ? Filled("{} MB", {std::to_string(_bytes / 1'000'000)})
                                  : Filled("{} GB", {std::to_string(_bytes / ROOM_UNIT_BYTES)});
}

std::string MachineWords(const Crypto::Hash256& _machine) noexcept
{
  return Filled("Machine {}", {ShortWords(_machine)});
}

std::string AddressWords(const Encoding::PeerAddress& _address) noexcept
{
  constexpr std::array<std::uint8_t, 12> IPV4_MAPPED{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
  const std::string port = std::to_string(_address.portNumber);
  std::string words;
  if (std::ranges::equal(IPV4_MAPPED, std::span(_address.ipv6).first(IPV4_MAPPED.size())))
  {
    for (std::size_t index = IPV4_MAPPED.size(); index < _address.ipv6.size(); ++index)
    {
      words += Filled("{}{}", {words.empty() ? "" : ".", std::to_string(_address.ipv6[index])});
    }
    return Filled("{}:{}", {words, port});
  }
  for (std::size_t index = 0; index < _address.ipv6.size(); index += 2)
  {
    const std::uint32_t group = static_cast<std::uint32_t>(_address.ipv6[index]) << 8u | _address.ipv6[index + 1];
    words += words.empty() ? "" : ":";
    bool isLeading = true;
    for (std::uint32_t shift = 16; shift != 0; shift -= 4)
    {
      const std::uint32_t digit = group >> (shift - 4) & 0xFu;
      isLeading = isLeading && digit == 0 && shift != 4;
      if (!isLeading)
      {
        words += DIGITS[digit];
      }
    }
  }
  return Filled("[{}]:{}", {words, port});
}

std::string_view TroubleWords(Encoding::BackupTrouble _trouble) noexcept
{
  using Encoding::BackupTrouble;
  switch (_trouble)
  {
  case BackupTrouble::None:
    return "";
  case BackupTrouble::Unreachable:
    return "A storage node did not answer. Is it on, and connected?";
  case BackupTrouble::Refused:
    return "A storage node does not serve this device. Whoever runs it has to put this device on its list.";
  case BackupTrouble::Full:
    return "The storage node has no room left for this device.";
  case BackupTrouble::Damaged:
    return "The storage node gave back something else than it was sent. Don’t rely on it.";
  case BackupTrouble::TooLarge:
    return "There are more objects than one backup can hold.";
  case BackupTrouble::StoreFailed:
    return "This device could not read its own store.";
  case BackupTrouble::Changing:
    return "Something was written while the backup was made.";
  case BackupTrouble::NotYourNode:
    return "What answers at a storage node’s address is not your node, or does not hold your identity.";
  }
  return "It is not known why.";
}

std::optional<StateKind> RestoreStateOf(Encoding::BackupVerdict _verdict) noexcept
{
  switch (_verdict)
  {
  case Encoding::BackupVerdict::Verified:
    return StateKind::RestoreVerified;
  case Encoding::BackupVerdict::Stale:
    return StateKind::RestoreStale;
  case Encoding::BackupVerdict::Incomplete:
    return StateKind::RestoreIncomplete;
  case Encoding::BackupVerdict::Unknown:
    return StateKind::RestoreUnknown;
  case Encoding::BackupVerdict::NotYet:
    break;
  }
  return std::nullopt;
}

std::string WithoutContentWords(std::uint32_t _count) noexcept
{
  const std::string versions = CountOf(_count, "old version", "old versions");
  return Filled("The content of {}{} was not in the backup. {} replaced later, and what replaced {} is here. A lost device may have let "
                "{} go, as old versions go after a time, or the node lost {}: that can’t be told.",
                {versions, _count == Encoding::RESTORED_WITHOUT_CONTENT_MAX ? " or more" : "", _count == 1 ? "It was" : "They were",
                 _count == 1 ? "it" : "them", _count == 1 ? "it" : "them", _count == 1 ? "it" : "them"});
}

std::string TimeWords(std::uint64_t _nanoseconds) noexcept
{
  constexpr std::uint64_t MINUTE_NANOSECONDS = 60'000'000'000;
  constexpr std::uint64_t DAY_MINUTES = std::uint64_t{24} * 60;
  const std::uint64_t minutes = _nanoseconds / MINUTE_NANOSECONDS;
  const auto isLeap = [](std::uint64_t _year) { return (_year % 4 == 0 && _year % 100 != 0) || _year % 400 == 0; };
  // At most 213,504 days, so fewer than 600 years are counted.
  std::uint64_t day = minutes / DAY_MINUTES;
  std::uint64_t year = 1970;
  for (; day >= (isLeap(year) ? 366u : 365u); ++year)
  {
    day -= isLeap(year) ? 366 : 365;
  }
  std::uint64_t month = 1;
  const auto daysIn = [&](std::uint64_t _month) -> std::uint64_t
  {
    return _month == 2 ? (isLeap(year) ? 29 : 28) : _month == 4 || _month == 6 || _month == 9 || _month == 11 ? 30 : 31;
  };
  for (; day >= daysIn(month); ++month)
  {
    day -= daysIn(month);
  }
  const auto twoDigits = [](std::uint64_t _number) { return (_number < 10 ? "0" : "") + std::to_string(_number); };
  const std::uint64_t minuteOfDay = minutes % DAY_MINUTES;
  return Filled("{}-{}-{} {}:{} UTC",
                {std::to_string(year), twoDigits(month), twoDigits(day + 1), twoDigits(minuteOfDay / 60), twoDigits(minuteOfDay % 60)});
}

} // namespace Neuron::Views
