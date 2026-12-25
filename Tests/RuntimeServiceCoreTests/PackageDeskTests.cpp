// Tests/RuntimeServiceCoreTests/PackageDeskTests.cpp: a package on its way from the door to a published version
// (ADR-142). What `Intake`, the launcher and an instance say is the test's to choose, so each of them lies here in the
// ways it can. The packages are real ones, and their components are bytes that nothing takes apart.
#include "pch.h"
#include "CppUnitTest.h"

#include "AppPackage/IntakeReport.h"
#include "AppPackage/PackageFile.h"
#include "AppPackage/PackageTransfer.h"
#include "RuntimeServiceCore/AppShelf.h"
#include "RuntimeServiceCore/AppLinks.h"
#include "RuntimeServiceCore/PackageDesk.h"
#include "RuntimeServiceCore/PackageFacts.h"
#include "Views/SigningText.h"
#include "Tests/AppPackageTests/Publisher.h"
#include "Tests/RuntimeServiceCoreTests/World.h"

#include <algorithm>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

namespace Neuron::RuntimeServiceCoreTests
{
namespace
{

using AppPackage::DoorOutcome;
using AppPackage::DoorWord;
using AppPackageTests::Publisher;
using Crypto::Hash256;
using Encoding::LauncherAnswer;
using RuntimeServiceCore::Neighbor;
using RuntimeServiceCore::PackageDesk;
using RuntimeServiceCore::ProcessKind;
using Views::PackageEnd;
using Views::PackageStep;

constexpr std::uint64_t SECOND = 1'000'000'000;
const Hash256 DESK_TASK = NameOf(60, 1);
const Hash256 OTHER_TASK = NameOf(60, 2);
const Hash256 MARK = NameOf(61, 1);
const Hash256 LEDGER_ASKED = NameOf(62, 1); // an interface of somebody else's

/// Two that sign apps.
[[nodiscard]] const Publisher& Maker()
{
  static const Publisher MAKER{3};
  return MAKER;
}
[[nodiscard]] const Publisher& Stranger()
{
  static const Publisher STRANGER{4};
  return STRANGER;
}

template <class Value> [[nodiscard]] Value Held(std::optional<Value> _value)
{
  if (!_value)
  {
    Assert::Fail(L"there is nothing here");
  }
  return *std::move(_value);
}

template <class Value, class Fault> [[nodiscard]] Value Held(std::expected<Value, Fault> _value)
{
  return Held(_value ? std::optional<Value>(*std::move(_value)) : std::nullopt);
}

struct Wanted
{
  std::uint64_t version = 1;
  Hash256 mark = MARK;
  const Publisher* publisher = &Maker();
  std::vector<Hash256> asks{};  // interfaces that lead out of the app
  std::size_t foreignCount = 0; // and so many more, each another one
  bool isForLaterPCode = false;
};

/// An app of two components, whose bytes hold the version so that each version's are its own.
[[nodiscard]] std::vector<std::uint8_t> MakePackage(const Wanted& _wanted)
{
  using PCode::InterfaceShape;
  const auto known = RuntimeServiceCore::KnownInterfaces(RuntimeServiceCore::StandardInterfaces());
  const std::vector<std::vector<std::uint8_t>> files{{'A', static_cast<std::uint8_t>(_wanted.version)},
                                                     {'B', static_cast<std::uint8_t>(_wanted.version)}};
  std::vector<RuntimeServiceCore::ComponentToPublish> components;
  for (std::size_t index = 0; index < files.size(); ++index)
  {
    PCode::ComponentShape shape{.interfaces = {}, .memoryBytes = 65536, .frameSlotCount = 64};
    if (index == 0)
    {
      shape.interfaces.push_back(known.front());
      shape.interfaces.back().role = PCode::InterfaceRole::Imported;
      const auto ask = [&shape](const Hash256& _interface)
      {
        shape.interfaces.push_back(
          InterfaceShape{PCode::InterfaceRole::Imported, _interface, PCode::LinkKind::Splittable, {PCode::OperationKind::Write}});
      };
      std::ranges::for_each(_wanted.asks, ask);
      for (std::size_t foreign = 0; foreign < _wanted.foreignCount; ++foreign)
      {
        ask(NameOf(63, static_cast<std::uint8_t>(foreign)));
      }
    }
    shape.interfaces.push_back(InterfaceShape{PCode::InterfaceRole::Exported,
                                              NameOf(64, static_cast<std::uint8_t>(index)),
                                              PCode::LinkKind::Splittable,
                                              {PCode::OperationKind::Write}});
    components.push_back({.file = files[index], .shape = std::move(shape)});
  }
  std::vector<std::size_t> order;
  Encoding::AppManifest manifest =
    RuntimeServiceCore::DescribeApp({.name = "Board", .mark = _wanted.mark, .version = _wanted.version}, components, known, order);
  if (_wanted.isForLaterPCode)
  {
    for (Encoding::AppComponent& component : manifest.components)
    {
      component.builds.front().pcodeVersion += 1;
    }
  }
  std::optional<Encoding::PublisherSignature> signature;
  if (_wanted.publisher != nullptr)
  {
    manifest.publisher =
      Encoding::AppPublisher{.keys = _wanted.publisher->Name(), .name = _wanted.publisher == &Maker() ? "Maker" : "Stranger"};
    signature = _wanted.publisher->Sign(manifest);
  }
  std::vector<std::span<const std::uint8_t>> builds;
  builds.reserve(order.size());
  for (const std::size_t place : order)
  {
    builds.emplace_back(files[place]);
  }
  auto package = AppPackage::WritePackage(manifest, signature, builds);
  if (!package)
  {
    Assert::Fail(L"the package can be written");
  }
  return *std::move(package);
}

/// The desk, and all that is around it.
struct Bench
{
  World world;
  RuntimeServiceCore::CallBook calls;
  std::vector<Views::PackageObject> objects; // made for any app
  std::vector<std::pair<Hash256, bool>> published;
  bool mayPublish = true;
  PackageDesk desk{
    calls,
    {.mayPublish = [this] { return mayPublish; },
     .objectsOf = [this](const Hash256& /*app*/) { return objects; },
     .onChanged = [] {},
     .onPublished = [this](const Hash256& _app, const Hash256& /*task*/, bool _isNew) { published.emplace_back(_app, _isNew); }}};
  std::uint64_t now = SECOND;

