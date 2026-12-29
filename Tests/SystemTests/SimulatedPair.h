// Tests/SystemTests/SimulatedPair.h
//
// The first stage's two installations, each on a machine of its own in one simulation (ADR-070). Every process runs the
// program that its own main runs; only the platform under them is simulated (ADR-045). They start from what the fixture
// tool writes.
#pragma once

#include "CppUnitTest.h"

#include "AppPackage/HandInProgram.h"
#include "BrokerCore/Broker.h"
#include "Crypto/Hash256.h"
#include "Crypto/HashKind.h"
#include "Encoding/Change.h"
#include "Encoding/StoreRecord.h"
#include "GateCore/Gate.h"
#include "InstanceCore/InstanceProgram.h"
#include "IntakeCore/IntakeProgram.h"
#include "LauncherCore/Launcher.h"
#include "ObjectStoreCore/ObjectStore.h"
#include "PlacementCore/PlacementService.h"
#include "Platform/UdpAddress.h"
#include "RuntimeServiceCore/RootKeys.h"
#include "RuntimeServiceCore/RuntimeProgram.h"
#include "ScreenCore/ScreenProgram.h"
#include "Tests/SystemTests/DemonstratorComponents.h"
#include "Tools/FixtureCore/IdentitySteps.h"
#include "Tools/FixtureCore/FixtureState.h"
#include "Tools/FixtureCore/InstallationWriter.h"
#include "Tools/FixtureCore/JoinedSteps.h"
#include "Tools/FixtureCore/OwnerBox.h"
#include "Tools/FixtureCore/VersionList.h"
#include "Tools/FixtureCore/WorkspaceMaker.h"
#include "Tools/SimulatedPlatform/SimulatedWindow.h"
#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace Neuron::SystemTests
{

inline constexpr std::uint64_t MILLISECOND = 1'000'000;
inline constexpr std::uint64_t SECOND = 1'000 * MILLISECOND;

enum class Side : std::uint8_t
{
  Center,
  Edge,
  /// A third machine whose installation holds nothing: no identity, no keys, no object. It is there in every simulation
  /// and runs only where a test launches it (ADR-125).
  Newcomer
};
inline constexpr std::array BOTH_SIDES{Side::Center, Side::Edge};

inline const FixtureCore::FixtureState& Fixture()
{
  static const FixtureCore::FixtureState STATE = []
  {
    const DemonstratorComponents& components = Demonstrator();
    const auto built = FixtureCore::BuildFixture({.seed = 1,
                                                  .issuedAtSeconds = 1'800'000'000, // when a simulation's wall clock starts
                                                  .mergeComponent = components.tally,
                                                  .centralComponent = components.ledger,
                                                  .callerComponent = components.caller,
                                                  .helperComponents = {}});
    Microsoft::VisualStudio::CppUnitTestFramework::Assert::IsTrue(built.has_value(), L"the fixture must build");
    return built ? *built : FixtureCore::FixtureState{};
  }();
  return STATE;
}

/// How the object stores of a simulation treat old versions. As it stands they do what those of an installation do.
/// R8: a public aggregate, so plain fields.
struct StoreRules
{
  ObjectStoreCore::HistoryRule history;
  ObjectStoreCore::DayCountRule days;
};

class SimulatedPair
{
public:
  using Assert = Microsoft::VisualStudio::CppUnitTestFramework::Assert;

  explicit SimulatedPair(std::uint64_t _seed, const SimulatedPlatform::SimulationSettings& _settings = {},
                         const FixtureCore::FixtureState& _fixture = Fixture(), RuntimeServiceCore::RootKeys* _signer = nullptr,
                         RuntimeServiceCore::FallbackKeys* _fallbackKeys = nullptr, const StoreRules& _stores = {})
    : m_fixture(_fixture),
      m_choices(_seed),
      m_simulation(m_choices, _settings)
  {
    m_simulation.AddProgram("Launcher",
                            [](Platform::Port& _port) { return std::make_unique<LauncherCore::Launcher>(_port, _port.StartupBytes()); });
    m_simulation.AddProgram("ObjectStore",
                            [_stores](Platform::Port& _port)
                            {
                              return std::make_unique<ObjectStoreCore::ObjectStore>(
                                _port, ObjectStoreCore::HELD_BYTES_MAX, ObjectStoreCore::RewriteRule{}, _stores.history, _stores.days);
                            });
    AddService<GateCore::Gate>("Gate");
    AddService<BrokerCore::Broker>("Broker");
    AddService<PlacementCore::PlacementService>("Placement");
    m_simulation.AddProgram("RuntimeService",
                            [this, _signer, _fallbackKeys](Platform::Port& _port) -> std::unique_ptr<Platform::Program>
                            {
                              if (m_isWorkspaceMade && &_port == PortOfRuntime(Side::Center))
                              {
                                return std::make_unique<FixtureCore::WorkspaceMaker>(_port);
                              }
                              auto runtime = std::make_unique<RuntimeServiceCore::RuntimeProgram>(
                                _port, RuntimeServiceCore::RuntimeSettings{}, _signer, _fallbackKeys);
                              m_runtimes[&_port] = runtime.get();
                              return runtime;
                            });
    m_simulation.AddProgram("Screen",
                            [this](Platform::Port& _port)
                            {
                              auto screen = std::make_unique<ScreenCore::ScreenProgram>(_port);
                              m_screens[&_port] = screen.get();
                              return screen;
                            });
    AddService<InstanceCore::InstanceProgram>("Instance");
    AddService<IntakeCore::IntakeProgram>("Intake");
    m_simulation.AddProgram("HandIn",
                            [this](Platform::Port& _port)
                            {
                              return std::make_unique<AppPackage::HandInProgram>(_port, [this](std::string_view /*path*/)
                                                                                 { return std::optional(m_packageFile); });
                            });
    m_simulation.AddProgram("Fixture", {}); // by hand, because the tool waits for its store itself
    for (const Side side : BOTH_SIDES)
    {
      const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, side == Side::Center ? std::uint8_t{1} : std::uint8_t{2}}, 0);
      Of(side).machine = m_simulation.AddMachine({&address, 1});
      m_simulation.AddInstallation(Of(side).machine, INSTALLATION);
      WriteFixture(side);
    }
    const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, 3}, 0);
    Of(Side::Newcomer).machine = m_simulation.AddMachine({&address, 1});
    m_simulation.AddInstallation(Of(Side::Newcomer).machine, INSTALLATION);
  }

  // ── What happens to them ──

  /// From now on the center's runtime is the one that makes the workspace by itself (Tools/WorkspaceRuntime). `RuntimeAt`
  /// then has nothing for the center.
  void HaveWorkspaceMade()
  {
    m_isWorkspaceMade = true;
  }

  /// Puts records into the empty store of a machine that was never started.
  void WriteRecords(Side _side, const std::vector<std::vector<std::uint8_t>>& _records)
  {
    const auto process = m_simulation.Launch(Of(_side).machine, "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const std::vector<std::uint8_t> installation(INSTALLATION.begin(), INSTALLATION.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    Assert::IsTrue(FixtureCore::WriteStore(port, _records, 30 * SECOND).has_value(), L"the fixture must be written");
    m_simulation.Crash(process);
  }

  /// Puts one more record into the store of an installation that is not running, whatever is in it.
  void AppendRecord(Side _side, const std::vector<std::uint8_t>& _record)
  {
    const auto process = m_simulation.Launch(Of(_side).machine, "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const std::vector<std::uint8_t> installation(INSTALLATION.begin(), INSTALLATION.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    const auto store = port.OpenStore(Encoding::OBJECT_STORE_NAME);
    Assert::IsTrue(store.has_value());
    std::uint64_t durableAt = 0;
    while (true)
    {
      const Platform::Event event = port.Wait(port.MonotonicNanoseconds() + 30 * SECOND);
      if (const auto* opened = std::get_if<Platform::StoreOpened>(&event))
      {
        durableAt = opened->recordCount + 1;
        Assert::IsTrue(port.Append(*store, _record).has_value() && port.Flush(*store).has_value());
      }
      else if (const auto* durable = std::get_if<Platform::StoreDurable>(&event); durable != nullptr && durable->recordCount == durableAt)
      {
        break;
      }
      else if (std::holds_alternative<Platform::TimedOut>(event) || std::holds_alternative<Platform::StoreFailed>(event))
      {
        Assert::Fail(L"the record must be appended");
      }
    }
    m_simulation.Crash(process);
  }

  /// Runs HandIn at this machine with a file of these bytes, and gives the status it ends with, or nothing if it does
  /// not within a minute.
  [[nodiscard]] std::optional<std::uint32_t> HandIn(Side _side, std::vector<std::uint8_t> _package)
  {
    m_packageFile = std::move(_package);
    const auto process = m_simulation.Launch(Of(_side).machine, "HandIn", "--installation home Board.package");
    static_cast<void>(m_simulation.RunUntil([&] { return m_simulation.ExitStatus(process).has_value(); }, 60 * SECOND));
    return m_simulation.ExitStatus(process);
  }
  /// How many processes of this program run there.
  [[nodiscard]] std::size_t RunningCount(Side _side, std::string_view _program)
  {
    return m_simulation.Running(Of(_side).machine, _program).size();
  }

  void Launch(Side _side)
  {
    constexpr std::array<std::string_view, 3> ARGUMENTS{"--installation home --address 10.0.0.1:4100 --peer 10.0.0.2:4200",
                                                        "--installation home --address 10.0.0.2:4200 --peer 10.0.0.1:4100",
                                                        "--installation home --address 10.0.0.3:4300 --peer 10.0.0.1:4100"};
    Of(_side).launcher = m_simulation.Launch(Of(_side).machine, "Launcher", ARGUMENTS[static_cast<std::size_t>(_side)]);
  }
  /// With a window for the person who sits there.
  void LaunchWithScreen(Side _side)
  {
    constexpr std::array<std::string_view, 3> ARGUMENTS{"--installation home --address 10.0.0.1:4100 --peer 10.0.0.2:4200 --screen on",
                                                        "--installation home --address 10.0.0.2:4200 --peer 10.0.0.1:4100 --screen on",
                                                        "--installation home --address 10.0.0.3:4300 --screen on"};
    Of(_side).launcher = m_simulation.Launch(Of(_side).machine, "Launcher", ARGUMENTS[static_cast<std::size_t>(_side)]);
  }
  /// This machine is gone for good, and an empty one is started in its place, with a window and an address of its own.
  void ReplaceByAnEmptyOne(Side _side)
  {
    CutPower(_side);
    const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, 4}, 0);
    Of(_side).machine = m_simulation.AddMachine({&address, 1});
    m_simulation.AddInstallation(Of(_side).machine, INSTALLATION);
    Of(_side).launcher = m_simulation.Launch(Of(_side).machine, "Launcher", "--installation home --address 10.0.0.4:4400 --screen on");
  }
  /// What is in that window, or nothing when there is none or nothing in it yet.
  [[nodiscard]] const ScreenCore::ShownPicture* PictureAt(Side _side)
  {
    const auto running = m_simulation.Running(Of(_side).machine, "Screen");
    const auto screen = running.empty() ? m_screens.end() : m_screens.find(&m_simulation.PortOf(running.front()));
    return screen == m_screens.end() ? nullptr : screen->second->OnScreen(); // a process has its program from its first turn on
  }
  /// The runtime that runs there, or nothing when none does or it had no turn yet.
  [[nodiscard]] RuntimeServiceCore::RuntimeProgram* RuntimeAt(Side _side)
  {
    const auto running = m_simulation.Running(Of(_side).machine, "RuntimeService");
    const auto runtime = running.empty() ? m_runtimes.end() : m_runtimes.find(&m_simulation.PortOf(running.front()));
    return runtime == m_runtimes.end() ? nullptr : runtime->second;
  }
  /// The time there, as the runtime is handed it.
  [[nodiscard]] RuntimeServiceCore::Moment NowAt(Side _side)
  {
    Platform::Port& port = m_simulation.PortOf(m_simulation.Running(Of(_side).machine, "RuntimeService").front());
    return {.monotonicNanoseconds = port.MonotonicNanoseconds(), .wallNanoseconds = port.WallClockNanoseconds()};
  }
  [[nodiscard]] SimulatedPlatform::SimulatedWindow* WindowAt(Side _side)
  {
    const auto running = m_simulation.Running(Of(_side).machine, "Screen");
    return running.empty() ? nullptr : m_simulation.WindowOf(running.front());
  }
  void LaunchBoth()
  {
    Launch(Side::Center);
    Launch(Side::Edge);
  }

  void CutLink()
  {
    m_simulation.CutLink(Of(Side::Center).machine, Of(Side::Edge).machine);
  }
  void RestoreLink()
  {
    m_simulation.RestoreLink(Of(Side::Center).machine, Of(Side::Edge).machine);
  }

  /// Ends the first process of this program at once. False, and nothing done, if none runs.
  bool Crash(Side _side, std::string_view _program)
  {
    const auto running = m_simulation.Running(Of(_side).machine, _program);
    if (!running.empty())
    {
      m_simulation.Crash(running.front());
    }
    return !running.empty();
  }

  void CutPower(Side _side)
  {
    m_simulation.CutPower(Of(_side).machine);
  }

  /// Moves a machine's wall clock to this many seconds since 1970, as if it had been off or had been set.
  void SetWallClock(Side _side, std::uint64_t _seconds)
  {
    m_simulation.SetWallClock(Of(_side).machine, static_cast<std::int64_t>(_seconds * SECOND));
  }

  /// Asks a launcher to stop, and gives the status it ends with, or nothing if it does not within ten seconds.
  [[nodiscard]] std::optional<std::uint32_t> Stop(Side _side)
  {
    const auto status = [this, _side] { return m_simulation.ExitStatus(Of(_side).launcher); };
    m_simulation.AskToStop(Of(_side).launcher);
    static_cast<void>(m_simulation.RunUntil([&status] { return status().has_value(); }, 10 * SECOND));
    return status();
  }

  /// What the person at a machine's screen would ask, left for its identity broker by the fixture tool (ADR-076), and
  /// what the broker answered before. The installation has to be stopped.
  /// What the fixture tool does with --identity, to the edge device, at a machine that is stopped.
  [[nodiscard]] std::expected<bool, FixtureCore::FixtureFault> IdentityStep(Side _side, FixtureCore::IdentityStep _step)
  {
    const auto process = m_simulation.Launch(Of(_side).machine, "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const std::vector<std::uint8_t> installation(INSTALLATION.begin(), INSTALLATION.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    const auto done = FixtureCore::RunIdentityStep(port, _step, 1, 30 * SECOND);
    m_simulation.Crash(process);
    return done;
  }

  /// What the fixture tool does with --joined start, at a machine that is stopped: its runtime starts the caller once more.
  void StartCallerAgain(Side _side)
  {
    OnStoppedStore(_side,
                   [](Platform::Port& _port)
                   {
                     const auto done = FixtureCore::RunJoinedStep(_port, FixtureCore::JoinedStep::StartCaller, Demonstrator().tally,
                                                                  Demonstrator().caller, 30 * SECOND);
                     Assert::IsTrue(done.value_or(false), L"the caller must be left to the runtime");
                   });
  }

  /// What the fixture tool prints with --versions, at a machine that is stopped.
  [[nodiscard]] FixtureCore::VersionList VersionListOf(Side _side)
  {
    FixtureCore::VersionList list;
    OnStoppedStore(_side,
                   [&list](Platform::Port& _port)
                   {
                     const auto read = FixtureCore::ReadVersionList(_port, 30 * SECOND);
                     Assert::IsTrue(read.has_value(), L"the store must be read");
                     list = read.value_or(FixtureCore::VersionList{});
                   });
    return list;
  }

  [[nodiscard]] FixtureCore::OwnerBoxes ExchangeOwnerBoxes(Side _side, const std::vector<std::vector<std::uint8_t>>& _requests)
  {
    const auto process = m_simulation.Launch(Of(_side).machine, "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const std::vector<std::uint8_t> installation(INSTALLATION.begin(), INSTALLATION.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    const auto boxes = FixtureCore::ExchangeOwnerBoxes(port, _requests, 30 * SECOND);
    Assert::IsTrue(boxes.has_value(), L"the owner's requests must be left");
    m_simulation.Crash(process);
    return boxes.value_or(FixtureCore::OwnerBoxes{});
  }

  [[nodiscard]] SimulatedPlatform::Simulation& Simulation()
  {
    return m_simulation;
  }

  // ── What they say ──

  /// The lines of this machine that have this in them, in order.
  [[nodiscard]] std::vector<std::string> Lines(Side _side, std::string_view _part) const
  {
    std::vector<std::string> lines;
    for (const SimulatedPlatform::ConsoleLine& line : m_simulation.ConsoleLines())
    {
      if (line.machine == Of(_side).machine && line.text.contains(_part))
      {
        lines.push_back(line.text);
      }
    }
    return lines;
  }
  [[nodiscard]] bool HasSaid(Side _side, std::string_view _part) const
  {
    return std::ranges::any_of(m_simulation.ConsoleLines(), [this, _side, _part](const SimulatedPlatform::ConsoleLine& _line)
                               { return _line.machine == Of(_side).machine && _line.text.contains(_part); });
  }
  void RequireSaid(Side _side, std::string_view _part, std::uint64_t _nanosecondsMax)
  {
    if (!m_simulation.RunUntil([&] { return HasSaid(_side, _part); }, _nanosecondsMax))
    {
      Fail(std::format("was not said in time: {}", _part));
    }
  }

  /// Whether a launcher has ended, and with what.
  [[nodiscard]] std::optional<std::uint32_t> ExitStatus(Side _side) const
  {
    return m_simulation.ExitStatus(Of(_side).launcher);
  }

  /// Everything the machines wrote, and then what is wrong.
  void Fail(std::string_view _what) const
  {
    using Microsoft::VisualStudio::CppUnitTestFramework::Logger;
    for (const SimulatedPlatform::ConsoleLine& line : m_simulation.ConsoleLines())
    {
      Logger::WriteMessage(std::format("{:12.6f} {} {}\n", static_cast<double>(line.timeNanoseconds) / static_cast<double>(SECOND),
                                       line.machine == Of(Side::Center).machine ? "center"
                                       : line.machine == Of(Side::Edge).machine ? "edge  "
                                                                                : "new   ",
                                       line.text)
                             .c_str());
    }
    Assert::Fail(std::wstring(_what.begin(), _what.end()).c_str());
  }

  // ── What their stores hold ──

  /// The names of the writes to an object that a machine's store holds.
  [[nodiscard]] std::set<Crypto::Hash256> WritesOf(Side _side, const Crypto::Hash256& _object) const
  {
    std::set<Crypto::Hash256> writes;
    for (const auto& bytes : m_simulation.StoreRecords(Of(_side).machine, INSTALLATION, Encoding::OBJECT_STORE_NAME))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      if (commit == nullptr)
      {
        continue;
      }
      for (const Encoding::StoreEntry& entry : commit->entries)
      {
        const auto* held = std::get_if<Encoding::ChangeEntry>(&entry);
        const auto change = held != nullptr ? Encoding::ReadChange(held->change) : std::unexpected(Encoding::EncodingFault{});
        const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
        if (write != nullptr && write->object == _object)
        {
          writes.insert(Crypto::HashOf(Crypto::HashKind::Change, held->change));
        }
      }
    }
    return writes;
  }

  /// The devices that signed them.
  [[nodiscard]] std::set<Crypto::Hash256> SignersOf(Side _side, const Crypto::Hash256& _object) const
  {
    std::set<Crypto::Hash256> signers;
    for (const auto& bytes : StoreRecordsOf(_side))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
      {
        const auto* held = std::get_if<Encoding::ChangeEntry>(&entry);
        const auto change = held != nullptr ? Encoding::ReadChange(held->change) : std::unexpected(Encoding::EncodingFault{});
        const auto* write = change ? std::get_if<Encoding::WriteObject>(&change->body) : nullptr;
        if (write != nullptr && write->object == _object)
        {
          signers.insert(change->signer.device);
        }
      }
    }
    return signers;
  }

  /// The names of the objects of a type that a machine's store holds.
  [[nodiscard]] std::set<Crypto::Hash256> ObjectsOfType(Side _side, std::uint32_t _objectType) const
  {
    std::set<Crypto::Hash256> objects;
    for (const auto& bytes : StoreRecordsOf(_side))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      if (commit == nullptr)
      {
        continue;
      }
      for (const Encoding::StoreEntry& entry : commit->entries)
      {
        const auto* held = std::get_if<Encoding::ChangeEntry>(&entry);
        const auto change = held != nullptr ? Encoding::ReadChange(held->change) : std::unexpected(Encoding::EncodingFault{});
        const auto* creation = change ? std::get_if<Encoding::CreateObject>(&change->body) : nullptr;
        if (creation != nullptr && creation->objectType == _objectType)
        {
          objects.insert(Crypto::HashOf(Crypto::HashKind::Change, held->change));
        }
      }
    }
    return objects;
  }

  /// Every record a machine's object store holds, as its file has them.
  [[nodiscard]] std::vector<std::vector<std::uint8_t>> StoreRecordsOf(Side _side) const
  {
    return m_simulation.StoreRecords(Of(_side).machine, INSTALLATION, Encoding::OBJECT_STORE_NAME);
  }

  /// Whether a machine's store may lack content that others have (ADR-117).
  [[nodiscard]] bool IsCacheStore(Side _side) const
  {
    return std::ranges::any_of(StoreRecordsOf(_side),
                               [](const std::vector<std::uint8_t>& _bytes)
                               {
                                 const auto record = Encoding::ReadStoreRecord(_bytes);
                                 const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
                                 return commit != nullptr && std::holds_alternative<Encoding::CacheStoreEntry>(commit->entries.front());
                               });
  }

  /// How many writes the center has made to the ledger.
  [[nodiscard]] std::size_t PostCount() const
  {
    return WritesOf(Side::Center, m_fixture.names.centralObject).size();
  }

  /// Whether what the caller asked for is there once, and everywhere it belongs: one write to the merge object at both,
  /// the same one, and one to the central object at the center.
  [[nodiscard]] bool IsReconciled() const
  {
    const auto atEdge = WritesOf(Side::Edge, m_fixture.names.mergeObject);
    return atEdge.size() == 1 && atEdge == WritesOf(Side::Center, m_fixture.names.mergeObject) &&
           WritesOf(Side::Center, m_fixture.names.centralObject).size() == 1;
  }

