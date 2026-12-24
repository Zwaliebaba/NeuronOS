// Views/WhatStops.cpp
#include "pch.h"
#include "Views/WhatStops.h"

#include "Encoding/Effect.h"

#include <algorithm>
#include <map>
#include <string_view>
#include <tuple>
#include <variant>

namespace Neuron::Views
{
namespace
{

constexpr std::uint64_t MICROCENTS_PER_CENT = 1'000'000;

[[nodiscard]] std::string_view EffectWords(std::uint8_t _kind) noexcept
{
  switch (static_cast<Encoding::EffectKind>(_kind))
  {
  case Encoding::EffectKind::Booking:
    return "bookings";
  case Encoding::EffectKind::Message:
    return "messages";
  case Encoding::EffectKind::Payment:
    return "payments";
  case Encoding::EffectKind::SendData:
    break;
  }
  return "something this build has no word for";
}

} // namespace

bool WhatStops::IsNothing() const noexcept
{
  return tasks.empty() && runs.empty() && amounts.empty() && unlistedCount == 0;
}

WhatStops WhatStopsOf(const Encoding::WhatRestsOn& _resting) noexcept
{
  WhatStops stops;
  std::map<std::tuple<Crypto::Hash256, Crypto::Hash256, Crypto::Hash256>, StoppingRun> runs;
  const auto runAt = [&runs](const Crypto::Hash256& _task, const Crypto::Hash256& _object, const Crypto::Hash256& _host,
                             std::uint64_t _expiresAtNanoseconds) -> StoppingRun&
  {
    StoppingRun& run =
      runs.try_emplace({_task, _object, _host}, StoppingRun{.task = _task, .object = _object, .host = _host}).first->second;
    run.expiresAtNanoseconds = std::max(run.expiresAtNanoseconds, _expiresAtNanoseconds);
    return run;
  };
  for (const Encoding::KnownHosting& hosting : _resting.hostings)
  {
    runAt(hosting.task, hosting.object, hosting.host, 0).isHosted = true;
  }
  for (const Encoding::RestingApproval& approval : _resting.approvals)
  {
    if (const auto* allowed = std::get_if<Encoding::AllowHosting>(&approval.body))
    {
      for (const Crypto::Hash256& object : allowed->objects)
      {
        static_cast<void>(runAt(approval.task, object, allowed->host, allowed->expiresAtNanoseconds));
      }
    }
    else if (const auto* spending = std::get_if<Encoding::AllowSpending>(&approval.body))
    {
      stops.amounts.push_back({.task = approval.task, .spending = *spending});
    }
    else if (!std::ranges::contains(stops.tasks, approval.task))
    {
      stops.tasks.push_back(approval.task);
    }
  }
  stops.runs.reserve(runs.size());
  for (const auto& [place, run] : runs)
  {
    stops.runs.push_back(run);
  }
  std::ranges::sort(stops.tasks);
  const auto beyond = [](std::uint32_t _count, std::size_t _listed) { return _count > _listed ? _count - _listed : std::size_t{0}; };
  stops.unlistedCount = beyond(_resting.approvalCount, _resting.approvals.size()) + beyond(_resting.hostingCount, _resting.hostings.size());
  return stops;
}

const ShownObject* FindObject(const ShownWorkspace& _workspace, const Crypto::Hash256& _object) noexcept
{
  for (const ShownTask& task : _workspace.tasks)
  {
    if (const auto found = std::ranges::find(task.objects, _object, &ShownObject::object); found != task.objects.end())
    {
      return &*found;
    }
  }
  return nullptr;
}

std::string AmountWords(const Encoding::AllowSpending& _spending, const ShownWorkspace& _workspace) noexcept
{
  std::string who;
  switch (_spending.who.kind)
  {
  case Encoding::PrincipalKind::Device:
    who = DeviceWords(_workspace, _spending.who.name);
    break;
  case Encoding::PrincipalKind::Agent:
    who = Filled("Agent {}", {ShortWords(_spending.who.name)});
    break;
  case Encoding::PrincipalKind::ActiveObject:
  {
    const ShownObject* const object = FindObject(_workspace, _spending.who.name);
    who = object != nullptr ? ObjectWords(_workspace, *object) : Filled("Object {}", {ShortWords(_spending.who.name)});
    break;
  }
  }
  // Rounded up, so that it never says less than what may be spent.
  const std::uint64_t cents = _spending.costMicrocentsMax / MICROCENTS_PER_CENT + (_spending.costMicrocentsMax % MICROCENTS_PER_CENT != 0);
  return Filled("Up to {} cents for {} by {}, until {}",
                {std::to_string(cents), EffectWords(_spending.kind), who, TimeWords(_spending.expiresAtNanoseconds)});
}

} // namespace Neuron::Views
