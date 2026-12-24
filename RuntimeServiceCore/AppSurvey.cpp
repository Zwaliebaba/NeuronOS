// RuntimeServiceCore/AppSurvey.cpp
#include "pch.h"
#include "RuntimeServiceCore/AppSurvey.h"

#include "AppPackage/AppPublication.h"
#include "Crypto/HashKind.h"

#include <algorithm>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

/// The apps of one installation that are read (AGENTS.md R16). Those beyond count as unread.
constexpr std::size_t APPS_MAX = 4096;

} // namespace

AppOrigin OriginOf(const Encoding::AppManifest& _manifest) noexcept
{
  return {.mark = _manifest.mark, .publisher = _manifest.publisher ? std::optional(_manifest.publisher->keys) : std::nullopt};
}

AppSurvey::AppSurvey(CallBook& _calls, EpochKeys& _keys) noexcept
  : m_calls(_calls),
    m_keys(_keys)
{
}

void AppSurvey::Drop() noexcept
{
  ++m_run;
  m_onDone = {};
  m_toRead.clear();
  m_reading.reset();
  m_found = {};
}

void AppSurvey::Run(OnDone _onDone) noexcept
{
  Drop();
  m_onDone = std::move(_onDone);
  ListAfter(std::nullopt);
}

void AppSurvey::ListAfter(const std::optional<Crypto::Hash256>& _after) noexcept
{
  m_calls.AskStore(Encoding::ListObjects{.objectType = Encoding::APP_OBJECT_TYPE, .after = _after},
                   [this, run = m_run](std::optional<Encoding::RuntimeToStoreAnswer>&& _answer)
                   {
                     if (run != m_run)
                     {
                       return;
                     }
                     const auto* const listed = _answer && _answer->outcome == PCode::Outcome::Done && _answer->results
                                                  ? std::get_if<Encoding::ObjectsListed>(&*_answer->results)
                                                  : nullptr;
                     if (listed == nullptr)
                     {
                       const OnDone onDone = std::move(m_onDone);
                       Drop();
                       onDone(std::nullopt);
                       return;
                     }
                     for (const Crypto::Hash256& app : listed->objects)
                     {
                       if (m_toRead.size() < APPS_MAX)
                       {
                         m_toRead.push_back(app);
                       }
                       else
                       {
                         ++m_found.unreadCount;
                       }
                     }
                     if (!listed->isLast && !listed->objects.empty() && m_found.unreadCount == 0)
                     {
                       ListAfter(Crypto::Hash256(listed->objects.back()));
                       return;
                     }
                     NextApp();
                   });
}

void AppSurvey::NextApp() noexcept
{
  if (m_toRead.empty())
  {
    const OnDone onDone = std::move(m_onDone);
    SurveyedApps found = std::move(m_found);
    Drop();
    onDone(std::move(found));
    return;
  }
  const Crypto::Hash256 app = m_toRead.front();
  m_toRead.pop_front();
  m_reading =
    std::make_unique<Reading>(Reading{.history = AppHistory(app), .chunks = AppChunkReader(app, m_keys), .wanted = {}, .app = {}});
  m_reading->app.app = app;
  GoOn();
}

/// Asks the next question about the app that is being read, or ends with it.
void AppSurvey::GoOn() noexcept
{
  if (m_reading->history.Refusal())
  {
    // One without a version is no app yet: it was made, and publishing it was cut off.
    EndApp(m_reading->history.IsWithoutVersion());
    return;
  }
  const auto next = [this]() -> std::optional<AppAsk>
  {
    if (!m_reading->history.HasEnded())
    {
      return m_reading->history.Next();
    }
    if (m_reading->app.follows.empty())
    {
      Choose();
    }
    const std::size_t read = m_reading->app.versions.size();
    if (read == m_reading->wanted.size())
    {
      return std::nullopt;
    }
    const StoredAppVersion& version = m_reading->history.Versions()[m_reading->wanted[read]];
    if (!version.isAsSigned || version.contentVersion != Encoding::APP_CONTENT_VERSION || version.chunks.empty())
    {
      return std::nullopt;
    }
    return m_reading->chunks.AskFor(version.chunks.front());
  }();
  if (!next)
  {
    EndApp(m_reading->app.versions.size() == m_reading->wanted.size());
    return;
  }
  m_calls.AskRaw(*next,
                 [this, run = m_run](std::span<const std::uint8_t> _record)
                 {
                   if (run == m_run)
                   {
                     Take(_record);
                   }
                 });
}

/// Which versions are worth reading.
void AppSurvey::Choose() noexcept
{
  Reading& reading = *m_reading;
  const std::vector<AppVersion> places = reading.history.Places();
  const std::vector<std::size_t> line = VersionsInLine(places);
  reading.app.follows = WhatToFollow(reading.app.app, places);
  std::vector<std::size_t>& wanted = reading.wanted;
  for (std::size_t index = 0; index < places.size(); ++index)
  {
    if (std::ranges::binary_search(reading.app.follows, places[index].change))
    {
      wanted.push_back(index);
    }
  }
  reading.hasLine = !line.empty();
  if (reading.hasLine)
  {
    reading.firstInLine = line.front();
    wanted.push_back(line.front());
    wanted.insert(wanted.end(), line.end() - static_cast<std::ptrdiff_t>(std::min<std::size_t>(line.size(), 2)), line.end());
  }
  std::ranges::sort(wanted);
  wanted.erase(std::ranges::unique(wanted).begin(), wanted.end());
}

void AppSurvey::Take(std::span<const std::uint8_t> _record) noexcept
{
  Reading& reading = *m_reading;
  if (!reading.history.HasEnded())
  {
    if (_record.empty())
    {
      reading.history.TakeEnd();
    }
    else
    {
      reading.history.Take(_record);
    }
    GoOn();
    return;
  }
  const auto content = reading.chunks.Take(_record);
  if (!content)
  {
    EndApp(false);
    return;
  }
  if (*content)
  {
    const StoredAppVersion& version = reading.history.Versions()[reading.wanted[reading.app.versions.size()]];
    auto read = AppPackage::ReadPublication(**content);
    if (!read || read->chunkCount != version.chunks.size())
    {
      EndApp(false);
      return;
    }
    reading.app.versions.push_back({.change = version.place.change,
                                    .number = Crypto::HashOf(Crypto::HashKind::AppManifest, read->manifest),
                                    .manifest = std::move(read->publication.manifest),
                                    .chunks = version.chunks,
                                    .isFollowed = std::ranges::binary_search(reading.app.follows, version.place.change)});
  }
  GoOn();
}

void AppSurvey::EndApp(bool _isRead) noexcept
{
  const std::unique_ptr<Reading> ended = std::move(m_reading);
  Reading& reading = *ended;
  SurveyedApp& app = reading.app;
  if (!_isRead || reading.history.RestsOnUndecided() || (app.versions.empty() && reading.history.IsUndecided()))
  {
    ++m_found.unreadCount;
  }
  else if (!app.versions.empty())
  {
    if (reading.hasLine)
    {
      const auto first = std::ranges::find(reading.wanted, reading.firstInLine) - reading.wanted.begin();
      app.origin = OriginOf(app.versions[static_cast<std::size_t>(first)].manifest);
    }
    else
    {
      const AppOrigin origin = OriginOf(app.versions.front().manifest);
      if (std::ranges::all_of(app.versions, [&origin](const SurveyedVersion& _version) { return OriginOf(_version.manifest) == origin; }))
      {
        app.origin = origin;
      }
    }
    m_found.apps.push_back(std::move(app));
  }
  NextApp();
}

} // namespace Neuron::RuntimeServiceCore
