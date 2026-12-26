// WorkspaceCore/AuditTrail.cpp
#include "pch.h"
#include "WorkspaceCore/AuditTrail.h"

#include <algorithm>
#include <map>
#include <tuple>
#include <utility>

namespace Neuron::WorkspaceCore
{
namespace
{

struct Log
{
  Crypto::Hash256 device{};
  std::vector<Encoding::AuditBatch> batches;
  std::uint64_t unreadCount = 0; // versions that hold no batch that reads
};

/// The holes in the numbers of a log's batches, and what the batches say of themselves.
void AddSpans(const Log& _log, DeviceTrail& _outDevice, std::uint64_t& _outLastNanoseconds) noexcept
{
  std::uint64_t next = 1;
  std::uint64_t closedAt = 0;
  std::uint64_t holeCount = 0;
  for (const Encoding::AuditBatch& batch : _log.batches)
  {
    if (batch.number < next)
    {
      _outDevice.spans.push_back({.state = TrailState::Doubled,
                                  .sinceNanoseconds = std::min(closedAt, batch.openedAtNanoseconds),
                                  .untilNanoseconds = std::max(closedAt, batch.closedAtNanoseconds)});
    }
    if (batch.number > next)
    {
      holeCount += batch.number - next;
      _outDevice.spans.push_back(
        {.state = TrailState::Missing, .sinceNanoseconds = closedAt, .untilNanoseconds = std::max(closedAt, batch.openedAtNanoseconds)});
    }
    if (batch.gap)
    {
      _outDevice.spans.push_back({.state = TrailState::Interrupted,
                                  .sinceNanoseconds = batch.gap->sinceNanoseconds,
                                  .untilNanoseconds = batch.gap->untilNanoseconds});
    }
    next = batch.number + 1;
    closedAt = std::max(closedAt, batch.closedAtNanoseconds);
    _outDevice.uncounted += batch.uncounted;
    for (const Encoding::AuditOverflow& other : batch.others)
    {
      _outDevice.uncounted += other.count;
    }
  }
  if (_log.unreadCount > holeCount)
  {
    // More than the holes account for, so the last ones are among them.
    _outDevice.spans.push_back({.state = TrailState::Missing, .sinceNanoseconds = closedAt, .untilNanoseconds = 0});
  }
  _outLastNanoseconds = std::max(_outLastNanoseconds, closedAt);
}

[[nodiscard]] bool IsConfirmed(const Encoding::AuditEffect& _effect) noexcept
{
  return _effect.step == Encoding::JournalStep::Ended && PCode::EffectOf(_effect.outcome) != PCode::Effect::Unknown;
}

/// Which of two rows about one intent says more: one that ended, and of two such the later.
[[nodiscard]] bool SaysLess(const TrailEntry& _one, const TrailEntry& _other) noexcept
{
  const auto rank = [](const TrailEntry& _entry)
  {
    const auto* shown = std::get_if<TrailEffect>(&_entry.what);
    return std::tuple(shown != nullptr && shown->isConfirmed, _entry.atNanoseconds,
                      shown != nullptr && shown->effect.step == Encoding::JournalStep::Ended);
  };
  return rank(_one) < rank(_other);
}

} // namespace

AuditTrail ReadTrail(std::span<const LogVersion> _versions, std::span<const TrailDevice> _devices,
                     std::span<const TakenIntent> _taken) noexcept
{
  std::map<Crypto::Hash256, Log> logs;
  for (const LogVersion& version : _versions)
  {
    Log& log = logs[version.log];
    log.device = version.device;
    auto batch = version.batch
                   ? Encoding::ReadAuditBatch(*version.batch)
                   : std::expected<Encoding::AuditBatch, Encoding::EncodingFault>(std::unexpected(Encoding::EncodingFault::Truncated));
    if (batch)
    {
      log.batches.push_back(std::move(*batch));
    }
    else
    {
      log.unreadCount += 1;
    }
  }

  AuditTrail trail;
  std::map<Crypto::Hash256, DeviceTrail> devices;
  std::map<Crypto::Hash256, std::uint64_t> lastOf; // the end of each device's last batch
  // By task, intent and device. What one device says never takes the place of what another said.
  std::map<std::tuple<Crypto::Hash256, Crypto::Hash256, Crypto::Hash256>, TrailEntry> effects;
  for (auto& [name, log] : logs)
  {
    std::ranges::stable_sort(log.batches, {}, &Encoding::AuditBatch::number);
    DeviceTrail& device = devices[log.device];
    device.device = log.device;
    if (lastOf.contains(log.device) && !log.batches.empty())
    {
      device.spans.push_back({.state = TrailState::Doubled,
                              .sinceNanoseconds = log.batches.front().openedAtNanoseconds,
                              .untilNanoseconds = log.batches.back().closedAtNanoseconds});
    }
    AddSpans(log, device, lastOf[log.device]);
    for (const Encoding::AuditBatch& batch : log.batches)
    {
      for (const Encoding::AuditUse& use : batch.uses)
      {
        trail.entries.push_back({.atNanoseconds = use.firstNanoseconds, .device = log.device, .what = use});
      }
      for (const Encoding::AuditEffect& effect : batch.effects)
      {
        TrailEntry entry{.atNanoseconds = effect.atNanoseconds,
                         .device = log.device,
                         .what = TrailEffect{.effect = effect, .hasRow = true, .isConfirmed = IsConfirmed(effect)}};
        const auto [held, isNew] = effects.try_emplace({effect.task, effect.intent, log.device}, entry);
        if (!isNew && SaysLess(held->second, entry))
        {
          held->second = entry;
        }
      }
    }
  }
  for (const TakenIntent& taken : _taken)
  {
    TrailEffect shown{.effect = {}, .hasRow = false, .isConfirmed = false, .isByTaker = true};
    shown.effect.task = taken.task;
    shown.effect.intent = taken.intent;
    const auto [held, isNew] =
      effects.try_emplace({taken.task, taken.intent, taken.device}, TrailEntry{.atNanoseconds = 0, .device = taken.device, .what = shown});
    if (auto* effect = std::get_if<TrailEffect>(&held->second.what); effect != nullptr)
    {
      effect->isByTaker = true;
    }
  }
  for (const auto& [name, entry] : effects)
  {
    trail.entries.push_back(entry);
  }
  std::ranges::stable_sort(trail.entries, {}, [](const TrailEntry& _entry) { return std::pair(_entry.atNanoseconds, _entry.device); });

  std::map<Crypto::Hash256, TrailDevice> known;
  for (const TrailDevice& device : _devices)
  {
    known[device.device] = device;
    devices[device.device].device = device.device;
  }
  for (auto& [name, device] : devices)
  {
    std::ranges::stable_sort(device.spans, {}, &TrailSpan::sinceNanoseconds);
    const auto last = lastOf.find(name);
    const auto held = known.find(name);
    const TrailDevice about = held != known.end() ? held->second : TrailDevice{.device = name};
    // What it used in the last minutes before it was heard may still be in a batch that is not written.
    const std::uint64_t heard =
      about.heardUntilNanoseconds > Encoding::AUDIT_BATCH_NANOSECONDS ? about.heardUntilNanoseconds - Encoding::AUDIT_BATCH_NANOSECONDS : 0;
    // Its own batches can say more than that, but not beyond when it was heard: a log may hold any time.
    const std::uint64_t until = std::min(std::max(heard, last != lastOf.end() ? last->second : 0), about.heardUntilNanoseconds);
    if (last == lastOf.end())
    {
      device.spans.push_back({.state = TrailState::NeverHeard, .sinceNanoseconds = 0, .untilNanoseconds = 0});
    }
    else if (until != 0) // else nothing but the log itself says how far it reaches
    {
      device.spans.push_back({.state = TrailState::Complete, .sinceNanoseconds = 0, .untilNanoseconds = until});
    }
    if (about.isRemoved)
    {
      device.spans.push_back({.state = TrailState::Lost, .sinceNanoseconds = until, .untilNanoseconds = 0});
    }
    trail.devices.push_back(std::move(device));
  }
  return trail;
}

} // namespace Neuron::WorkspaceCore
