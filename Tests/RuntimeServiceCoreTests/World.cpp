// Tests/RuntimeServiceCoreTests/World.cpp
#include "pch.h"

#include "Tests/RuntimeServiceCoreTests/World.h"

#include "Encoding/SigningChain.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/ContentSeal.h"

#include <algorithm>

namespace Neuron::RuntimeServiceCoreTests
{

namespace
{

constexpr std::uint32_t LEDGER_POST = 0;
constexpr std::uint32_t READ_OPERATION = 1; // of every interface here that has a write and a read

template <class Answer> [[nodiscard]] Answer Refused(PCode::Outcome _outcome, Encoding::ServiceDetail _detail) noexcept
{
  return Answer{.outcome = _outcome, .detail = static_cast<std::uint32_t>(_detail), .results = std::nullopt};
}

} // namespace

AppToPublish MakeApp(const std::vector<std::vector<std::uint8_t>>& _files, std::uint64_t _version)
{
  std::vector<RuntimeServiceCore::ComponentToPublish> components;
  components.reserve(_files.size());
  for (const std::vector<std::uint8_t>& file : _files)
  {
    components.push_back({.file = file, .shape = ReadTestShape(file).value_or(PCode::ComponentShape{})});
  }
  std::vector<std::size_t> order;
  AppToPublish app;
  app.manifest = RuntimeServiceCore::DescribeApp({.name = "The tests' app", .mark = NameOf(6, 1), .version = _version}, components,
                                                 RuntimeServiceCore::KnownInterfaces(TestInterfaces()), order);
  for (const std::size_t place : order)
  {
    app.files.push_back(_files[place]);
  }
  return app;
}

Encoding::RuntimeToInstanceAnswer AnswerToStart(const Encoding::StartInstance& _start) noexcept
{
  for (const Encoding::InstanceMember& member : _start.members)
  {
    const auto shape = ReadTestShape(member.component);
    if (!shape)
    {
      return Refused<Encoding::RuntimeToInstanceAnswer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::None);
    }
    if (*shape != member.shape)
    {
      return Refused<Encoding::RuntimeToInstanceAnswer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::ShapeDiffers);
    }
  }
  return {.outcome = PCode::Outcome::Done, .detail = 0, .results = Encoding::InstanceStarted{}};
}

World::World() noexcept
{
  // Publishing the app seals every component, and the searches make a world for each of many thousand runs.
  static const World FIRST{Fresh{}};
  *this = FIRST;
}

World::World(Fresh) noexcept
{
  AddObject(APP_CREATION);
  Publish(MakeApp(EveryComponent()));
  AddObject(TALLY_CREATION, TALLY_COMPONENT);
  AddObject(VAULT_CREATION, VAULT_COMPONENT);
  AddObject(FRONT_CREATION, FRONT_COMPONENT);
  AddObject(LEDGER_CREATION, LEDGER_COMPONENT);
  AddObject(DECOY_CREATION, WRONG_COMPONENT);
  AddObject(FOREIGN_CREATION, TALLY_COMPONENT);
}

void World::Restart() noexcept
{
  instances.clear();
}

void World::StartCaller(std::vector<Encoding::ProgramImport> _imports, const Encoding::Principal& _holder) noexcept
{
  Encoding::StartedProgram program{
    .component = ComponentName(CALLER_COMPONENT), .app = APP, .holder = _holder, .arguments = {'c', 0}, .imports = std::move(_imports)};
  programIntent = RuntimeServiceCore::ProgramIntent(program, 1);
  kept[Encoding::STARTED_PROGRAMS_NAME] =
    Encoding::WriteStartedPrograms({.programs = {std::move(program)}}).value_or(std::vector<std::uint8_t>{});
}

void World::StartCaller() noexcept
{
  StartCaller(
    {Encoding::WatchImport{.object = TALLY},
     Encoding::ActiveObjectImport{
       .capability = {.object = TALLY, .delegation = Encoding::Delegation{.token = NameOf(9, 2), .hostingDecision = std::nullopt}},
       .interfaceHash = TALLY_INTERFACE},
     Encoding::ConsoleImport{}});
}

std::optional<Encoding::ServeCall> World::TakeLocalCall(const Encoding::SendCall& _send) noexcept
{
  if (_send.capability.object != TALLY || _send.receiver != EDGE)
  {
    return std::nullopt;
  }
  for (const Encoding::KeptValue& value : _send.kept)
  {
    kept[value.name] = value.bytes;
  }
  ++localSendCount;
  localSends.push_back(_send);
  localSendTasks.push_back(_send.task);
  Encoding::ServeCall call;
  call.callerDevice = EDGE;
  call.caller = _send.caller;
  call.capability = {.capability = _send.capability, .rights = Encoding::RIGHT_INVOKE, .expiresAtNanoseconds = std::nullopt};
  call.interfaceHash = _send.interfaceHash;
  call.operation = _send.operation;
  call.purpose = _send.purpose;
  call.fingerprint = Crypto::HashOf(Crypto::HashKind::Request, _send.values);
  call.values = _send.values;
  if (const auto* retry = std::get_if<Encoding::Retry>(&_send.purpose))
  {
    call.isBoundHere = retry->boundTo == EDGE;
  }
  if (const auto* lookUp = std::get_if<Encoding::LookUp>(&_send.purpose))
  {
    call.isBoundHere = lookUp->boundTo == EDGE;
  }
  localCalls.push_back(call);
  return call;
}

