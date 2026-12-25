// Tests/SystemTests/PackageTests.cpp
//
// An app that ncc built comes in at one of two whole installations, by the programs that a person would use for it
// (ADR-142). What they would press is called at the workspace here, because the question is not on the screen yet.
#include "pch.h"
#include "CppUnitTest.h"

#include "AppPackage/IntakeReport.h"
#include "AppPackage/PackageTransfer.h"
#include "Encoding/AppManifest.h"
#include "Encoding/StartedPrograms.h"
#include "Encoding/StoreRecord.h"
#include "Runtime/ComponentShape.h"
#include "Tests/SystemTests/SimulatedPair.h"
#include "Tools/PackCore/PackApp.h"
#include "Views/ShownPackage.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

using Microsoft::VisualStudio::CppUnitTestFramework::Assert;

namespace Neuron::SystemTests
{
namespace
{

using Crypto::Hash256;
using Views::PackageEnd;
using Views::PackageStep;

constexpr std::uint64_t DONE_NANOSECONDS_MAX = 60 * SECOND;
constexpr std::string_view SAID = "Hello from the second version.";
constexpr std::string_view SECOND_SOURCE = R"c(#include <stdio.h>
int main(void)
{
  puts("Hello from the second version.");
  return 0;
}
)c";

template <class Result> [[nodiscard]] auto Held(Result _result)
{
  if (!_result.has_value())
  {
    Assert::Fail(L"there is nothing here");
  }
  return *std::move(_result);
}

/// The first app, and a second version of it that says something else.
[[nodiscard]] const std::vector<std::uint8_t>& Hello(std::uint64_t _version)
{
  static const std::array COMPONENTS{
    CompileApp("Hello"), CompileApp("HelloAgain", std::array{WrittenSource{.name = "Apps/HelloAgain/Hello.c", .text = SECOND_SOURCE}})};
  return COMPONENTS[_version - 1];
}

[[nodiscard]] Hash256 MarkOfHello()
{
  Hash256 mark{};
  mark.fill(0x5A);
  return mark;
}

[[nodiscard]] std::vector<std::uint8_t> PackageOfHello(std::uint64_t _version)
{
  return Held(PackCore::PackApp({.name = "Hello", .mark = MarkOfHello(), .version = _version}, std::array{Hello(_version)}));
}

/// Two devices of yours. The first stage's edge is a node, which gets an object only where you let it (ADR-087).
[[nodiscard]] const FixtureCore::FixtureState& TwoHomes()
{
  static const FixtureCore::FixtureState STATE = []
  {
    const DemonstratorComponents& components = Demonstrator();
    return Held(FixtureCore::BuildFixture({.seed = 1,
                                           .issuedAtSeconds = 1'800'000'000,
                                           .mergeComponent = components.tally,
                                           .centralComponent = components.ledger,
                                           .callerComponent = {},
                                           .helperComponents = {},
                                           .isEdgeHome = true}));
  }();
  return STATE;
}

/// Stands in for an Intake that a package took over: it looks at nothing, and hands the runtime what the test has.
class LyingIntake final : public Platform::Program
{
public:
  LyingIntake(Platform::Port& _port, std::vector<std::uint8_t> _package)
    : m_port(_port),
      m_sender(std::move(_package))
  {
  }
  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    const auto report = AppPackage::WriteIntakeReport({.outcome = AppPackage::DoorOutcome::Handed, .word = AppPackage::DoorWord::Whole});
    [[maybe_unused]] const auto told = m_port.Send(m_port.StartupChannels()[1], report);
    return Go();
  }
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (std::holds_alternative<Platform::StopAsked>(_event) || std::holds_alternative<Platform::ChannelClosed>(_event))
    {
      return {.exitStatus = 0};
    }
    return Go();
  }

private:
  [[nodiscard]] Platform::NextTurn Go() noexcept
  {
    [[maybe_unused]] const auto state = m_sender.Send(m_port, m_port.StartupChannels()[1]);
    return {};
  }

  Platform::Port& m_port;
  AppPackage::PackageSender m_sender;
};

/// Somebody at the center, and the edge beside it.
struct Person
{
  const FixtureCore::FixtureState& fixture;
  SimulatedPair pair;

  explicit Person(std::uint64_t _seed, const FixtureCore::FixtureState& _fixture = Fixture())
    : fixture(_fixture),
      pair(_seed, {}, _fixture)
  {
    pair.LaunchWithScreen(Side::Center);
    pair.LaunchWithScreen(Side::Edge);
    pair.Simulation().RunFor(20 * SECOND); // each knows its devices and its tasks
  }