  // What the test turns.
  LauncherAnswer toIntake = LauncherAnswer::Done;
  LauncherAnswer toInstance = LauncherAnswer::Done;
  std::optional<PCode::Outcome> toStart = PCode::Outcome::Done; // none: the instance never answers
  std::function<void()> beforeStart;                            // when an instance is started, which is after the yes
  std::function<void()> beforeCommit;
  bool isCommitAnswerLost = false;
  bool isCommitLost = false;

  // What was seen.
  std::uint64_t intake = 0; // the last that was launched
  std::vector<std::uint64_t> instances;
  std::vector<Encoding::StartInstance> started;
  std::set<std::uint64_t> running;

  Bench()
  {
    calls.SetNow({.monotonicNanoseconds = now, .wallNanoseconds = 0});
  }

  void Run()
  {
    for (auto outputs = calls.TakeOutputs(); !outputs.empty(); outputs = calls.TakeOutputs())
    {
      for (const RuntimeServiceCore::Output& output : outputs)
      {
        if (const auto* call = std::get_if<RuntimeServiceCore::OutgoingCall>(&output))
        {
          Take(*call);
        }
        else if (const auto* dropped = std::get_if<RuntimeServiceCore::InstanceDropped>(&output);
                 dropped != nullptr && dropped->instance == intake)
        {
          running.erase(intake); // Intake ends by itself once the runtime is gone
        }
      }
    }
  }

  void Pass(std::uint64_t _nanoseconds)
  {
    now += _nanoseconds;
    calls.SetNow({.monotonicNanoseconds = now, .wallNanoseconds = 0});
    desk.OnTime();
    Run();
  }

  // ── What the person does ──

  void Open(const Hash256& _task = DESK_TASK)
  {
    desk.Open(_task);
    Run();
  }
  /// As from Intake, which found nothing wrong.
  void HandIn(const std::vector<std::uint8_t>& _package)
  {
    Say({.outcome = DoorOutcome::Handed, .word = DoorWord::Whole});
    Send(_package);
  }
  void Bring(const Wanted& _wanted)
  {
    Open();
    HandIn(MakePackage(_wanted));
  }
  void Approve()
  {
    desk.Approve(Held(desk.Shown().facts));
    Run();
  }
  void Publish(const Wanted& _wanted)
  {
    Bring(_wanted);
    Approve();
    Assert::IsTrue(desk.Shown().step == PackageStep::Published);
  }

  // ── What Intake does ──

  void Say(const AppPackage::IntakeReport& _report)
  {
    desk.OnIntakeMessage(intake, AppPackage::WriteIntakeReport(_report));
    Run();
  }
  void Send(std::span<const std::uint8_t> _package)
  {
    desk.OnIntakeMessage(intake, Bytes64(_package.size()));
    desk.OnIntakeMessage(intake, _package);
    Run();
  }

  // ── What there is ──