private:
  static constexpr std::string_view INSTALLATION = "home";

  struct Installation
  {
    SimulatedPlatform::MachineNumber machine{};
    SimulatedPlatform::ProcessNumber launcher{};
  };

  template <class Service> void AddService(std::string_view _name)
  {
    m_simulation.AddProgram(_name, [](Platform::Port& _port) { return std::make_unique<Service>(_port); });
  }

  /// Hands `_step` the port of a tool that has the installation of a stopped machine open.
  template <class Step> void OnStoppedStore(Side _side, const Step& _step)
  {
    const auto process = m_simulation.Launch(Of(_side).machine, "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const std::vector<std::uint8_t> installation(INSTALLATION.begin(), INSTALLATION.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    _step(port);
    m_simulation.Crash(process);
  }

  [[nodiscard]] const Platform::Port* PortOfRuntime(Side _side)
  {
    const auto running = m_simulation.Running(Of(_side).machine, "RuntimeService");
    return running.empty() ? nullptr : &m_simulation.PortOf(running.front());
  }

  void WriteFixture(Side _side)
  {
    WriteRecords(_side, _side == Side::Center ? m_fixture.centerRecords : m_fixture.edgeRecords);
  }

  [[nodiscard]] Installation& Of(Side _side)
  {
    return m_installations[static_cast<std::size_t>(_side)];
  }
  [[nodiscard]] const Installation& Of(Side _side) const
  {
    return m_installations[static_cast<std::size_t>(_side)];
  }

  const FixtureCore::FixtureState& m_fixture;
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  std::array<Installation, 3> m_installations;
  std::map<const Platform::Port*, const ScreenCore::ScreenProgram*> m_screens; // that run now, or did
  std::map<const Platform::Port*, RuntimeServiceCore::RuntimeProgram*> m_runtimes;
  bool m_isWorkspaceMade = false;
  std::vector<std::uint8_t> m_packageFile; // the one that HandIn reads, whatever it is asked for
};

} // namespace Neuron::SystemTests