  [[nodiscard]] RuntimeServiceCore::WorkspaceHost& At(Side _side)
  {
    return pair.RuntimeAt(_side)->Workspace();
  }
  [[nodiscard]] const Views::ShownPackage& Shown(Side _side = Side::Center)
  {
    return At(_side).Package();
  }
  /// The runtime sleeps while the test calls it, and does it with the next that it hears: here a pointer that moves.
  void Wake(Side _side)
  {
    pair.WindowAt(_side)->Do([](Platform::InputQueue& _queue) { _queue.PressButton(Platform::PointerButton::Primary, 1, 1); });
    pair.WindowAt(_side)->Do([](Platform::InputQueue& _queue) { _queue.ReleaseButton(Platform::PointerButton::Primary, 1, 1); });
    pair.Simulation().RunFor(200 * MILLISECOND);
  }
  void Await(PackageStep _step, Side _side = Side::Center)
  {
    if (!pair.Simulation().RunUntil([&] { return Shown(_side).step == _step; }, DONE_NANOSECONDS_MAX))
    {
      pair.Fail(std::format("step {}, end {} instead of step {}", static_cast<int>(Shown(_side).step), static_cast<int>(Shown(_side).end),
                            static_cast<int>(_step)));
    }
  }
  void Open(Side _side = Side::Center)
  {
    At(_side).BringInApp(fixture.names.task, pair.NowAt(_side));
    Wake(_side);
  }
  void Bring(std::vector<std::uint8_t> _package)
  {
    Open();
    Await(PackageStep::Open);
    Assert::IsTrue(pair.HandIn(Side::Center, std::move(_package)) == AppPackage::HAND_IN_DONE);
    Await(PackageStep::Arrived);
  }
  void Approve()
  {
    At(Side::Center).ApprovePackage(Held(Shown().facts), pair.NowAt(Side::Center));
    Wake(Side::Center);
  }
  /// Both have as many versions of the app.
  void AwaitVersions(const Hash256& _app, std::size_t _count)
  {
    const auto isSo = [&]
    { return std::ranges::all_of(BOTH_SIDES, [&](Side _side) { return pair.WritesOf(_side, _app).size() == _count; }); };
    if (!pair.Simulation().RunUntil(isSo, DONE_NANOSECONDS_MAX))
    {
      pair.Fail("the version must be at both");
    }
  }
  /// The installation starts the app's program from its next start on. Nothing on the screen can do that yet.
  void StartFromNowOn(Side _side, const Hash256& _app, std::span<const std::uint8_t> _component)
  {
    const FixtureCore::FixtureNames& names = fixture.names;
    const Encoding::StartedPrograms programs{
      .programs = {
        {.component = Encoding::NameOfItem(Encoding::ItemKind::Component, _component),
         .app = _app,
         .holder = {.kind = Encoding::PrincipalKind::Device, .name = _side == Side::Center ? names.centerDevice : names.edgeDevice},
         .arguments = {},
         .imports = {Encoding::ConsoleImport{}}}}};
    Encoding::StoreCommit commit;
    commit.entries.emplace_back(Encoding::KeptValueEntry{.service = Encoding::KeepingService::Runtime,
                                                         .name = Encoding::STARTED_PROGRAMS_NAME,
                                                         .value = Held(Encoding::WriteStartedPrograms(programs))});
    pair.AppendRecord(_side, Held(Encoding::WriteStoreRecord(commit)));
  }
};

} // namespace