  void RequireEnd(PackageEnd _end) const
  {
    Assert::AreEqual(static_cast<int>(_end), static_cast<int>(desk.Shown().end));
    Assert::IsTrue(desk.Shown().step == PackageStep::Shut && !desk.Shown().facts);
  }
  /// The question stands, and says this.
  [[nodiscard]] Views::PackageFacts Asked() const
  {
    Assert::AreEqual(static_cast<int>(PackageEnd::None), static_cast<int>(desk.Shown().end));
    Assert::IsTrue(desk.Shown().step == PackageStep::Arrived);
    return Held(desk.Shown().facts);
  }
  /// Everything that lasts.
  [[nodiscard]] auto Lasting() const
  {
    std::vector<std::pair<Hash256, std::vector<Hash256>>> heads;
    heads.reserve(world.objects.size());
    for (const auto& [name, object] : world.objects)
    {
      heads.emplace_back(name, object.heads);
    }
    return std::tuple(world.kept, world.chunks, std::move(heads), world.commitCount);
  }
  [[nodiscard]] std::size_t VersionCount(const Hash256& _app) const
  {
    return world.objects.at(_app).versions.size();
  }

private:
  void Take(const RuntimeServiceCore::OutgoingCall& _call)
  {
    if (_call.to == Neighbor::Launcher)
    {
      const auto asked = Encoding::ReadLauncherCall(_call.record);
      Assert::IsTrue(asked.has_value());
      OnLauncherCall(_call.tag, *asked);
    }
    else if (_call.to == Neighbor::Instance)
    {
      const auto asked = Encoding::ReadRuntimeToInstance(_call.record);
      const auto* const start = asked ? std::get_if<Encoding::StartInstance>(&*asked) : nullptr;
      if (start == nullptr)
      {
        Assert::Fail(L"no instance is asked anything but to start");
      }
      started.push_back(*start);
      if (const auto before = std::exchange(beforeStart, {}))
      {
        before();
      }
      if (toStart)
      {
        Encoding::RuntimeToInstanceAnswer answer{.outcome = *toStart, .detail = 0, .results = std::nullopt};
        if (*toStart == PCode::Outcome::Done)
        {
          answer.results = Encoding::InstanceStarted{};
        }
        calls.OnAnswer(_call.tag, Encoding::WriteRuntimeToInstanceAnswer(answer).value_or(std::vector<std::uint8_t>{}));
      }
      else
      {
        calls.OnCallEnded(_call.tag);
      }
    }
    else
    {
      const auto asked =
        _call.to == Neighbor::Broker ? Encoding::ReadRuntimeToBroker(_call.record) : std::unexpected(Encoding::EncodingFault::Truncated);
      const bool isCommit = asked && std::holds_alternative<Encoding::CommitVersion>(*asked);
      if (const auto before = isCommit ? std::exchange(beforeCommit, {}) : std::function<void()>{})
      {
        before();
      }
      const bool isLost = isCommit && std::exchange(isCommitLost, false);
      const auto answer = isLost ? std::nullopt : world.Serve(_call.to, _call.record);
      const bool isAnswerLost = isCommit && std::exchange(isCommitAnswerLost, false);
      if (answer && !isAnswerLost)
      {
        calls.OnAnswer(_call.tag, *answer);
      }
      else
      {
        calls.OnCallEnded(_call.tag);
      }
    }
  }

