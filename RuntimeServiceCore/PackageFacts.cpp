// RuntimeServiceCore/PackageFacts.cpp
#include "pch.h"
#include "RuntimeServiceCore/PackageFacts.h"

#include "Encoding/Change.h"
#include "Encoding/RuntimeInstanceCalls.h"
#include "RuntimeServiceCore/AppLinks.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <tuple>
#include <utility>

namespace Neuron::RuntimeServiceCore
{

namespace
{

using Views::PackageEnd;

/// The different names of publishers that a question compares a new one with (AGENTS.md R16).
constexpr std::size_t KNOWN_PUBLISHERS_MAX = 256;

/// The version of an app that stands for it: the last that the next one follows.
[[nodiscard]] const SurveyedVersion* NewestOf(const SurveyedApp& _app) noexcept
{
  const auto followed = std::ranges::find_last(_app.versions, true, &SurveyedVersion::isFollowed);
  return followed.empty() ? nullptr : &followed.front();
}

[[nodiscard]] Views::PackageApp Named(const SurveyedApp& _app) noexcept
{
  const SurveyedVersion* const newest = NewestOf(_app);
  return newest == nullptr ? Views::PackageApp{.app = _app.app, .name = {}, .publisher = {}}
                           : Views::PackageApp{.app = _app.app,
                                               .name = newest->manifest.name,
                                               .publisher = newest->manifest.publisher,
                                               .version = newest->manifest.version};
}

void AddNames(const SurveyedApps& _apps, Views::PackageFacts& _outFacts) noexcept
{
  _outFacts.knownApps.reserve(_apps.apps.size());
  for (const SurveyedApp& app : _apps.apps)
  {
    Views::PackageAppNames known{.app = app.app, .names = {}};
    for (const SurveyedVersion& version : app.versions)
    {
      if (!std::ranges::contains(known.names, version.manifest.name))
      {
        known.names.push_back(version.manifest.name);
      }
    }
    _outFacts.knownApps.push_back(std::move(known));
  }
}

void AddPublishers(const SurveyedApps& _apps, Views::PackageFacts& _outFacts) noexcept
{
  std::vector<Encoding::AppPublisher>& known = _outFacts.knownPublishers;
  for (const SurveyedApp& app : _apps.apps)
  {
    for (const SurveyedVersion& version : app.versions)
    {
      const std::optional<Encoding::AppPublisher>& publisher = version.manifest.publisher;
      if (!publisher || app.origin != OriginOf(version.manifest))
      {
        continue; // a device that was taken over can write a version of any app, by whomever it likes
      }
      _outFacts.isPublisherKnown =
        _outFacts.isPublisherKnown || (_outFacts.manifest.publisher && _outFacts.manifest.publisher->keys == publisher->keys);
      if (known.size() < KNOWN_PUBLISHERS_MAX && !std::ranges::contains(known, *publisher))
      {
        known.push_back(*publisher);
      }
    }
  }
}

} // namespace

bool HasAsNewest(const SurveyedApp& _app, const Crypto::Hash256& _number) noexcept
{
  return std::ranges::count(_app.versions, true, &SurveyedVersion::isFollowed) == 1 && NewestOf(_app)->number == _number;
}

std::map<Crypto::Hash256, PCode::InterfaceShape> ImportsOutOf(const Encoding::AppManifest& _manifest) noexcept
{
  std::map<Crypto::Hash256, PCode::InterfaceShape> imports;
  for (std::uint32_t index = 0; index < _manifest.components.size(); ++index)
  {
    for (const PCode::InterfaceShape& entry : _manifest.components[index].interfaces)
    {
      if (entry.role == PCode::InterfaceRole::Imported && FindLink(_manifest, index, entry.hash) == nullptr)
      {
        imports.emplace(entry.hash, entry);
      }
    }
  }
  return imports;
}

PackageEnd FaultOf(const AppPackage::Package& _package, std::span<const PCode::InterfaceShape> _known) noexcept
{
  const Encoding::AppManifest& manifest = _package.checked.manifest;
  if (std::ranges::any_of(manifest.components, [](const Encoding::AppComponent& _component) { return BuildToRun(_component) == nullptr; }))
  {
    return PackageEnd::ForLaterVersion;
  }
  switch (CheckLinks(manifest, _known))
  {
  case LinkFault::None:
    break;
  case LinkFault::ImportWithoutEnd:
    // NeuronCore has to provide it, and this build doesn't.
    return PackageEnd::ForLaterVersion;
  default:
    return PackageEnd::WrongLinks;
  }
  for (std::uint32_t index = 0; index < manifest.components.size(); ++index)
  {
    if (FusedGroupOf(manifest, index).size() > Encoding::INSTANCE_MEMBERS_MAX)
    {
      return PackageEnd::WrongLinks;
    }
  }
  return ImportsOutOf(manifest).size() > APP_IMPORTS_MAX ? PackageEnd::AsksTooMuch : PackageEnd::None;
}

std::expected<Views::PackageFacts, PackageEnd> FactsOf(const AppPackage::Package& _package, const PackageWish& _wish,
                                                       const SurveyedApps& _apps, std::span<const PCode::InterfaceShape> _known,
                                                       const ObjectsOf& _objectsOf) noexcept
{
  Views::PackageFacts facts;
  facts.number = _package.number;
  facts.manifest = _package.checked.manifest;
  facts.task = _wish.task;
  facts.isFromStore = _wish.storedIn.has_value();
  facts.unreadAppCount = _apps.unreadCount;
  AddPublishers(_apps, facts);
  AddNames(_apps, facts);

  // Anybody can copy a mark, so one is a version of an app only by the hand that made the app.
  const AppOrigin origin = OriginOf(facts.manifest);
  const SurveyedApp* app = nullptr;
  bool isHadByOne = false;
  for (const SurveyedApp& have : _apps.apps)
  {
    if (have.origin == origin)
    {
      if (!facts.isFromStore && HasAsNewest(have, facts.number))
      {
        if (!origin.publisher || _wish.picked == have.app)
        {
          return std::unexpected(PackageEnd::AlreadyNewest);
        }
        isHadByOne = true; // another that is the same app may still lack it
        continue;
      }
      facts.candidates.push_back(Named(have));
      const bool isMeant = facts.isFromStore ? _wish.storedIn == have.app : _wish.picked == have.app;
      // Two that are the same app came in apart. The first one that lacks it is taken until the person picks the other.
      const bool isByDefault = !facts.isFromStore && !_wish.picked && origin.publisher && app == nullptr;
      app = isMeant || isByDefault ? &have : app;
    }
    else if (std::ranges::any_of(have.versions,
                                 [&origin](const SurveyedVersion& _version) { return _version.manifest.mark == origin.mark; }))
    {
      facts.bearsMarkOf.push_back(Named(have));
    }
  }
  if (isHadByOne && app == nullptr)
  {
    return std::unexpected(PackageEnd::AlreadyNewest);
  }
  if (facts.isFromStore && (app == nullptr || HasAsNewest(*app, facts.number)))
  {
    return std::unexpected(app == nullptr ? PackageEnd::NotInStore : PackageEnd::AlreadyNewest);
  }

  std::map<Crypto::Hash256, PCode::InterfaceShape> importsBefore;
  if (app != nullptr)
  {
    facts.app = app->app;
    facts.follows = app->follows;
    for (const SurveyedVersion& version : app->versions)
    {
      if (version.isFollowed)
      {
        facts.before.push_back(
          {.change = version.change, .number = version.number, .name = version.manifest.name, .version = version.manifest.version});
        facts.isLowerThanYours = facts.isLowerThanYours || version.manifest.version > facts.manifest.version;
        importsBefore.merge(ImportsOutOf(version.manifest));
      }
    }
    facts.objects = _objectsOf(app->app);
    // First those that matter most.
    std::ranges::sort(
      facts.objects, {}, [](const Views::PackageObject& _object)
      { return std::tuple(!_object.isRead, !_object.isTaskSensitive, !_object.mayRunOnNode, _object.task, _object.object); });
  }
  for (const auto& [hash, shape] : ImportsOutOf(facts.manifest))
  {
    facts.imports.push_back({.shape = shape,
                             .isNeuronCores = std::ranges::contains(_known, hash, &PCode::InterfaceShape::hash),
                             .isNew = app != nullptr && !importsBefore.contains(hash)});
  }
  std::ranges::stable_partition(facts.imports, &Views::PackageImport::isNew);
  return facts;
}

} // namespace Neuron::RuntimeServiceCore
