// RuntimeServiceCore/PlacementPlan.cpp
#include "pch.h"
#include "RuntimeServiceCore/PlacementPlan.h"

#include "Crypto/HashKind.h"
#include "PCode/ComponentFile.h"
#include "RuntimeServiceCore/CallParts.h"
#include "WorkspaceCore/Machines.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::RuntimeServiceCore
{
namespace
{

using Encoding::Fact;

[[nodiscard]] Fact FactOf(Encoding::TaskSensitivity _sensitivity) noexcept
{
  switch (_sensitivity)
  {
  case Encoding::TaskSensitivity::NotSensitive:
    return Fact::No;
  case Encoding::TaskSensitivity::Sensitive:
    return Fact::Yes;
  case Encoding::TaskSensitivity::Unknown:
    break; // which placement takes for sensitive
  }
  return Fact::Unknown;
}

/// The written one stands until the measured one is far from it, so that two machines that are about as near don't
/// change places with every call.
[[nodiscard]] std::optional<std::uint64_t> LatencyBetween(std::optional<std::uint64_t> _written,
                                                          std::optional<std::uint64_t> _measured) noexcept
{
  return _measured && WorkspaceCore::IsLatencyWorthWriting(_written, *_measured) ? _measured : _written;
}

} // namespace

void KnownManifests::Keep(const Crypto::Hash256& _app, const Encoding::AppManifest& _manifest, std::uint64_t _nowNanoseconds) noexcept
{
  if (!m_apps.contains(_app) && m_apps.size() == APPS_MAX)
  {
    m_apps.erase(std::ranges::min_element(m_apps, {}, [](const auto& _entry) { return _entry.second.atNanoseconds; }));
  }
  m_apps[_app] = {.manifest = _manifest, .atNanoseconds = _nowNanoseconds};
}

void KnownManifests::Forget(const Crypto::Hash256& _app) noexcept
{
  m_apps.erase(_app);
}

void KnownManifests::ForgetAll() noexcept
{
  m_apps.clear();
}

const Encoding::AppManifest* KnownManifests::Find(const Crypto::Hash256& _app, std::uint64_t _nowNanoseconds) const noexcept
{
  const auto found = m_apps.find(_app);
  return found == m_apps.end() || _nowNanoseconds - found->second.atNanoseconds >= KEPT_NANOSECONDS ? nullptr : &found->second.manifest;
}

PlacementPlan::PlacementPlan(const Crypto::Hash256& _object, Encoding::HostsFound _found,
                             const std::optional<Encoding::ActiveBinding>& _binding, EpochKeys& _keys, KnownManifests& _manifests) noexcept
  : m_object(_object),
    m_found(std::move(_found)),
    m_binding(_binding),
    m_keys(&_keys),
    m_manifests(&_manifests)
{
  for (const Encoding::HostCandidate& host : m_found.hosts)
  {
    if (host.isThisDevice)
    {
      m_holdsData[host.device] = Fact::Yes; // unless the store says that the object is not here
    }
  }
}

std::optional<AppAsk> PlacementPlan::Next(std::uint64_t _nowNanoseconds) noexcept
{
  if (m_isWaiting)
  {
    return std::nullopt;
  }
  if (m_step == Step::SyncState)
  {
    // This device is not asked after: the store never tells itself what it holds (ADR-111).
    Encoding::ReadSyncState read{.object = m_object, .devices = {}};
    for (const Encoding::HostCandidate& host : m_found.hosts)
    {
      if (!host.isThisDevice)
      {
        read.devices.push_back(host.device);
      }
    }
    if (m_found.hosts.size() > 1 && !read.devices.empty()) // where there is one machine, its data weighs against nothing
    {
      m_isWaiting = true;
      return AppAsk{Encoding::RuntimeToStore{std::move(read)}};
    }
    m_step = Step::Object;
  }
  if (m_step == Step::Object)
  {
    if (!m_binding)
    {
      m_isWaiting = true;
      return AppAsk{Encoding::RuntimeToStore{Encoding::ReadObject{.object = m_object}}};
    }
    if (const Encoding::AppManifest* manifest = m_manifests->Find(m_binding->app, _nowNanoseconds))
    {
      TakeNeeds(*manifest, m_binding->component);
    }
    else
    {
      m_step = Step::App;
      m_loading.emplace(m_binding->app, m_binding->component, nullptr, std::vector<Crypto::Hash256>{}, *m_keys, LoadUntil::Manifest);
    }
  }
  if (m_step == Step::App && m_binding && m_loading)
  {
    if (auto ask = m_loading->Next())
    {
      m_isWaiting = true;
      return ask;
    }
    if (const LoadedApp* const app = m_loading->Loaded())
    {
      m_manifests->Keep(m_binding->app, app->manifest, _nowNanoseconds);
      TakeNeeds(app->manifest, m_binding->component);
    }
    m_loading.reset();
    m_step = Step::Ended;
  }
  return std::nullopt;
}

void PlacementPlan::Take(std::span<const std::uint8_t> _record, std::uint64_t /*_nowNanoseconds*/) noexcept
{
  m_isWaiting = false;
  switch (m_step)
  {
  case Step::SyncState:
    TakeSyncState(_record);
    m_step = Step::Object;
    return;
  case Step::Object:
    TakeObject(_record);
    return;
  case Step::App:
    if (!m_loading)
    {
      return;
    }
    if (_record.empty())
    {
      m_loading->TakeEnd();
    }
    else
    {
      m_loading->Take(_record);
    }
    return;
  case Step::Ended:
    return;
  }
}

void PlacementPlan::TakeSyncState(std::span<const std::uint8_t> _record) noexcept
{
  const auto answer = Encoding::ReadRuntimeToStoreAnswer(_record);
  if (!answer)
  {
    return;
  }
  if (answer->outcome == PCode::Outcome::Rejected && answer->detail == static_cast<std::uint32_t>(Encoding::ServiceDetail::NotHere))
  {
    m_holdsData.clear();
    for (const Encoding::HostCandidate& host : m_found.hosts)
    {
      if (host.isThisDevice)
      {
        m_holdsData[host.device] = Fact::No;
      }
    }
    return;
  }
  const auto read = DoneResultsOf<Encoding::SyncStateRead>(answer);
  if (read == std::nullopt ||
      read->missingCounts.size() + std::ranges::count(m_found.hosts, true, &Encoding::HostCandidate::isThisDevice) != m_found.hosts.size())
  {
    return;
  }
  // A device lacks a change until its own store said that it holds it, so none is said to have the data too early.
  std::size_t next = 0;
  for (const Encoding::HostCandidate& host : m_found.hosts)
  {
    if (!host.isThisDevice)
    {
      m_holdsData[host.device] = read->missingCounts[next++] == 0 ? Fact::Yes : Fact::No;
    }
  }
}

void PlacementPlan::TakeObject(std::span<const std::uint8_t> _record) noexcept
{
  m_step = Step::Ended;
  const auto read = DoneResultsOf<Encoding::ObjectRead>(Encoding::ReadRuntimeToStoreAnswer(_record));
  const auto creation = read != std::nullopt && Crypto::HashOf(Crypto::HashKind::Change, read->creation) == m_object
                          ? Encoding::ReadChange(read->creation)
                          : std::unexpected(Encoding::EncodingFault::Truncated);
  const auto* created = creation ? std::get_if<Encoding::CreateObject>(&creation->body) : nullptr;
  if (created == nullptr)
  {
    return; // it is not on this device
  }
  if (!created->binding)
  {
    m_needs = ComponentNeeds{}; // no component runs for it: the broker serves its calls (ADR-088)
    return;
  }
  m_binding = created->binding;
  m_step = Step::Object;
}

void PlacementPlan::TakeNeeds(const Encoding::AppManifest& _manifest, const Crypto::Hash256& _component) noexcept
{
  m_step = Step::Ended;
  m_needs = NeedsOf(_manifest, _component);
}

Encoding::RankHosts PlacementPlan::Ranking(const PlacementKnowledge& _knowledge) const noexcept
{
  Encoding::RankHosts rank;
  rank.object = m_object;
  rank.needs.isSensitive = FactOf(m_found.sensitivity);
  // The device that decides the task limits it, and this one goes by what it has heard of that (ADR-093).
  rank.needs.isRegionLimited = m_found.limit.isLimited ? Fact::Yes : Fact::No;
  rank.needs.regions = m_found.limit.regions;
  if (m_needs)
  {
    rank.needs.hardware = m_needs->hardware;
    rank.needs.memoryBytes = m_needs->memoryBytes <= MEMORY_EVERY_MACHINE_HAS_BYTES ? 0 : m_needs->memoryBytes;
  }
  for (const Encoding::HostCandidate& host : m_found.hosts)
  {
    const auto measured = _knowledge.measured.find(host.device);
    const auto holds = m_holdsData.find(host.device);
    // The broker names a host only while the hosting decision that lets it act for the object is in force, so the object
    // is placed there, its capabilities are valid there and it keeps the object.
    Encoding::PlacementCandidate& candidate =
      rank.hosts.emplace_back(Encoding::PlacementCandidate{.host = host,
                                                           .measured = {},
                                                           .reachesObjects = Fact::Yes,
                                                           .isCleared = Fact::Yes,
                                                           .hasCapabilities = Fact::Yes,
                                                           .holdsData = holds == m_holdsData.end() ? Fact::Unknown : holds->second,
                                                           .isYours = Fact::Yes});
    if (measured != _knowledge.measured.end())
    {
      candidate.measured = measured->second;
    }
    candidate.measured.latencyMicroseconds = LatencyBetween(candidate.measured.latencyMicroseconds, host.latencyMicroseconds);
  }
  rank.weights = _knowledge.weights;
  rank.energyHere = _knowledge.energyHere;
  if (const auto chosen = _knowledge.chosen.find(m_object); chosen != _knowledge.chosen.end())
  {
    rank.chosen = chosen->second;
  }
  return rank;
}

PlacementExplained PlacementPlan::Explain(Encoding::HostsRanked _ranked, const PlacementKnowledge& _knowledge) const noexcept
{
  return {
    .ranked = std::move(_ranked), .choices = _knowledge.choices, .machines = _knowledge.machines, .areNeedsKnown = m_needs.has_value()};
}

} // namespace Neuron::RuntimeServiceCore