  void OnLauncherCall(std::uint64_t _tag, const Encoding::LauncherCall& _asked)
  {
    LauncherAnswer answer = LauncherAnswer::Done;
    std::uint64_t launched = 0;
    if (const auto* const forIntake = std::get_if<Encoding::LaunchIntake>(&_asked))
    {
      intake = forIntake->instance;
      answer = toIntake;
      launched = intake;
    }
    else if (const auto* const forInstance = std::get_if<Encoding::LaunchInstance>(&_asked))
    {
      instances.push_back(forInstance->instance);
      answer = toInstance;
      launched = forInstance->instance;
    }
    else if (const auto* const end = std::get_if<Encoding::EndInstance>(&_asked))
    {
      answer = running.erase(end->instance) == 1 ? LauncherAnswer::Done : LauncherAnswer::NoSuchInstance;
    }
    if (launched != 0 && answer == LauncherAnswer::Done)
    {
      running.insert(launched);
      desk.OnChannel(launched);
    }
    calls.OnAnswer(_tag, Encoding::WriteLauncherAnswer(answer).value_or(std::vector<std::uint8_t>{}));
  }
};

} // namespace

TEST_CLASS(PackageDeskTests)
{
public:
  /// An app that is there, whose only version is this package.
  static RuntimeServiceCore::SurveyedApp Surveyed(const Hash256& _app, const AppPackage::Package& _package)
  {
    RuntimeServiceCore::SurveyedApp app{.app = _app, .follows = {NameOf(71, 1)}, .versions = {}, .origin = {}};
    app.versions.push_back(
      {.change = NameOf(71, 1), .number = _package.number, .manifest = _package.checked.manifest, .chunks = {}, .isFollowed = true});
    app.origin = RuntimeServiceCore::OriginOf(_package.checked.manifest);
    return app;
  }

  TEST_METHOD(AnAppWithTheSameNameIsSaidWhateverThePageShows)
  {
    const auto mine = Held(AppPackage::ReadPackage(MakePackage({})));
    const auto theirs = Held(AppPackage::ReadPackage(MakePackage({.mark = NameOf(61, 2), .publisher = &Stranger()})));
    const auto known = RuntimeServiceCore::KnownInterfaces(RuntimeServiceCore::StandardInterfaces());
    const RuntimeServiceCore::SurveyedApps apps{.apps = {Surveyed(NameOf(70, 1), mine)}, .unreadCount = 0};
    const auto facts = Held(RuntimeServiceCore::FactsOf(theirs, {.task = DESK_TASK, .picked = {}, .storedIn = {}}, apps, known,
                                                        [](const Hash256&) { return std::vector<Views::PackageObject>{}; }));
    Views::ShownWorkspace workspace; // where nothing of the apps was read yet
    workspace.interfaces = {{.hash = known.front().hash, .use = Views::InterfaceUse::Console}};
    const Views::QuestionText text = Held(Views::TextOfPackage(facts, workspace));
    Assert::IsTrue(
      std::ranges::any_of(text.lines, [](const Views::QuestionLine& _line) { return _line.text.contains("calls itself the same"); }));
  }

  TEST_METHOD(APublisherIsNotKnownByAVersionThatIsNotByTheAppsMaker)
  {
    const auto mine = Held(AppPackage::ReadPackage(MakePackage({})));
    const auto forged = Held(AppPackage::ReadPackage(MakePackage({.version = 2, .publisher = &Stranger()})));
    const auto next = Held(AppPackage::ReadPackage(MakePackage({.mark = NameOf(61, 2), .publisher = &Stranger()})));
    const auto known = RuntimeServiceCore::KnownInterfaces(RuntimeServiceCore::StandardInterfaces());
    RuntimeServiceCore::SurveyedApp app = Surveyed(NameOf(70, 1), mine);
    app.versions.push_back({.change = NameOf(71, 2),
                            .number = forged.number,
                            .manifest = forged.checked.manifest,
                            .chunks = {},
                            .isFollowed = true}); // the page says of this one that its device may be in other hands
    const auto facts =
      Held(RuntimeServiceCore::FactsOf(next, {.task = DESK_TASK, .picked = {}, .storedIn = {}}, {.apps = {app}, .unreadCount = 0}, known,
                                       [](const Hash256&) { return std::vector<Views::PackageObject>{}; }));
    Assert::IsTrue(!facts.isPublisherKnown && facts.knownPublishers.size() == 1);

    // Nor by one of an app whose maker nobody can tell.
    app.origin.reset();
    const auto none =
      Held(RuntimeServiceCore::FactsOf(next, {.task = DESK_TASK, .picked = {}, .storedIn = {}}, {.apps = {app}, .unreadCount = 0}, known,
                                       [](const Hash256&) { return std::vector<Views::PackageObject>{}; }));
    Assert::IsTrue(!none.isPublisherKnown && none.knownPublishers.empty());
  }

  /// What the view of an app is opened from.
  TEST_METHOD(AVersionThatIsNotByTheAppsMakerIsNeverTheOneThatCounts)
  {
    const auto mine = Held(AppPackage::ReadPackage(MakePackage({})));
    RuntimeServiceCore::SurveyedApp app = Surveyed(NameOf(70, 1), mine);
    Assert::IsTrue(Held(RuntimeServiceCore::RunningVersionOf(app)).change == NameOf(71, 1));
    const auto add = [&app](std::uint8_t _number, const Publisher* _publisher)
    {
      const auto other = Held(AppPackage::ReadPackage(MakePackage({.version = _number, .publisher = _publisher})));
      app.versions.push_back(
        {.change = NameOf(71, _number), .number = other.number, .manifest = other.checked.manifest, .chunks = {}, .isFollowed = true});
    };
    // Published apart from the maker's own: the last that both follow counts.
    add(2, &Maker());
    add(3, &Stranger());
    app.versions.front().isFollowed = false;
    Assert::IsTrue(Held(RuntimeServiceCore::RunningVersionOf(app)).change == NameOf(71, 1));
    // The stranger's alone is the newest.
    app.versions[1].isFollowed = false;
    Assert::IsFalse(RuntimeServiceCore::RunningVersionOf(app).has_value());
    // The maker's own follows it.
    app.versions[2].isFollowed = false;
    add(4, &Maker());
    Assert::IsTrue(Held(RuntimeServiceCore::RunningVersionOf(app)).change == NameOf(71, 4));
    app.origin.reset(); // nobody can tell who made it
    Assert::IsFalse(RuntimeServiceCore::RunningVersionOf(app).has_value());
  }

  TEST_METHOD(ANewAppIsAskedAboutAndPublishedAfterTheYes)
  {
    Bench bench;
    const auto before = bench.Lasting();
    bench.Open();
    Assert::IsTrue(bench.desk.Shown().step == PackageStep::Open);
    bench.HandIn(MakePackage({.asks = {LEDGER_ASKED}}));

    const Views::PackageFacts asked = bench.Asked();
    Assert::IsTrue(!asked.app && asked.follows.empty() && asked.before.empty() && asked.task == DESK_TASK);
    Assert::IsTrue(asked.manifest.name == "Board" && !asked.isPublisherKnown && asked.bearsMarkOf.empty());
    Assert::AreEqual(std::size_t{2}, asked.imports.size());
    Assert::IsTrue(std::ranges::count(asked.imports, true, &Views::PackageImport::isNeuronCores) == 1,
                   L"the other one is the person's to give");
    Assert::IsTrue(std::ranges::none_of(asked.imports, &Views::PackageImport::isNew), L"a new app has nothing that was there before");
    Assert::IsTrue(bench.instances.empty() && bench.running.empty(), L"nothing of it was started");
    Assert::IsTrue(before == bench.Lasting(), L"and nothing was written");

    bench.Approve();
    Assert::IsTrue(bench.desk.Shown().step == PackageStep::Published);
    Assert::AreEqual(std::size_t{2}, bench.started.size(), L"one for each component");
    Assert::IsTrue(std::ranges::all_of(bench.started, [](const Encoding::StartInstance& _start) { return _start.members.size() == 1; }));
    Assert::AreEqual(std::size_t{1}, bench.published.size());
    Assert::IsTrue(bench.published.front().second && bench.VersionCount(bench.published.front().first) == 1);
  }

  TEST_METHOD(AVersionByTheSameMakerFollowsTheOneThatIsThere)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    bench.objects = {{.object = NameOf(65, 1), .task = DESK_TASK, .isTaskSensitive = false, .mayRunOnNode = false},
                     {.object = NameOf(65, 2), .task = OTHER_TASK, .isTaskSensitive = true, .mayRunOnNode = true}};

    bench.Bring({.version = 2, .asks = {LEDGER_ASKED}});
    const Views::PackageFacts asked = bench.Asked();
    Assert::IsTrue(asked.app == app && asked.isPublisherKnown && !asked.isLowerThanYours);
    Assert::IsTrue(asked.follows == bench.world.objects.at(app).heads);
    Assert::IsTrue(asked.before.size() == 1 && asked.before.front().version == 1);
    Assert::IsTrue(asked.imports.front().shape.hash == LEDGER_ASKED && asked.imports.front().isNew, L"what is new comes first");
    Assert::IsTrue(!asked.imports.back().isNew);
    Assert::IsTrue(asked.objects.size() == 2 && asked.objects.front().object == NameOf(65, 2), L"and so does the sensitive task");
    bench.Approve();
    Assert::IsTrue(bench.published.back() == std::pair(app, false));
    Assert::AreEqual(std::size_t{2}, bench.VersionCount(app));
  }