std::vector<std::uint8_t> SealedContent(std::span<const std::uint8_t> _content) noexcept
{
  RuntimeServiceCore::EpochKey key;
  std::ranges::copy(EPOCH_KEY, key.Fill().begin());
  return RuntimeServiceCore::SealContent(key, EPOCH, EDGE, _content).value_or(std::vector<std::uint8_t>{});
}

std::optional<std::vector<std::uint8_t>> OpenedContent(std::span<const std::uint8_t> _chunk) noexcept
{
  RuntimeServiceCore::EpochKey key;
  std::ranges::copy(EPOCH_KEY, key.Fill().begin());
  return RuntimeServiceCore::OpenContent(key, EPOCH, EDGE, _chunk);
}

std::expected<RuntimeServiceCore::RuntimeRecord, Encoding::EncodingFault>
OpenedRecord(const std::map<Crypto::Hash256, std::vector<std::uint8_t>>& _kept, const Crypto::Hash256& _name) noexcept
{
  const auto found = _kept.find(_name);
  const auto opened = found != _kept.end() ? RuntimeServiceCore::KeepingSeal{KEEPING_KEY}.OpenRecord(_name, found->second) : std::nullopt;
  return opened ? RuntimeServiceCore::ReadRuntimeRecord(*opened) : std::unexpected(Encoding::EncodingFault::Truncated);
}

void World::AddObject(const Creation& _creation, std::uint8_t _component) noexcept
{
  StoredObject stored;
  stored.creation = _creation.change;
  stored.created = _creation.created;
  stored.component = _component;
  stored.heads = {_creation.name};
  objects[_creation.name] = std::move(stored);
}

Crypto::Hash256 World::Publish(const AppToPublish& _app, std::vector<Crypto::Hash256> _follows)
{
  Encoding::AppPublication publication{.manifest = Encoding::WriteAppManifest(_app.manifest).value_or(std::vector<std::uint8_t>{}),
                                       .publisher = _app.publisher,
                                       .buildSizes = {}};
  std::vector<std::vector<std::uint8_t>> contents(1);
  for (const std::vector<std::uint8_t>& file : _app.files)
  {
    publication.buildSizes.push_back(file.size());
    contents.push_back(file);
  }
  contents[0] = Encoding::WriteAppPublication(publication).value_or(std::vector<std::uint8_t>{});
  return PublishContents(contents, std::move(_follows));
}

Crypto::Hash256 World::PublishContents(const std::vector<std::vector<std::uint8_t>>& _contents, std::vector<Crypto::Hash256> _follows,
                                       std::uint32_t _contentVersion)
{
  return CommitContents(APP, Encoding::APP_OBJECT_TYPE, _contents, std::move(_follows), _contentVersion);
}

void World::Republish(const Crypto::Hash256& _app)
{
  CopyVersion(_app, _app);
}

void World::CopyVersion(const Crypto::Hash256& _from, const Crypto::Hash256& _to)
{
  const auto last = Encoding::ReadManifest(objects[_from].versions.back().manifest);
  if (last)
  {
    Encoding::CommitVersion commit;
    commit.object = _to;
    commit.follows = objects[_to].heads;
    commit.objectType = last->objectType;
    commit.contentVersion = last->contentVersion;
    commit.chunks = last->chunks;
    Disregard(Commit(commit));
    --commitCount;
  }
}

Crypto::Hash256 World::WriteObject(const Crypto::Hash256& _object, std::span<const std::uint8_t> _content, std::uint32_t _contentVersion)
{
  return CommitContents(_object, objects[_object].created.objectType, {{_content.begin(), _content.end()}}, {}, _contentVersion);
}

Crypto::Hash256 World::CommitContents(const Crypto::Hash256& _object, std::uint32_t _objectType,
                                      const std::vector<std::vector<std::uint8_t>>& _contents, std::vector<Crypto::Hash256> _follows,
                                      std::uint32_t _contentVersion)
{
  Encoding::CommitVersion commit;
  commit.object = _object;
  commit.follows = _follows.empty() ? objects[_object].heads : std::move(_follows);
  commit.objectType = _objectType;
  commit.contentVersion = _contentVersion;
  for (const std::vector<std::uint8_t>& content : _contents)
  {
    const std::vector<std::uint8_t> chunk = SealedContent(content);
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Chunk, chunk);
    chunks[name] = chunk;
    commit.chunks.push_back({.address = name, .epoch = EPOCH, .writer = EDGE});
  }
  Disregard(Commit(commit));
  --commitCount; // the tests count what the runtime commits
  return Crypto::HashOf(Crypto::HashKind::Change, objects[_object].versions.back().change);
}