TEST_CLASS(PackageTests)
{
public:
  TEST_METHOD(AnAppThatIsApprovedAtOneInstallationRunsAtBoth)
  {
    Person person(21, TwoHomes());
    const auto appsBefore = person.pair.ObjectsOfType(Side::Center, Encoding::APP_OBJECT_TYPE);
    person.Bring(PackageOfHello(1));
    Assert::IsTrue(person.pair.RunningCount(Side::Center, "Instance") == 0 || person.pair.RunningCount(Side::Center, "Intake") == 0);
    const Views::PackageFacts asked = Held(person.Shown().facts);
    Assert::IsTrue(asked.manifest.name == "Hello" && !asked.app && !asked.manifest.publisher);
    Assert::IsTrue(asked.imports.size() == 1 && asked.imports.front().isNeuronCores, L"it asks for the console, and nothing more");
    person.Approve();
    person.Await(PackageStep::Published);

    std::vector<Hash256> made;
    std::ranges::set_difference(person.pair.ObjectsOfType(Side::Center, Encoding::APP_OBJECT_TYPE), appsBefore, std::back_inserter(made));
    Assert::AreEqual(std::size_t{1}, made.size());
    const Hash256 app = made.front();
    person.AwaitVersions(app, 1);

    // The second version of an app that nobody signed: the person says which app it is one of.
    person.pair.Simulation().RunFor(20 * SECOND); // between two doors
    person.Bring(PackageOfHello(2));
    Assert::IsTrue(!Held(person.Shown().facts).app);
    person.At(Side::Center).PickAppOfPackage(app, person.pair.NowAt(Side::Center));
    person.Wake(Side::Center);
    person.Await(PackageStep::Arrived);
    Assert::IsTrue(Held(person.Shown().facts).app == app && Held(person.Shown().facts).before.size() == 1);
    person.Approve();
    person.Await(PackageStep::Published);
    person.AwaitVersions(app, 2);

    person.pair.Simulation().RunFor(5 * SECOND);
    for (const Side side : BOTH_SIDES)
    {
      Assert::IsFalse(person.pair.HasSaid(side, SAID), L"nothing of it ran until now");
      person.pair.CutPower(side);
      person.StartFromNowOn(side, app, Hello(2));
      person.pair.Launch(side);
    }
    for (const Side side : BOTH_SIDES)
    {
      person.pair.RequireSaid(side, SAID, DONE_NANOSECONDS_MAX);
    }
  }

  TEST_METHOD(ANoLeavesTheStoreAsItWas)
  {
    Person person(22);
    person.pair.Simulation().RunFor(50 * SECOND); // the broker writes down once a minute how late it is
    const auto before = person.pair.StoreRecordsOf(Side::Center);
    const std::size_t instances = person.pair.RunningCount(Side::Center, "Instance");
    person.Bring(PackageOfHello(1));
    Assert::AreEqual(instances, person.pair.RunningCount(Side::Center, "Instance"), L"nothing is started before the yes");
    person.At(Side::Center).DropPackage(person.pair.NowAt(Side::Center));
    person.Wake(Side::Center);
    person.pair.Simulation().RunFor(10 * SECOND);
    Assert::IsTrue(before == person.pair.StoreRecordsOf(Side::Center), L"byte for byte");
    Assert::AreEqual(std::size_t{0}, person.pair.RunningCount(Side::Center, "Intake"));
  }

  TEST_METHOD(ANodeHasNoDoorAlsoWhereSomebodySitsAtIt)
  {
    Person person(23);
    person.Open(Side::Edge);
    Assert::IsTrue(person.Shown(Side::Edge).step == PackageStep::Shut && person.Shown(Side::Edge).end == PackageEnd::NotHere);
    Assert::IsTrue(person.pair.HandIn(Side::Edge, PackageOfHello(1)) == AppPackage::HAND_IN_NO_DOOR);
    Assert::IsTrue(person.pair.HandIn(Side::Center, PackageOfHello(1)) == AppPackage::HAND_IN_NO_DOOR, L"nobody opened that one");
  }

  TEST_METHOD(AnIntakeThatWasTakenOverGetsAFalseComponentNoFurtherThanAnInstance)
  {
    // The manifest says of the second version what is true of the first one, and hashes and sizes agree.
    const std::vector<std::uint8_t> file = Hello(2);
    auto shape = Held(Runtime::ReadComponentShape(file));
    shape.memoryBytes *= 2;
    Encoding::AppManifest manifest;
    manifest.name = "Hello";
    manifest.mark = MarkOfHello();
    manifest.version = 1;
    manifest.components.push_back({.interfaces = shape.interfaces,
                                   .builds = {{.pcodeVersion = PCode::PCODE_VERSION,
                                               .component = Encoding::NameOfItem(Encoding::ItemKind::Component, file),
                                               .memoryBytes = shape.memoryBytes,
                                               .frameSlotCount = shape.frameSlotCount}}});
    const std::array<std::span<const std::uint8_t>, 1> builds{file};
    const std::vector<std::uint8_t> package = Held(AppPackage::WritePackage(manifest, std::nullopt, builds));

    Person person(24);
    const auto appsBefore = person.pair.ObjectsOfType(Side::Center, Encoding::APP_OBJECT_TYPE);
    person.Open();
    person.Await(PackageStep::Open);
    Assert::IsTrue(person.pair.HandIn(Side::Center, package) == AppPackage::HAND_IN_REFUSED, L"the real Intake sees it");
    person.Await(PackageStep::Shut); // the runtime hears of it from Intake, and not before HandIn does
    Assert::IsTrue(person.Shown().end == PackageEnd::WrongComponent);

    person.pair.Simulation().AddProgram("Intake",
                                        [&package](Platform::Port& _port) { return std::make_unique<LyingIntake>(_port, package); });
    person.pair.Simulation().RunFor(20 * SECOND); // between two doors
    person.Open();
    person.Await(PackageStep::Arrived);
    person.Approve();
    person.Await(PackageStep::Shut);
    Assert::IsTrue(person.Shown().end == PackageEnd::ComponentRefused);
    Assert::IsTrue(appsBefore == person.pair.ObjectsOfType(Side::Center, Encoding::APP_OBJECT_TYPE));
  }
};

} // namespace Neuron::SystemTests