  TEST_METHOD(ACopiedMarkMakesItNoVersionOfTheApp)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    for (const Publisher* const other : {&Stranger(), static_cast<const Publisher*>(nullptr)})
    {
      bench.Bring({.version = 2, .publisher = other});
      const Views::PackageFacts asked = bench.Asked();
      Assert::IsTrue(!asked.app && asked.follows.empty() && asked.candidates.empty() && !asked.isPublisherKnown);
      Assert::IsTrue(asked.bearsMarkOf.size() == 1 && asked.bearsMarkOf.front().app == app, L"it is said whose mark it bears");
      bench.desk.Pick(app); // which is none of what is offered
      bench.Run();
      Assert::IsTrue(!bench.Asked().app, L"nor can the person make it one");
      bench.desk.Drop();
    }
    bench.Bring({.version = 2, .publisher = &Stranger()});
    bench.Approve();
    Assert::IsTrue(bench.published.back().second && bench.published.back().first != app);
    Assert::AreEqual(std::size_t{1}, bench.VersionCount(app));
  }

  TEST_METHOD(OfAnUnsignedAppThePersonSaysWhichItIs)
  {
    Bench bench;
    bench.Publish({.publisher = nullptr});
    const Hash256 app = bench.published.front().first;
    bench.Bring({.version = 2, .publisher = nullptr});
    Assert::IsTrue(!bench.Asked().app && bench.Asked().candidates.size() == 1, L"it is a new one until they say otherwise");
    bench.desk.Pick(app);
    bench.Run();
    Assert::IsTrue(bench.Asked().app == app);
    bench.Approve();
    Assert::IsTrue(bench.published.back() == std::pair(app, false));
  }

  TEST_METHOD(OfTwoThatAreTheSameAppThePersonMayPickTheOther)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 first = bench.published.front().first;
    // Brought in apart at another device, which did not know of the first one.
    const Creation twin = CreationOf(210, bench.world.objects.at(first).created);
    bench.world.AddObject(twin);
    bench.world.CopyVersion(first, twin.name);

    bench.Bring({.version = 2});
    const Hash256 byDefault = std::min(first, twin.name);
    const Hash256 other = std::max(first, twin.name);
    Assert::IsTrue(bench.Asked().candidates.size() == 2 && bench.Asked().app == byDefault);
    bench.desk.Pick(other);
    bench.Run();
    Assert::IsTrue(bench.Asked().app == other);
    bench.Approve();
    Assert::IsTrue(bench.published.back() == std::pair(other, false));
    Assert::AreEqual(std::size_t{1}, bench.VersionCount(byDefault));
  }

  TEST_METHOD(AnAppThatCannotBeReadIsCounted)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    const auto manifest = Encoding::ReadManifest(bench.world.objects.at(app).versions.back().manifest);
    Assert::IsTrue(manifest.has_value());
    bench.world.chunks.erase(manifest->chunks.front().address);
    bench.Bring({.version = 2});
    Assert::IsTrue(!bench.Asked().app && bench.Asked().unreadAppCount == 1, L"it may well be a version of that one");
  }

  TEST_METHOD(WhatIsTheNewestAlreadyAsksNothing)
  {
    Bench bench;
    bench.Publish({});
    bench.Bring({});
    bench.RequireEnd(PackageEnd::AlreadyNewest);
  }

  TEST_METHOD(TheVersionBeforeCanBePublishedOnceMore)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    const Hash256 first = bench.world.objects.at(app).heads.front();
    bench.Publish({.version = 2});
    bench.desk.OfferStored(app, first, DESK_TASK);
    bench.Run();
    const Views::PackageFacts asked = bench.Asked();
    Assert::IsTrue(asked.isFromStore && asked.app == app && asked.isLowerThanYours && asked.manifest.version == 1);
    bench.Approve();
    Assert::IsTrue(bench.published.back() == std::pair(app, false));
    Assert::AreEqual(std::size_t{3}, bench.VersionCount(app));

    bench.desk.OfferStored(app, NameOf(66, 1), DESK_TASK);
    bench.Run();
    bench.RequireEnd(PackageEnd::NotInStore);
  }

  // ── Those that lie ──

  TEST_METHOD(AnIntakeThatLiesGetsNothingToTheQuestion)
  {
    const std::vector<std::uint8_t> good = MakePackage({});
    const auto require = [](const std::function<void(Bench&)>& _lie)
    {
      Bench bench;
      const auto before = bench.Lasting();
      bench.Open();
      _lie(bench);
      bench.Run();
      bench.RequireEnd(PackageEnd::Broken);
      Assert::IsTrue(bench.running.empty(), L"it is ended");
      bench.HandIn(MakePackage({})); // what it says after that is nobody's
      bench.RequireEnd(PackageEnd::Broken);
      Assert::IsTrue(before == bench.Lasting() && bench.instances.empty());
    };
    // Every byte of the package that is another one: the manifest, the signature, the components.
    for (std::size_t index = 0; index < good.size(); index += 7)
    {
      auto changed = good;
      changed[index] ^= 0x10u;
      require([&changed](Bench& _bench) { _bench.HandIn(changed); });
    }
    for (std::size_t size = 1; size < good.size(); size += 97)
    {
      require([&](Bench& _bench) { _bench.HandIn({good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size)}); });
    }
    require([](Bench& _bench) { _bench.desk.OnIntakeMessage(_bench.intake, {}); });
    require([](Bench& _bench) { _bench.desk.OnIntakeMessage(_bench.intake, std::vector<std::uint8_t>(2, 0xFF)); });
    require([](Bench& _bench) { _bench.desk.OnIntakeMessage(_bench.intake, std::vector<std::uint8_t>(100'000, 1)); });
    require(
      [](Bench& _bench)
      {
        _bench.Say({.outcome = DoorOutcome::Handed, .word = DoorWord::Whole});
        _bench.Say({.outcome = DoorOutcome::Handed, .word = DoorWord::Whole});
      });
    require(
      [](Bench& _bench)
      {
        _bench.Say({.outcome = DoorOutcome::Handed, .word = DoorWord::Whole});
        _bench.desk.OnIntakeMessage(_bench.intake, Bytes64(std::uint64_t{AppPackage::PACKAGE_BYTES_MAX} + 1));
        _bench.Run();
      });
    require(
      [](Bench& _bench)
      {
        _bench.running.erase(_bench.intake);
        _bench.desk.OnGone(_bench.intake);
      });
  }

  TEST_METHOD(AnIntakeThatMakesLittleOfAPackageOnlyKeepsItOut)
  {
    Bench bench;
    bench.Open();
    bench.Say({.outcome = DoorOutcome::Refused, .word = DoorWord::WrongSignature});
    bench.RequireEnd(PackageEnd::WrongSignature);
    bench.Send(MakePackage({}));
    bench.RequireEnd(PackageEnd::WrongSignature);
    bench.Open();
    bench.Say({.outcome = DoorOutcome::NobodyCame, .word = DoorWord::Whole});
    bench.RequireEnd(PackageEnd::NobodyCame);
    bench.Open();
    bench.Say({.outcome = DoorOutcome::NothingWhole, .word = DoorWord::Whole});
    bench.RequireEnd(PackageEnd::NothingWhole);
  }

  TEST_METHOD(OnlyTheIntakeThatItWaitsForIsHeard)
  {
    Bench bench;
    bench.Open();
    const std::uint64_t first = bench.intake;
    bench.desk.Drop();
    bench.Run();
    Assert::IsTrue(bench.running.empty());
    bench.Open();
    const auto handed = AppPackage::WriteIntakeReport({.outcome = DoorOutcome::Handed, .word = DoorWord::Whole});
    bench.desk.OnIntakeMessage(first, handed);
    bench.desk.OnGone(first);
    Assert::IsTrue(bench.desk.Shown().step == PackageStep::Open);
    Assert::IsTrue(bench.desk.WaitsFor(first) == ProcessKind::None && bench.desk.WaitsFor(bench.intake) == ProcessKind::None,
                   L"nobody waits for a second channel of either");
  }

  TEST_METHOD(AnInstanceThatRefusesAComponentEndsItAndWritesNothing)
  {
    for (const std::optional<PCode::Outcome> said : {std::optional(PCode::Outcome::Rejected), std::optional<PCode::Outcome>()})
    {
      Bench bench;
      const auto before = bench.Lasting();
      bench.toStart = said;
      bench.Bring({});
      bench.Approve();
      bench.RequireEnd(PackageEnd::ComponentRefused);
      Assert::IsTrue(before == bench.Lasting() && bench.running.empty() && bench.started.size() == 1);
    }
  }

  TEST_METHOD(AnInstanceThatCannotBeHadLeavesTheQuestionStanding)
  {
    Bench bench;
    bench.toInstance = LauncherAnswer::NotStarted;
    bench.Bring({});
    bench.Approve();
    Assert::IsTrue(bench.Asked().manifest.name == "Board" && bench.desk.Shown().trouble.has_value());
    bench.toInstance = LauncherAnswer::Done;
    bench.Approve();
    Assert::IsTrue(bench.desk.Shown().step == PackageStep::Published);
  }

  // ── What the package asks ──

  TEST_METHOD(WhatNoYesCouldMakeRunIsNotAsked)
  {
    Bench bench;
    bench.Bring({.isForLaterPCode = true});
    bench.RequireEnd(PackageEnd::ForLaterVersion);
    bench.Bring({.foreignCount = RuntimeServiceCore::APP_IMPORTS_MAX});
    bench.RequireEnd(PackageEnd::AsksTooMuch);
    bench.Bring({.foreignCount = RuntimeServiceCore::APP_IMPORTS_MAX - 1});
    Assert::AreEqual(RuntimeServiceCore::APP_IMPORTS_MAX, bench.Asked().imports.size());
  }

  // ── The door ──

  TEST_METHOD(EachReasonForNoDoorIsSaid)
  {
    const std::map<LauncherAnswer, PackageEnd> ends{{LauncherAnswer::NoDoor, PackageEnd::NotHere},
                                                    {LauncherAnswer::TooSoon, PackageEnd::TooSoon},
                                                    {LauncherAnswer::NameTaken, PackageEnd::NameTaken},
                                                    {LauncherAnswer::NotStarted, PackageEnd::NotStarted}};
    Bench bench;
    for (const auto& [answer, end] : ends)
    {
      bench.toIntake = answer;
      bench.Open();
      bench.RequireEnd(end);
    }
    bench.toIntake = LauncherAnswer::Done;
    bench.mayPublish = false;
    const std::uint64_t last = bench.intake;
    bench.Open();
    bench.RequireEnd(PackageEnd::NotHere);
    Assert::AreEqual(last, bench.intake, L"a node does not even ask for one");
    bench.desk.OfferStored(APP, bench.world.objects.at(APP).heads.front(), DESK_TASK);
    bench.Run();
    bench.RequireEnd(PackageEnd::NotHere);
  }

  // ── What is no longer so ──

  TEST_METHOD(APackageIsForgottenAfterAnHour)
  {
    Bench bench;
    bench.Bring({});
    const Views::PackageFacts asked = bench.Asked();
    Assert::AreEqual(bench.now + RuntimeServiceCore::PACKAGE_KEPT_NANOSECONDS, bench.desk.NextNanoseconds());
    bench.Pass(RuntimeServiceCore::PACKAGE_KEPT_NANOSECONDS - 1);
    Assert::IsTrue(bench.Asked() == asked);
    bench.Pass(1);
    bench.RequireEnd(PackageEnd::Expired);
    bench.desk.Approve(asked);
    bench.Run();
    bench.RequireEnd(PackageEnd::Expired);
    Assert::AreEqual(std::uint64_t{0}, bench.desk.NextNanoseconds());
  }

  TEST_METHOD(AYesToSomethingElseIsNone)
  {
    Bench bench;
    bench.Bring({});
    Views::PackageFacts other = bench.Asked();
    other.manifest.name = "Another";
    bench.desk.Approve(other);
    bench.Run();
    Assert::IsTrue(bench.desk.Shown().step == PackageStep::Arrived && bench.instances.empty());
  }

  TEST_METHOD(WhatChangedWhileTheQuestionStoodIsAskedAgain)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    bench.Bring({.version = 3});
    // Another device publishes one meanwhile, over the same version.
    bench.beforeStart = [&bench, app] { bench.world.Republish(app); };
    bench.Approve();
    Assert::IsTrue(bench.desk.Shown().isAskedAgain);
    Assert::IsTrue(bench.Asked().follows == bench.world.objects.at(app).heads);
    Assert::AreEqual(std::size_t{1}, bench.published.size());

    bench.beforeStart = [&bench]
    { bench.objects = {{.object = NameOf(65, 1), .task = DESK_TASK, .isTaskSensitive = true, .mayRunOnNode = false}}; };
    bench.Approve();
    Assert::IsTrue(bench.desk.Shown().isAskedAgain && bench.Asked().objects.size() == 1, L"an object that was made for the app since");
    bench.Approve();
    Assert::IsTrue(bench.published.size() == 2 && bench.published.back() == std::pair(app, false));
  }

  // ── What may or may not have been written ──

  TEST_METHOD(AVersionWhoseAnswerWasLostIsFoundAndNotWrittenTwice)
  {
    for (const Publisher* const publisher : {&Maker(), static_cast<const Publisher*>(nullptr)})
    {
      Bench bench;
      bench.isCommitAnswerLost = true;
      bench.Bring({.publisher = publisher});
      bench.Approve();
      Assert::IsTrue(bench.desk.Shown().step == PackageStep::Published);
      Assert::IsTrue(bench.published.size() == 1 && bench.published.front().second);
      Assert::AreEqual(std::size_t{1}, bench.VersionCount(bench.published.front().first));
    }
  }

  TEST_METHOD(OneThatWasNotWrittenIsAskedAboutAgainAndTheAppIsMadeOnce)
  {
    for (const bool isEpochOver : {false, true})
    {
      Bench bench;
      bench.isCommitLost = !isEpochOver;
      bench.world.epochEndedCount = isEpochOver ? 1 : 0;
      const std::size_t objectCount = bench.world.objects.size();
      bench.Bring({});
      bench.Approve();
      Assert::IsTrue(!bench.Asked().app && bench.desk.Shown().trouble.has_value());
      Assert::IsTrue(bench.published.empty());
      bench.Approve();
      Assert::AreEqual(std::size_t{1}, bench.published.size());
      Assert::AreEqual(objectCount + 1, bench.world.objects.size());
      Assert::AreEqual(std::size_t{1}, bench.VersionCount(bench.published.front().first));
    }
  }

  TEST_METHOD(NobodyStopsWhatIsBeingPublished)
  {
    Bench bench;
    bench.Bring({});
    const std::uint64_t intake = bench.intake;
    bench.beforeCommit = [&bench]
    {
      bench.desk.Drop();
      bench.desk.Open(OTHER_TASK);
      bench.desk.OfferStored(APP, bench.world.objects.at(APP).heads.front(), DESK_TASK);
    };
    bench.Approve();
    Assert::IsTrue(bench.published.size() == 1 && bench.intake == intake);
  }

  /// A home device that was taken over can write a version that names a certificate nobody ever made. The broker says of it
  /// that it can't judge it yet, and goes on saying so once the device is removed (BrokerCoreTests/AuthorityTests).
  static void WriteWhatNobodyCanJudge(Bench& _bench, const Hash256& _app)
  {
    auto& object = _bench.world.objects.at(_app);
    const std::vector<Hash256> heads = object.heads;
    object.heads = {_app}; // it follows the creation, beside every true version
    _bench.world.Republish(_app);
    const Hash256 change = Crypto::HashOf(Crypto::HashKind::Change, object.versions.back().change);
    _bench.world.verdicts[change] = Encoding::ChangeVerdict::NotYet;
    object.heads = heads;
  }

  TEST_METHOD(AChangeNobodyCanJudgeKeepsNoNewVersionOut)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    WriteWhatNobodyCanJudge(bench, app);
    bench.Bring({.version = 2});
    Assert::AreEqual(std::size_t{0}, bench.Asked().unreadAppCount);
    Assert::IsTrue(bench.Asked().app == app, L"it is a version of the app that is there, and no new one");
    bench.Approve();
    Assert::IsTrue(bench.published.back() == std::pair(app, false));
  }

  TEST_METHOD(AChangeNobodyCanJudgeKeepsTheVersionBeforeOffered)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    const Hash256 first = bench.world.objects.at(app).heads.front();
    bench.Publish({.version = 2});
    WriteWhatNobodyCanJudge(bench, app);
    bench.desk.OfferStored(app, first, DESK_TASK);
    bench.Run();
    Assert::IsTrue(bench.Asked().app == app && bench.Asked().isFromStore);
  }

  TEST_METHOD(AVersionThatRestsOnOneNotJudgedYetLeavesTheAppUnread)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 app = bench.published.front().first;
    bench.world.verdicts[bench.world.objects.at(app).heads.front()] = Encoding::ChangeVerdict::NotYet;
    bench.world.Republish(app); // admitted, and follows the one that isn't yet: whose the app is can't be said
    bench.Bring({.version = 2});
    Assert::IsTrue(!bench.Asked().app && bench.Asked().unreadAppCount == 1);
  }

  TEST_METHOD(BothOfTwoThatAreTheSameAppCanGetTheNewVersion)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 first = bench.published.front().first;
    const Creation twin = CreationOf(210, bench.world.objects.at(first).created);
    bench.world.AddObject(twin);
    bench.world.CopyVersion(first, twin.name);
    bench.Publish({.version = 2});
    const Hash256 done = bench.published.back().first;
    const Hash256 other = done == first ? twin.name : first;

    // The other one still runs the old version, and is the only one left to offer it to.
    bench.Bring({.version = 2});
    Assert::IsTrue(bench.Asked().app == other && bench.Asked().candidates.size() == 1);
    bench.desk.Pick(other);
    bench.Run();
    Assert::IsTrue(bench.desk.Shown().step == PackageStep::Arrived && bench.Asked().app == other);
    bench.Approve();
    Assert::IsTrue(bench.published.back() == std::pair(other, false));

    bench.Bring({.version = 2});
    bench.RequireEnd(PackageEnd::AlreadyNewest);
  }

  TEST_METHOD(ALostAnswerDoesNotOfferTheVersionToTheOtherOfTwo)
  {
    Bench bench;
    bench.Publish({});
    const Hash256 first = bench.published.front().first;
    const Creation twin = CreationOf(210, bench.world.objects.at(first).created);
    bench.world.AddObject(twin);
    bench.world.CopyVersion(first, twin.name);
    bench.Bring({.version = 2});
    const auto meant = bench.Asked().app;
    bench.isCommitAnswerLost = true;
    bench.Approve();
    Assert::IsTrue(bench.published.size() == 2 && bench.published.back().first == meant);
    Assert::IsTrue(bench.desk.Shown().step == PackageStep::Published);
  }
};

} // namespace Neuron::RuntimeServiceCoreTests