void World::Unpublish() noexcept
{
  StoredObject& app = objects[APP];
  app.versions.clear();
  app.versionIntents.clear();
  app.heads = {APP};
}

InstanceMove World::NextMove(FakeInstance& _instance) noexcept
{
  // The first answer the merge object's write gets is the one to its post. Told that nothing happened while the ledger
  // has the post, a component would be right to do the work some other way (ADR-046).
  const bool isRecord =
    _instance.component == TALLY_COMPONENT && _instance.entered.interfaceIndex == TALLY_EXPORT && _instance.entered.operation == RECORD;
  if (isRecord && !_instance.replies.empty() && ledger.total != 0 && PCode::EffectOf(_instance.replies[0].outcome) == PCode::Effect::None)
  {
    ledger.sawPostDenied = true;
  }
  const App& app = _instance.component == TALLY_COMPONENT     ? tallyApp
                   : _instance.component == CALLER_COMPONENT  ? callerApp
                   : _instance.component == VIEW_COMPONENT    ? callerApp
                   : _instance.component == WATCHER_COMPONENT ? callerApp
                   : _instance.component == FRONT_COMPONENT   ? frontApp
                                                              : vaultApp;
  const AppStep step = app ? app(_instance.entered.interfaceIndex, _instance.entered.operation, _instance.entered.values, _instance.replies)
                           : AppStep{AppFault{}};
  if (const auto* call = std::get_if<AppCall>(&step))
  {
    // A retry and a lookup carry the numbers of the call they are about, and take none of their own (ADR-046, ADR-116).
    const bool isFirst = call->attempt == PCode::CallAttempt::First;
    Encoding::CallOut callOut{.handle = call->handle,
                              .operation = call->operation,
                              .attempt = call->attempt,
                              .entryNumber = call->isSplittable ? 1u : 0u,
                              .callNumber = isFirst ? _instance.splittableCount : _instance.lastNumbers[call->handle],
                              .passedHandles = {},
                              .values = call->values};
    if (call->isSplittable && isFirst)
    {
      // A read is not counted (ADR-116): only the watch and the ledger's total are read across a link here.
      _instance.lastNumbers[call->handle] = _instance.splittableCount;
      const bool isRead = (_instance.component == CALLER_COMPONENT && call->handle == WATCH_HANDLE) || call->operation == READ_OPERATION;
      _instance.splittableCount += isRead ? 0 : 1;
    }
    return callOut;
  }
  _instance.isEntered = false;
  if (const auto* returned = std::get_if<AppReturn>(&step))
  {
    return Encoding::InstanceEntered{
      .end = Encoding::OperationReturned{.outcome = returned->outcome, .detail = 0, .handles = {}, .values = returned->values}};
  }
  return Encoding::InstanceEntered{
    .end = Encoding::InstanceFaulted{.kind = 1, .memberIndex = 0, .functionNumber = 0, .instructionIndex = 0, .stopNumber = 0}};
}

std::size_t World::VersionCount(const Crypto::Hash256& _object) const noexcept
{
  const auto found = objects.find(_object);
  return found == objects.end() ? 0 : found->second.versions.size();
}

std::size_t World::VersionCount(const Crypto::Hash256& _object, const Crypto::Hash256& _intent) const noexcept
{
  const auto found = objects.find(_object);
  if (found == objects.end())
  {
    return 0;
  }
  return static_cast<std::size_t>(std::ranges::count(found->second.versionIntents, std::optional(_intent)));
}

std::int64_t World::CounterValue(const Crypto::Hash256& _object) const noexcept
{
  std::int64_t sum = 0;
  const auto found = objects.find(_object);
  if (found == objects.end())
  {
    return 0;
  }
  for (const Encoding::StoredVersion& version : found->second.versions)
  {
    const auto manifest = Encoding::ReadManifest(version.manifest);
    if (!manifest || manifest->chunks.size() != 1)
    {
      continue;
    }
    const auto chunk = chunks.find(manifest->chunks[0].address);
    const auto content = chunk != chunks.end() ? OpenedContent(chunk->second) : std::nullopt;
    if (content && content->size() == 8)
    {
      sum += static_cast<std::int64_t>(Number64(*content, 0));
    }
  }
  return sum;
}

