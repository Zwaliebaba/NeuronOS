// RuntimeServiceCore/AppShelf.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppShelf.h"

#include "RuntimeServiceCore/PackageFacts.h"
#include "RuntimeServiceCore/RuntimeCore.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

namespace Neuron::RuntimeServiceCore
{
namespace
{

constexpr std::uint64_t RETRY_NANOSECONDS = 5'000'000'000;
/// Nothing tells when the key for an app that could not be read has come.
constexpr std::uint64_t UNREAD_NANOSECONDS = 60'000'000'000;

[[nodiscard]] Views::ShownApp ShownOf(const SurveyedApp& _app, std::span<const PCode::InterfaceShape> _known) noexcept
{
  Views::ShownApp shown{.app = _app.app, .versions = {}, .isByStranger = false};
  std::map<Crypto::Hash256, std::size_t> askingCounts; // of the newest versions
  std::size_t newestCount = 0;
  for (const SurveyedVersion& version : _app.versions)
  {
    if (version.isFollowed)
    {
      ++newestCount;
      for (const auto& [hash, shape] : ImportsOutOf(version.manifest))
      {
        ++askingCounts[hash];
      }
    }
  }
  for (const SurveyedVersion& version : _app.versions)
  {
    Views::ShownAppVersion one{.change = version.change,
                               .number = version.number,
                               .name = version.manifest.name,
                               .publisher = version.manifest.publisher,
                               .version = version.manifest.version,
                               .isNewest = version.isFollowed,
                               .isByMaker = _app.origin == OriginOf(version.manifest),
                               .imports = {}};
    for (const auto& [hash, shape] : ImportsOutOf(version.manifest))
    {
      one.imports.push_back({.shape = shape,
                             .isNeuronCores = std::ranges::contains(_known, hash, &PCode::InterfaceShape::hash),
                             .isNew = version.isFollowed && askingCounts[hash] != newestCount});
    }
    shown.versions.push_back(std::move(one));
  }
  return shown;
}

} // namespace

std::optional<RunningVersion> RunningVersionOf(const SurveyedApp& _app) noexcept
{
  // Those that are not followed stand in line with all others, and the last of them is before the ones that are.
  const bool isOne = std::ranges::count(_app.versions, true, &SurveyedVersion::isFollowed) == 1;
  const auto running = std::ranges::find_last(_app.versions, isOne, &SurveyedVersion::isFollowed);
  if (running.empty() || !_app.origin || _app.origin != OriginOf(running.front().manifest))
  {
    return std::nullopt;
  }
  return RunningVersion{.change = running.front().change, .manifest = running.front().manifest};
}

AppShelf::AppShelf(CallBook& _calls, std::function<void()> _onChanged) noexcept
  : m_calls(_calls),
    m_onChanged(std::move(_onChanged)),
    m_known(KnownInterfaces(StandardInterfaces())),
    m_survey(_calls, m_keys)
{
}

const std::vector<Views::ShownApp>& AppShelf::Shown() const noexcept
{
  return m_shown;
}

const RunningVersion* AppShelf::RunningOf(const Crypto::Hash256& _app) const noexcept
{
  const auto found = m_running.find(_app);
  return found != m_running.end() ? &found->second : nullptr;
}

void AppShelf::Begin() noexcept
{
  m_isOn = true;
  if (!m_apps.empty())
  {
    Look();
  }
}

void AppShelf::Rest() noexcept
{
  m_isOn = false;
  m_isLooking = false;
  m_isStale = false;
  m_atNanoseconds = 0;
  m_survey.Drop();
}

void AppShelf::OnApps(const std::set<Crypto::Hash256>& _apps) noexcept
{
  const bool hasOther = !std::ranges::includes(m_apps, _apps);
  m_apps.insert(_apps.begin(), _apps.end());
  if (hasOther)
  {
    Look();
  }
}

void AppShelf::OnWritten(const Crypto::Hash256& _object) noexcept
{
  if (m_apps.contains(_object))
  {
    Look();
  }
}

void AppShelf::OnTime() noexcept
{
  if (m_atNanoseconds != 0 && m_atNanoseconds <= m_calls.Now().monotonicNanoseconds)
  {
    Look();
  }
}

std::uint64_t AppShelf::NextNanoseconds() const noexcept
{
  return m_atNanoseconds;
}

void AppShelf::Look() noexcept
{
  if (!m_isOn)
  {
    return;
  }
  if (std::exchange(m_isLooking, true))
  {
    m_isStale = true;
    return;
  }
  m_isStale = false;
  m_atNanoseconds = 0;
  m_survey.Run(
    [this](std::optional<SurveyedApps>&& _found)
    {
      m_isLooking = false;
      if (!_found || _found->unreadCount != 0)
      {
        m_atNanoseconds = m_calls.Now().monotonicNanoseconds + (_found ? UNREAD_NANOSECONDS : RETRY_NANOSECONDS);
      }
      if (_found)
      {
        Take(*_found);
      }
      if (m_isStale)
      {
        Look();
      }
    });
}

void AppShelf::Take(const SurveyedApps& _found) noexcept
{
  std::vector<Views::ShownApp> shown;
  shown.reserve(_found.apps.size());
  std::map<Crypto::Hash256, RunningVersion> runningOnes;
  for (const SurveyedApp& app : _found.apps)
  {
    shown.push_back(ShownOf(app, m_known));
    if (std::optional<RunningVersion> running = RunningVersionOf(app))
    {
      runningOnes.emplace(app.app, *std::move(running));
    }
    else
    {
      shown.back().isByStranger = !app.versions.empty();
    }
  }
  if (shown != m_shown || runningOnes != m_running)
  {
    m_running = std::move(runningOnes);
    m_shown = std::move(shown);
    m_onChanged();
  }
}

} // namespace Neuron::RuntimeServiceCore