std::optional<std::vector<std::uint8_t>> World::Serve(RuntimeServiceCore::Neighbor _to, std::span<const std::uint8_t> _record) noexcept
{
  switch (_to)
  {
  case RuntimeServiceCore::Neighbor::Store:
    if (const auto request = Encoding::ReadRuntimeToStore(_record))
    {
      return ServeStore(*request);
    }
    return Encoding::WriteRuntimeToStoreAnswer(
             Refused<Encoding::RuntimeToStoreAnswer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::None))
      .value_or(std::vector<std::uint8_t>{});
  case RuntimeServiceCore::Neighbor::Broker:
    if (const auto request = Encoding::ReadRuntimeToBroker(_record))
    {
      return ServeBroker(*request);
    }
    return Encoding::WriteRuntimeToBrokerAnswer(
             Refused<Encoding::RuntimeToBrokerAnswer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::None))
      .value_or(std::vector<std::uint8_t>{});
  case RuntimeServiceCore::Neighbor::Placement:
  {
    Encoding::RuntimeToPlacementAnswer answer{.outcome = PCode::Outcome::Rejected, .detail = 0, .results = std::nullopt};
    const auto request = Encoding::ReadRuntimeToPlacement(_record);
    if (const auto* rank = request ? std::get_if<Encoding::RankHosts>(&*request) : nullptr)
    {
      askedRankings.push_back(*rank);
      Encoding::HostsRanked ranked;
      for (const Encoding::PlacementCandidate& candidate : rank->hosts)
      {
        ranked.hosts.push_back({.device = candidate.host.device, .reason = Encoding::PlacementReason::HostingOrder, .penalties = {}});
      }
      if (placementRulesAllOut)
      {
        ranked = {};
        for (const Encoding::PlacementCandidate& candidate : rank->hosts)
        {
          ranked.leftOut.push_back({.device = candidate.host.device, .constraints = {Encoding::PlacementConstraint::Hardware}});
        }
      }
      answer.outcome = placementRulesAllOut ? PCode::Outcome::Rejected : PCode::Outcome::Done;
      answer.detail = placementRulesAllOut ? static_cast<std::uint32_t>(Encoding::ServiceDetail::NoMachineFits) : 0;
      answer.results = std::move(ranked);
    }
    return Encoding::WriteRuntimeToPlacementAnswer(answer).value_or(std::vector<std::uint8_t>{});
  }
  case RuntimeServiceCore::Neighbor::Screen:
    return std::nullopt; // nobody sits here
  case RuntimeServiceCore::Neighbor::Launcher:
    if (const auto call = Encoding::ReadLauncherCall(_record))
    {
      return ServeLauncher(*call);
    }
    return std::vector<std::uint8_t>{};
  case RuntimeServiceCore::Neighbor::Instance:
    break;
  }
  return std::nullopt;
}

std::vector<std::uint8_t> World::ServeLauncher(const Encoding::LauncherCall& _call) noexcept
{
  Encoding::LauncherAnswer answer = Encoding::LauncherAnswer::Done;
  if (const auto* launch = std::get_if<Encoding::LaunchInstance>(&_call))
  {
    answer = instances.insert(launch->instance).second ? Encoding::LauncherAnswer::Done : Encoding::LauncherAnswer::NumberInUse;
  }
  else if (const auto* end = std::get_if<Encoding::EndInstance>(&_call))
  {
    answer = instances.erase(end->instance) == 1 ? Encoding::LauncherAnswer::Done : Encoding::LauncherAnswer::NoSuchInstance;
  }
  return Encoding::WriteLauncherAnswer(answer).value_or(std::vector<std::uint8_t>{});
}

namespace
{

/// The second by which an intent has ended: its end rounded up, as the store takes it.
[[nodiscard]] std::uint64_t EndSecondsOf(std::uint64_t _endsAtNanoseconds) noexcept
{
  constexpr std::uint64_t SECOND = 1'000'000'000;
  return _endsAtNanoseconds / SECOND + (_endsAtNanoseconds % SECOND == 0 ? 0 : 1);
}

} // namespace

std::vector<std::uint8_t> World::ServeStore(const Encoding::RuntimeToStore& _request) noexcept
{
  using Answer = Encoding::RuntimeToStoreAnswer;
  Answer answer = Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::NotHere);
  const auto done = [&answer](auto _results)
  { answer = Answer{.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(_results)}; };
  if (const auto* read = std::get_if<Encoding::ReadObject>(&_request))
  {
    if (const auto found = objects.find(read->object); found != objects.end())
    {
      done(Encoding::ObjectRead{
        .creation = found->second.creation, .heads = found->second.heads, .changeCount = found->second.versions.size()});
    }
  }
  else if (const auto* changes = std::get_if<Encoding::ReadChanges>(&_request))
  {
    if (const auto found = objects.find(changes->object); found != objects.end())
    {
      Encoding::ChangesRead result;
      // Two at a time, so that a reader has to come back.
      for (std::size_t index = changes->start; index < found->second.versions.size() && result.versions.size() < 2; ++index)
      {
        result.versions.push_back(found->second.versions[index]);
      }
      result.isLast = changes->start + result.versions.size() >= found->second.versions.size();
      done(std::move(result));
    }
  }
  else if (const auto* item = std::get_if<Encoding::ReadItem>(&_request))
  {
    if (givenUpChunks.contains(item->name) && item->kind == Encoding::StoredItemKind::Chunk)
    {
      answer = Refused<Answer>(PCode::Outcome::NotAvailableOffline, Encoding::ServiceDetail::NotKept);
    }
    else if (const auto found = chunks.find(item->name); found != chunks.end() && item->kind == Encoding::StoredItemKind::Chunk)
    {
      ++reads[item->name];
      droppedChunks.erase(item->name);
      done(Encoding::ItemRead{.bytes = found->second});
    }
  }
  else if (const auto* keep = std::get_if<Encoding::KeepChunk>(&_request))
  {
    const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Chunk, keep->chunk);
    chunks[name] = keep->chunk;
    droppedChunks.erase(name);
    done(Encoding::ChunkKept{.name = name});
  }
  else if (const auto* commit = std::get_if<Encoding::CommitKeptValues>(&_request))
  {
    for (const Encoding::KeptValue& value : commit->set)
    {
      kept[value.name] = value.bytes;
    }
    for (const Crypto::Hash256& name : commit->forget)
    {
      kept.erase(name);
    }
    done(Encoding::KeptValuesCommitted{});
  }
  else if (const auto* intent = std::get_if<Encoding::ReadServedIntent>(&_request))
  {
    const auto found = served.find(intent->intent);
    done(Encoding::ServedIntentRead{.served = found == served.end() ? std::nullopt : std::optional(found->second)});
  }
  else if (const auto* ended = std::get_if<Encoding::ListServedIntents>(&_request))
  {
    Encoding::ServedIntentsListed listed{.forgottenThroughSeconds = forgottenThroughSeconds, .intents = {}, .isLast = false};
    // Two at a time, as the kept values are listed, so that every pass over them is made in pages.
    auto next = ended->after ? served.upper_bound(*ended->after) : served.begin();
    for (; next != served.end() && listed.intents.size() < 2; ++next)
    {
      if (EndSecondsOf(next->second.endsAtNanoseconds) <= ended->endedBySeconds)
      {
        listed.intents.push_back({.intent = next->first, .endsAtNanoseconds = next->second.endsAtNanoseconds});
      }
    }
    listed.isLast = next == served.end();
    done(std::move(listed));
  }
  else if (const auto* forget = std::get_if<Encoding::ForgetIntents>(&_request))
  {
    // As the store judges it (ADR-115): every intent named has ended by the mark, or nothing goes.
    ++forgetCount;
    const bool isCovered = std::ranges::all_of(forget->intents,
                                               [this, forget](const Crypto::Hash256& _intent)
                                               {
                                                 const auto found = served.find(_intent);
                                                 return found == served.end() ||
                                                        EndSecondsOf(found->second.endsAtNanoseconds) <= forget->forgottenThroughSeconds;
                                               });
    if (isCovered)
    {
      std::ranges::for_each(forget->intents, [this](const Crypto::Hash256& _intent) { served.erase(_intent); });
      std::ranges::for_each(forget->values, [this](const Crypto::Hash256& _name) { kept.erase(_name); });
      forgottenThroughSeconds = std::max(forgottenThroughSeconds, forget->forgottenThroughSeconds);
      done(Encoding::IntentsForgotten{.forgottenThroughSeconds = forgottenThroughSeconds});
    }
    else
    {
      answer = Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::IntentNotEnded);
    }
  }
  else if (const auto* value = std::get_if<Encoding::ReadKeptValue>(&_request))
  {
    const auto found = kept.find(value->name);
    done(Encoding::KeptValueRead{.bytes = found == kept.end() ? std::nullopt : std::optional(found->second)});
  }
  else if (const auto* list = std::get_if<Encoding::ListKeptValues>(&_request))
  {
    Encoding::KeptValuesListed listed;
    // Two at a time here as well.
    auto next = kept.upper_bound(list->after);
    for (; next != kept.end() && listed.names.size() < 2; ++next)
    {
      listed.names.push_back(next->first);
    }
    listed.isLast = next == kept.end();
    done(std::move(listed));
  }
  else if (const auto* objectList = std::get_if<Encoding::ListObjects>(&_request))
  {
    Encoding::ObjectsListed listed{.objects = {}, .isLast = true};
    for (const auto& [name, object] : objects)
    {
      if (object.created.objectType == objectList->objectType && (!objectList->after || *objectList->after < name))
      {
        listed.objects.push_back(name);
      }
    }
    done(std::move(listed));
  }
  else if (const auto* sync = std::get_if<Encoding::ReadSyncState>(&_request))
  {
    if (const auto found = objects.find(sync->object); found != objects.end())
    {
      // The other machine lacks what was written here while there was no way to it.
      // And this device counts as lacking everything, as the real store has it: it never tells itself what it holds.
      const std::uint64_t held = found->second.versions.size() + 1;
      Encoding::SyncStateRead state{.heldCount = held, .missingCounts = {}};
      for (const Crypto::Hash256& device : sync->devices)
      {
        state.missingCounts.push_back(device == EDGE ? held : (isLinkUp ? 0 : held - 1));
      }
      done(std::move(state));
    }
  }
  return Encoding::WriteRuntimeToStoreAnswer(answer).value_or(std::vector<std::uint8_t>{});
}

std::optional<std::vector<std::uint8_t>> World::ServeBroker(const Encoding::RuntimeToBroker& _request) noexcept
{
  using Answer = Encoding::RuntimeToBrokerAnswer;
  Answer answer = Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::NotHere);
  const auto done = [&answer](auto _results)
  { answer = Answer{.outcome = PCode::Outcome::Done, .detail = 0, .results = std::move(_results)}; };
  if (const auto* hosts = std::get_if<Encoding::FindHosts>(&_request))
  {
    const bool isLedger = hosts->object == LEDGER;
    Encoding::HostsFound found{.hosts = {{.device = isLedger ? CENTRAL : EDGE,
                                          .role = Encoding::DeviceRole::Home,
                                          .nodePlace = std::nullopt,
                                          .isThisDevice = !isLedger,
                                          .isReachable = !isLedger || isLinkUp}},
                               .limit = {}};
    found.sensitivity = sensitivity;
    if (hosts->object == TALLY)
    {
      // The merge object is hosted on both machines (Design/ActiveObjects.md, "The demonstrator").
      found.hosts.push_back(
        {.device = CENTRAL, .role = Encoding::DeviceRole::Home, .nodePlace = std::nullopt, .isThisDevice = false, .isReachable = isLinkUp});
    }
    done(std::move(found));
  }
  else if (const auto* capabilities = std::get_if<Encoding::FindCapabilities>(&_request))
  {
    Encoding::CapabilitiesFound found{.view = 1, .capabilities = grantedFirst};
    if (capabilities->holder.name == TALLY || capabilities->holder.name == FRONT)
    {
      // Its own object first, which no import of its component is to be handed.
      found.capabilities.push_back({.capability = {.object = TALLY, .delegation = std::nullopt},
                                    .rights = Encoding::RIGHTS_ALL,
                                    .expiresAtNanoseconds = std::nullopt});
      found.capabilities.push_back(
        {.capability = {.object = LEDGER, .delegation = Encoding::Delegation{.token = NameOf(9, 1), .hostingDecision = std::nullopt}},
         .rights = Encoding::RIGHT_INVOKE,
         .expiresAtNanoseconds = std::nullopt});
    }
    done(std::move(found));
  }
  else if (const auto* check = std::get_if<Encoding::CheckCapability>(&_request))
  {
    done(Encoding::CapabilityChecked{
      .view = 1, .granted = {.capability = check->capability, .rights = Encoding::RIGHT_INVOKE, .expiresAtNanoseconds = std::nullopt}});
  }
  else if (const auto* send = std::get_if<Encoding::SendCall>(&_request))
  {
    auto sent = Send(*send);
    if (!sent)
    {
      return std::nullopt;
    }
    answer = std::move(*sent);
  }
  else if (const auto* commit = std::get_if<Encoding::CommitVersion>(&_request))
  {
    answer = Commit(*commit);
  }
  else if (const auto* create = std::get_if<Encoding::CommitCreation>(&_request))
  {
    // Told apart by their number alone, which none of the tests' own creations has.
    const Creation creation = CreationOf(static_cast<std::uint8_t>(++createdCount + 200), create->creation);
    AddObject(creation);
    done(Encoding::ObjectCreated{.change = Encoding::ItemLink{.number = createdCount, .hash = creation.name}, .refusal = {}});
  }
  else if (const auto* judge = std::get_if<Encoding::JudgeChanges>(&_request))
  {
    Encoding::ChangesJudged judged{.view = 1, .verdicts = {}};
    for (const std::vector<std::uint8_t>& change : judge->changes)
    {
      const auto found = verdicts.find(Crypto::HashOf(Crypto::HashKind::Change, change));
      judged.verdicts.push_back(found == verdicts.end() ? Encoding::ChangeVerdict::Admitted : found->second);
    }
    done(std::move(judged));
  }
  else if (std::holds_alternative<Encoding::AwaitDevice>(_request))
  {
    if (!isLinkUp)
    {
      return std::nullopt;
    }
    done(Encoding::DeviceReached{});
  }
  else if (const auto* find = std::get_if<Encoding::FindEpoch>(&_request))
  {
    readKeyAskCount += find->epoch ? 1 : 0;
    const bool isLater = find->epoch ? *find->epoch == LATER_EPOCH : hasLaterEpoch;
    if (find->epoch && (isReadKeyRefused || (!isLater && *find->epoch != EPOCH)))
    {
      answer = Refused<Encoding::RuntimeToBrokerAnswer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::NoWrap);
    }
    else
    {
      done(Encoding::EpochFound{.epoch = isLater ? LATER_EPOCH : EPOCH, .writer = EDGE, .key = isLater ? LATER_EPOCH_KEY : EPOCH_KEY});
    }
  }
  else if (const auto* read = std::get_if<Encoding::ReadAsAgent>(&_request))
  {
    agentReads.push_back(*read);
    if (agentReads.size() <= agentReadsMax && (!agentMayRead || *agentMayRead == read->object))
    {
      done(Encoding::ReadAllowed{});
    }
    else
    {
      answer =
        Answer{.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(PCode::Detail::CapabilityRevoked), .results = {}};
    }
  }
  else if (const auto* owner = std::get_if<Encoding::OwnerAsks>(&_request))
  {
    const auto asked = Encoding::ReadOwnerRequest(owner->request);
    const auto wish = asked && asked->desk == Encoding::OwnerDesk::Identity ? Encoding::ReadIdentityRequest(asked->body)
                                                                            : std::unexpected(Encoding::EncodingFault::Truncated);
    if (const auto rootKeys = asked && asked->desk == Encoding::OwnerDesk::RootKeys ? Encoding::ReadRootKeyRequest(asked->body)
                                                                                    : std::unexpected(Encoding::EncodingFault::Truncated))
    {
      rootKeyAsks.push_back(*rootKeys);
    }
    if (devices && wish && std::holds_alternative<Encoding::AskDevices>(*wish))
    {
      const Encoding::OwnerAnswer known{.outcome = PCode::Outcome::Done,
                                        .detail = 0,
                                        .body = Encoding::WriteIdentityResult(*devices).value_or(std::vector<std::uint8_t>{})};
      done(Encoding::OwnerAnswered{.answer = Encoding::WriteOwnerAnswer(known).value_or(std::vector<std::uint8_t>{})});
    }
  }
  else if (std::holds_alternative<Encoding::FindKeepingKey>(_request))
  {
    done(Encoding::KeepingKeyFound{.key = KEEPING_KEY, .timeNanoseconds = brokerNanoseconds});
  }
  return Encoding::WriteRuntimeToBrokerAnswer(answer).value_or(std::vector<std::uint8_t>{});
}

Encoding::RuntimeToBrokerAnswer World::Commit(const Encoding::CommitVersion& _commit) noexcept
{
  using Answer = Encoding::RuntimeToBrokerAnswer;
  ++commitCount;
  hasLaterEpoch = hasLaterEpoch || commitCount == commitsBeforeLaterEpoch;
  // Of the two epochs it hands out only one can be written in. Any other one is of a device that this one doesn't read.
  const Crypto::Hash256& closed = hasLaterEpoch ? EPOCH : LATER_EPOCH;
  const bool isWritable = std::ranges::all_of(_commit.chunks, [&closed](const Encoding::ManifestChunk& _chunk)
                                              { return _chunk.epoch != closed && _chunk.writer == EDGE; });
  if (epochEndedCount != 0 || !isWritable)
  {
    epochEndedCount -= epochEndedCount != 0 ? 1 : 0;
    return Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::EpochEnded);
  }
  const auto found = objects.find(_commit.object);
  const bool isHere = std::ranges::all_of(_commit.chunks, [this](const Encoding::ManifestChunk& _chunk)
                                          { return chunks.contains(_chunk.address) && !droppedChunks.contains(_chunk.address); });
  if (found == objects.end() || _commit.chunks.empty() || !isHere)
  {
    return Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::ChunkMissing);
  }
  StoredObject& object = found->second;
  if (_commit.served)
  {
    if (const auto known = served.find(_commit.served->intent); known != served.end())
    {
      return Answer{.outcome = PCode::Outcome::Rejected,
                    .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::IntentKnown),
                    .results = Encoding::VersionCommitted{
                      .change = std::nullopt, .refusal = {.heads = {}, .knownIntent = known->second, .chainEnd = std::nullopt}}};
    }
  }
  const bool isDecided = std::holds_alternative<Encoding::DecidedByOneDevice>(object.created.mode);
  if (conflicts.contains(commitCount) || (isDecided && _commit.follows != object.heads))
  {
    return Answer{.outcome = PCode::Outcome::Conflict,
                  .detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::HeadsMoved),
                  .results = Encoding::VersionCommitted{
                    .change = std::nullopt, .refusal = {.heads = object.heads, .knownIntent = std::nullopt, .chainEnd = std::nullopt}}};
  }
  const Encoding::ChainPlace place{.number = ++chainNumber, .previous = chainEnd};
  const Encoding::Manifest manifest{.object = _commit.object,
                                    .device = EDGE,
                                    .number = place.number,
                                    .objectType = _commit.objectType,
                                    .contentVersion = _commit.contentVersion,
                                    .chunks = _commit.chunks};
  Encoding::StoredVersion version;
  version.manifest = Encoding::WriteManifest(manifest).value_or(std::vector<std::uint8_t>{});
  const Encoding::Change change{.signer = {.device = EDGE, .certificate = NameOf(7, 1)},
                                .place = place,
                                .position = {NameOf(8, 1)},
                                .delegation = _commit.delegation,
                                .intent = _commit.intent,
                                .body = Encoding::WriteObject{.object = _commit.object,
                                                              .follows = _commit.follows,
                                                              .manifest = Crypto::HashOf(Crypto::HashKind::Manifest, version.manifest)}};
  version.change = Encoding::WriteChange(change).value_or(std::vector<std::uint8_t>{});
  const Crypto::Hash256 name = Crypto::HashOf(Crypto::HashKind::Change, version.change);
  chainEnd = Encoding::LinkOf(EDGE, place, Encoding::LinkKind::Change, name);
  // One durable step: the version, the intent's record and what the runtime keeps with it.
  object.versions.push_back(std::move(version));
  object.versionIntents.push_back(_commit.intent);
  std::erase_if(object.heads,
                [&_commit](const Crypto::Hash256& _head) { return std::ranges::find(_commit.follows, _head) != _commit.follows.end(); });
  object.heads.push_back(name);
  std::ranges::sort(object.heads);
  if (_commit.served)
  {
    served[_commit.served->intent] = *_commit.served;
  }
  for (const Encoding::KeptValue& value : _commit.kept)
  {
    kept[value.name] = value.bytes;
  }
  return Answer{.outcome = PCode::Outcome::Done,
                .detail = 0,
                .results = Encoding::VersionCommitted{.change = Encoding::ItemLink{.number = place.number, .hash = name}, .refusal = {}}};
}

std::optional<Encoding::RuntimeToBrokerAnswer> World::Send(const Encoding::SendCall& _send) noexcept
{
  using Answer = Encoding::RuntimeToBrokerAnswer;
  ++sendCount;
  // What goes with a first send is durable before anything leaves, and stays so when nothing does.
  for (const Encoding::KeptValue& value : _send.kept)
  {
    kept[value.name] = value.bytes;
  }
  if (!isLinkUp || downSends.contains(sendCount))
  {
    return Refused<Answer>(PCode::Outcome::Unreachable, Encoding::ServiceDetail::None);
  }
  if (_send.receiver != CENTRAL || _send.capability.object != LEDGER || _send.interfaceHash != LEDGER_INTERFACE)
  {
    ledger.sawWrongReceiver = true;
    return Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::NotAHost);
  }
  if (const auto said = sendAnswers.find(sendCount); said != sendAnswers.end())
  {
    return Answer{.outcome = said->second.outcome, .detail = said->second.detail, .results = std::nullopt};
  }
  std::int64_t total = ledger.total;
  if (_send.operation == LEDGER_POST)
  {
    const auto* first = std::get_if<Encoding::FirstSend>(&_send.purpose);
    const auto* retry = std::get_if<Encoding::Retry>(&_send.purpose);
    if ((first == nullptr && retry == nullptr) || _send.values.size() != 8)
    {
      return Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::None);
    }
    const Crypto::Hash256 intent = first != nullptr ? first->intent : retry->intent;
    const auto amount = static_cast<std::int64_t>(Number64(_send.values));
    if (const auto known = ledger.posts.find(intent); known != ledger.posts.end())
    {
      if (known->second != amount)
      {
        ledger.sawOtherContents = true;
        return Refused<Answer>(PCode::Outcome::Rejected, Encoding::ServiceDetail::None);
      }
      total = ledger.answers[intent];
    }
    else
    {
      // A marked retry of an intent that never arrived is carried out: its end has not passed.
      ledger.sawRetryOfUnknown = ledger.sawRetryOfUnknown || retry != nullptr;
      if (first != nullptr)
      {
        ledger.firstSends.insert(intent);
      }
      ledger.total += amount;
      ledger.posts[intent] = amount;
      ledger.answers[intent] = ledger.total;
      total = ledger.total;
    }
  }
  if (lostReplies.contains(sendCount))
  {
    return std::nullopt;
  }
  return Answer{.outcome = PCode::Outcome::Done,
                .detail = 0,
                .results =
                  Encoding::CallAnswered{.isWorkOwed = false, .handles = {}, .values = Bytes64(static_cast<std::uint64_t>(total))}};
}

} // namespace Neuron::RuntimeServiceCoreTests
