// Tests/SystemTests/Homes.h
//
// Whole installations on machines of their own, for the tests in which a machine is no device yet: the demonstrator's
// two devices, a newcomer and two storage nodes. Every object store, gate and broker runs as its own main runs it.
//
// Nothing in an installation asks a broker for the person yet, and the fixture's boxes (ADR-076) are read once, at a
// start, by a broker that has an identity. So at the machines where the person is asked more than once, a stand-in for
// the screen runs in the runtime's place: the launcher starts it as the runtime, and it hands the broker what a test
// asks. A broker without an identity is asked the same way.
#pragma once

#include "Tests/SystemTests/SimulatedPair.h"

#include "BrokerCore/MachineSigner.h"
#include "Crypto/SigningKey.h"
#include "Encoding/BackupDesk.h"
#include "Encoding/BackupMessages.h"
#include "Encoding/DeviceKeys.h"
#include "Encoding/Keys.h"
#include "Encoding/LauncherRecords.h"
#include "Encoding/OwnerRequest.h"
#include "Encoding/RecoveryKeyLocks.h"
#include "Encoding/RuntimeBrokerCalls.h"
#include "Encoding/StoreRecord.h"
#include "Ipc/ChannelLink.h"
#include "Tools/FixtureCore/JoinedSteps.h"
#include "Tools/FixtureCore/FixtureKeys.h"
#include "Tools/FixtureCore/StandInProgram.h"
#include "Tools/FixtureCore/StandInScript.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::SystemTests
{

using namespace Microsoft::VisualStudio::CppUnitTestFramework;

using Bytes = std::vector<std::uint8_t>;
using Crypto::Hash256;

inline constexpr std::string_view HOME = "home";
inline constexpr FixtureCore::FixtureSeed FIXTURE_SEED = 1;

// ── The stand-in for the screen ──

/// What the test asks at one machine, and what its broker answered.
struct Desk
{
  struct Asked
  {
    Encoding::RuntimeToBroker request; // what the person asks, or a call the runtime would make
    bool isSent = false;
    bool hasEnded = false;
    std::optional<Encoding::RuntimeToBrokerAnswer> answer;
  };
  std::deque<std::shared_ptr<Asked>> asked;
};

inline constexpr Ipc::Window SCREEN_WINDOW{
  .callCountMax = 16, .callBytesMax = std::uint64_t{1} << 20u, .answerBytesMax = std::uint64_t{1} << 20u};
inline constexpr std::uint32_t ANSWER_BYTES_MAX = std::uint32_t{1} << 20u;
inline constexpr std::uint64_t LOOK_NANOSECONDS = 20 * MILLISECOND;
inline constexpr std::uint64_t CALL_NANOSECONDS = 30 * SECOND;

/// Started by the launcher as the runtime. It holds the runtime's channels open, takes nothing on, and asks the broker
/// what the test has left at its desk.
class Screen final : public Platform::Program
{
public:
  Screen(Platform::Port& _port, Desk& _desk) noexcept
    : m_port(_port),
      m_desk(_desk)
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    const auto channels = m_port.StartupChannels();
    const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
    if (!start || start->channels.size() != channels.size())
    {
      return {.deadlineNanoseconds = Platform::WAIT_FOREVER, .exitStatus = 2};
    }
    for (std::size_t index = 0; index < channels.size(); ++index)
    {
      m_links[start->channels[index]] = std::make_unique<Ipc::ChannelLink>(m_port, channels[index], SCREEN_WINDOW);
    }
    return Turn();
  }

  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (std::holds_alternative<Platform::StopAsked>(_event))
    {
      return End(0);
    }
    if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&_event))
    {
      // A placement scheduler that was replaced. The stand-in asks it nothing.
      m_port.CloseChannel(handed->channel);
    }
    for (auto& [neighbor, link] : m_links)
    {
      static_cast<void>(link->Handle(_event));
    }
    return Turn();
  }

private:
  [[nodiscard]] Platform::NextTurn End(std::uint32_t _exitStatus) noexcept
  {
    // What the broker was asked and has not answered is asked again of the one that is started next.
    for (auto& [call, asked] : m_waiting)
    {
      asked->isSent = false;
    }
    m_waiting.clear();
    m_links.clear();
    return {.deadlineNanoseconds = Platform::WAIT_FOREVER, .exitStatus = _exitStatus};
  }

  [[nodiscard]] Platform::NextTurn Turn() noexcept
  {
    using Encoding::InstallationProcess;
    for (auto& [neighbor, link] : m_links)
    {
      while (auto event = link->Calls().NextEvent())
      {
        if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
        {
          const auto call = neighbor == InstallationProcess::Launcher ? Encoding::ReadServiceCall(arrived->record)
                                                                      : std::unexpected(Encoding::EncodingFault{});
          if (call && std::holds_alternative<Encoding::StopService>(*call))
          {
            [[maybe_unused]] const auto answered = link->Calls().Answer(arrived->call, {});
            link->SendWaiting();
            return End(0);
          }
          if (neighbor == InstallationProcess::ObjectStore)
          {
            // The store tells the runtime what changed, and tells it again at once when it is refused as having no
            // room. The stand-in shows nothing, so it has heard it.
            [[maybe_unused]] const auto heard = link->Calls().Answer(arrived->call, {});
            continue;
          }
          const auto told = neighbor == InstallationProcess::Broker ? Encoding::ReadBrokerToRuntime(arrived->record)
                                                                    : std::unexpected(Encoding::EncodingFault{});
          if (told && std::holds_alternative<Encoding::ViewChanged>(*told))
          {
            // The same of the broker, which tells that its view of the identity changed until it is heard.
            [[maybe_unused]] const auto heard = link->Calls().Answer(arrived->call, {});
            continue;
          }
          [[maybe_unused]] const auto refused = link->Calls().Refuse(arrived->call);
        }
        else if (const auto* answer = std::get_if<Ipc::AnswerArrived>(&*event))
        {
          Finish(answer->call,
                 Encoding::ReadRuntimeToBrokerAnswer(answer->record)
                   .value_or(Encoding::RuntimeToBrokerAnswer{.outcome = PCode::Outcome::NeedsChecking, .detail = 0, .results = {}}));
        }
        else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
        {
          Finish(ended->call, Encoding::RuntimeToBrokerAnswer{.outcome = Ipc::OutcomeOf(ended->end), .detail = 0, .results = {}});
        }
        else if (std::holds_alternative<Ipc::ConnectionClosed>(*event))
        {
          // Without the launcher, the store or the broker there is no installation; the launcher starts every service
          // again when one of them ends, and this one with them.
          if (neighbor != InstallationProcess::Placement)
          {
            return End(3);
          }
        }
      }
    }
    const auto broker = m_links.find(InstallationProcess::Broker);
    if (broker != m_links.end())
    {
      for (const std::shared_ptr<Desk::Asked>& asked : m_desk.asked)
      {
        if (asked->isSent || asked->hasEnded)
        {
          continue;
        }
        auto record = Encoding::WriteRuntimeToBroker(asked->request);
        const auto call =
          record ? broker->second->Calls().Call(std::move(*record), ANSWER_BYTES_MAX, m_port.MonotonicNanoseconds() + CALL_NANOSECONDS)
                 : std::unexpected(Ipc::CallFault::TooLarge);
        if (!call)
        {
          break; // the broker has not said yet what it takes, or has as much as it takes
        }
        asked->isSent = true;
        m_waiting.emplace_back(*call, asked);
      }
    }
    for (auto& [neighbor, link] : m_links)
    {
      link->SendWaiting();
    }
    // The test leaves what it asks without waking anybody.
    return {.deadlineNanoseconds = m_port.MonotonicNanoseconds() + LOOK_NANOSECONDS, .exitStatus = std::nullopt};
  }

  void Finish(Ipc::OutgoingCallId _call, Encoding::RuntimeToBrokerAnswer&& _answer) noexcept
  {
    const auto found = std::ranges::find_if(m_waiting, [_call](const auto& _waiting) { return _waiting.first == _call; });
    if (found != m_waiting.end())
    {
      found->second->answer = std::move(_answer);
      found->second->hasEnded = true;
      m_waiting.erase(found);
    }
  }

  Platform::Port& m_port;
  Desk& m_desk;
  std::map<Encoding::InstallationProcess, std::unique_ptr<Ipc::ChannelLink>> m_links;
  std::vector<std::pair<Ipc::OutgoingCallId, std::shared_ptr<Desk::Asked>>> m_waiting;
};

/// The runtime, or the stand-in where the test has put one. Which, is known only once the process runs.
class RuntimeOrScreen final : public Platform::Program
{
public:
  using Find = std::function<Desk*(const Platform::Port&, bool&)>;

  RuntimeOrScreen(Platform::Port& _port, Find _find) noexcept
    : m_port(_port),
      m_find(std::move(_find))
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    bool isTestPackage = false;
    Desk* desk = m_find(m_port, isTestPackage);
    if (isTestPackage)
    {
      m_program = std::make_unique<FixtureCore::StandInProgram>(m_port);
    }
    else if (desk != nullptr)
    {
      m_program = std::make_unique<Screen>(m_port, *desk);
    }
    else
    {
      m_program = std::make_unique<RuntimeServiceCore::RuntimeProgram>(m_port);
    }
    return m_program->Start();
  }
  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    return m_program->OnEvent(_event);
  }

private:
  Platform::Port& m_port;
  Find m_find;
  std::unique_ptr<Platform::Program> m_program;
};

// ── The machines ──

enum class At : std::uint8_t
{
  Center,
  Edge,
  Newcomer,
  BackupNode,
  CheckpointNode
};
inline constexpr std::size_t MACHINE_COUNT = 5;
inline constexpr std::array<std::string_view, MACHINE_COUNT> SPOKEN{"center", "edge  ", "new   ", "backup", "check "};

[[nodiscard]] inline Encoding::PeerAddress AddressOf(At _at)
{
  Encoding::PeerAddress address{.ipv6 = {}, .portNumber = static_cast<std::uint16_t>(4100 + 100 * static_cast<unsigned>(_at))};
  address.ipv6[10] = 0xff;
  address.ipv6[11] = 0xff;
  address.ipv6[12] = 10;
  address.ipv6[15] = static_cast<std::uint8_t>(static_cast<unsigned>(_at) + 1);
  return address;
}

class Homes
{
public:
  explicit Homes(std::uint64_t _seed, const FixtureCore::FixtureState& _fixture = Fixture(), const StoreRules& _stores = {})
    : m_fixture(_fixture),
      m_choices(_seed),
      m_simulation(m_choices)
  {
    m_simulation.AddProgram("Launcher",
                            [](Platform::Port& _port) { return std::make_unique<LauncherCore::Launcher>(_port, _port.StartupBytes()); });
    m_simulation.AddProgram("ObjectStore",
                            [_stores](Platform::Port& _port)
                            {
                              return std::make_unique<ObjectStoreCore::ObjectStore>(
                                _port, ObjectStoreCore::HELD_BYTES_MAX, ObjectStoreCore::RewriteRule{}, _stores.history, _stores.days);
                            });
    Add<GateCore::Gate>("Gate");
    Add<BrokerCore::Broker>("Broker");
    Add<PlacementCore::PlacementService>("Placement");
    Add<InstanceCore::InstanceProgram>("Instance");
    m_simulation.AddProgram("RuntimeService",
                            [this](Platform::Port& _port)
                            {
                              return std::make_unique<RuntimeOrScreen>(_port, [this](const Platform::Port& _asking, bool& _outIsStandIn)
                                                                       { return DeskOf(_asking, _outIsStandIn); });
                            });
    m_simulation.AddProgram("Fixture", {});
    for (std::size_t index = 0; index < MACHINE_COUNT; ++index)
    {
      const Platform::UdpAddress address = Platform::Ipv4Address({10, 0, 0, static_cast<std::uint8_t>(index + 1)}, 0);
      m_machines[index] = m_simulation.AddMachine({&address, 1});
      m_simulation.AddInstallation(m_machines[index], HOME);
    }
    WriteFixture(At::Center, _fixture.centerRecords);
    if (!_fixture.edgeRecords.empty())
    {
      WriteFixture(At::Edge, _fixture.edgeRecords);
    }
    for (const At at : {At::Newcomer, At::BackupNode, At::CheckpointNode})
    {
      m_hasScreen[Index(at)] = true;
    }
  }

  void Launch(At _at)
  {
    const std::size_t index = Index(_at);
    std::string arguments = std::format("--installation home --address 10.0.0.{}:{}", index + 1, PortOf(_at));
    // An installation knows one address at which it finds its other devices.
    if (const std::optional<At> peer = m_peers[index])
    {
      arguments += std::format(" --peer 10.0.0.{}:{}", Index(*peer) + 1, PortOf(*peer));
    }
    m_launchers[index] = m_simulation.Launch(m_machines[index], "Launcher", arguments);
  }
  /// From its next start on, that machine finds its other devices at the other one's address.
  void SetPeer(At _at, At _peer)
  {
    m_peers[Index(_at)] = _peer;
  }
  /// From its next start on, that machine is given no address of anybody.
  void ClearPeer(At _at)
  {
    m_peers[Index(_at)].reset();
  }
  /// From its next start on, that machine is at another port, which is another address.
  void SetPort(At _at, std::uint16_t _port)
  {
    m_ports[Index(_at)] = _port;
  }
  /// Which local network that machine is on. All are on one until a test says otherwise.
  void SetLocalNetwork(At _at, std::uint32_t _network)
  {
    m_simulation.SetLocalNetwork(m_machines[Index(_at)], _network);
  }
  [[nodiscard]] std::uint16_t PortOf(At _at) const
  {
    return m_ports[Index(_at)].value_or(AddressOf(_at).portNumber);
  }
  /// Where that machine is from its last start on.
  [[nodiscard]] Encoding::PeerAddress AddressNow(At _at) const
  {
    Encoding::PeerAddress address = AddressOf(_at);
    address.portNumber = PortOf(_at);
    return address;
  }
  void CutPower(At _at)
  {
    m_simulation.CutPower(m_machines[Index(_at)]);
  }
  void Stop(At _at)
  {
    const auto launcher = m_launchers[Index(_at)];
    m_simulation.AskToStop(launcher);
    if (!m_simulation.RunUntil([this, launcher] { return m_simulation.ExitStatus(launcher).has_value(); }, 60 * SECOND))
    {
      Fail("an installation did not stop");
    }
  }
  /// The machine is gone, with everything it held.
  void Lose(At _at)
  {
    m_simulation.CutPower(m_machines[Index(_at)]);
    for (const At other : {At::Center, At::Edge, At::Newcomer, At::BackupNode, At::CheckpointNode})
    {
      if (other != _at)
      {
        m_simulation.CutLink(m_machines[Index(_at)], m_machines[Index(other)]);
      }
    }
  }
  void CutLink(At _one, At _other)
  {
    m_simulation.CutLink(m_machines[Index(_one)], m_machines[Index(_other)]);
  }
  void MendLink(At _one, At _other)
  {
    m_simulation.RestoreLink(m_machines[Index(_one)], m_machines[Index(_other)]);
  }
  /// How many steps the simulation takes in that time: what the machines do while nothing is asked of them.
  [[nodiscard]] std::uint64_t StepsIn(std::uint64_t _nanoseconds)
  {
    std::uint64_t stepCount = 0;
    static_cast<void>(m_simulation.RunUntil(
      [&stepCount]
      {
        ++stepCount;
        return false;
      },
      _nanoseconds));
    return stepCount;
  }
  /// From its next start on, the stand-in for the screen runs there in the runtime's place.
  /// The real runtime runs there from its next start.
  void RemoveScreen(At _at)
  {
    m_hasScreen[Index(_at)] = false;
    m_hasStandIn[Index(_at)] = false;
  }
  void PutScreen(At _at)
  {
    m_hasScreen[Index(_at)] = true;
  }
  /// From its next start on, the test package's stand-in runs there in the runtime's place, and asks what the fixture
  /// tool leaves for it now. The installation is stopped, or was never started.
  void PutStandIn(At _at, FixtureCore::StandInRole _role)
  {
    const bool isNode = _role == FixtureCore::StandInRole::BackupNode || _role == FixtureCore::StandInRole::CheckpointNode;
    const auto script = FixtureCore::MakeStandInScript({.role = _role,
                                                        .seed = FIXTURE_SEED,
                                                        .identity = m_fixture.names.identity,
                                                        .served = isNode ? DeviceKeysOf(At::Center) : Encoding::KeyGroup{},
                                                        .backupAddress = AddressOf(At::BackupNode),
                                                        .checkpointAddress = AddressOf(At::CheckpointNode)});
    Assert::IsTrue(script.has_value());
    OnStoppedStore(_at, [&script](Platform::Port& _port)
                   { Assert::IsTrue(FixtureCore::LeaveStandInScript(_port, *script, 30 * SECOND).has_value()); });
    m_hasStandIn[Index(_at)] = true;
  }
  [[nodiscard]] std::vector<Hash256> ChangeNamesOfStopped(At _at)
  {
    std::vector<Hash256> names;
    OnStoppedStore(_at,
                   [&names](Platform::Port& _port)
                   {
                     const auto read = FixtureCore::ReadChangeNames(_port, 30 * SECOND);
                     Assert::IsTrue(read.has_value());
                     names = *read;
                   });
    return names;
  }
  void Wait(std::uint64_t _nanoseconds)
  {
    static_cast<void>(m_simulation.RunUntil([] { return false; }, _nanoseconds));
  }
  [[nodiscard]] bool RunUntil(const std::function<bool()>& _condition, std::uint64_t _nanosecondsMax)
  {
    return m_simulation.RunUntil(_condition, _nanosecondsMax);
  }

  [[nodiscard]] bool HasSaid(At _at, std::string_view _part) const
  {
    return std::ranges::any_of(m_simulation.ConsoleLines(), [this, _at, _part](const SimulatedPlatform::ConsoleLine& _line)
                               { return _line.machine == m_machines[Index(_at)] && _line.text.contains(_part); });
  }
  void RequireSaid(At _at, std::string_view _part, std::uint64_t _nanosecondsMax)
  {
    if (!m_simulation.RunUntil([&] { return HasSaid(_at, _part); }, _nanosecondsMax))
    {
      Fail(std::format("was not said in time: {}", _part));
    }
  }
  [[noreturn]] void Fail(std::string_view _what) const
  {
    for (const SimulatedPlatform::ConsoleLine& line : m_simulation.ConsoleLines())
    {
      std::string_view spoken = "?     ";
      for (std::size_t index = 0; index < MACHINE_COUNT; ++index)
      {
        spoken = line.machine == m_machines[index] ? SPOKEN[index] : spoken;
      }
      Logger::WriteMessage(
        std::format("{:12.6f} {} {}\n", static_cast<double>(line.timeNanoseconds) / static_cast<double>(SECOND), spoken, line.text)
          .c_str());
    }
    // Not Assert::Fail: the compiler knows that one does not return, and refuses what follows it as unreachable.
    Assert::IsTrue(false, std::wstring(_what.begin(), _what.end()).c_str());
    std::abort();
  }

  // ── What the person asks at a screen ──

  [[nodiscard]] Encoding::OwnerAnswer AskOnce(At _at, const Encoding::BackupRequest& _request)
  {
    return AskDeskOnce(_at, Encoding::OwnerDesk::Backup, *Encoding::WriteBackupRequest(_request));
  }
  /// What the runtime would ask the broker, from the stand-in that sits in its place.
  [[nodiscard]] Encoding::RuntimeToBrokerAnswer AskAsRuntime(At _at, Encoding::RuntimeToBroker _request)
  {
    auto asked = std::make_shared<Desk::Asked>();
    asked->request = std::move(_request);
    m_desks[Index(_at)].asked.push_back(asked);
    if (!m_simulation.RunUntil([&asked] { return asked->hasEnded; }, std::uint64_t{5} * 60 * SECOND))
    {
      Fail("a broker did not answer what the person asked");
    }
    if (!asked->answer)
    {
      Fail("a broker did not answer what it was asked");
    }
    return *asked->answer;
  }
  /// Any desk of the owner's door, by what it is asked as bytes.
  [[nodiscard]] Encoding::OwnerAnswer AskDeskOnce(At _at, Encoding::OwnerDesk _desk, Bytes _body)
  {
    const Encoding::RuntimeToBrokerAnswer answer =
      AskAsRuntime(_at, Encoding::OwnerAsks{*Encoding::WriteOwnerRequest({.desk = _desk, .body = std::move(_body)})});
    if (answer.outcome != PCode::Outcome::Done)
    {
      return {.outcome = answer.outcome, .detail = answer.detail, .body = {}};
    }
    const auto* answered = answer.results ? std::get_if<Encoding::OwnerAnswered>(&*answer.results) : nullptr;
    Assert::IsTrue(answered != nullptr, L"the broker answered the person with something else");
    return Encoding::ReadOwnerAnswer(answered->answer).value_or(Encoding::OwnerAnswer{});
  }
  /// A desk is busy while its broker reads or keeps its list, and a broker that is starting takes nothing yet.
  [[nodiscard]] Encoding::OwnerAnswer Ask(At _at, const Encoding::BackupRequest& _request)
  {
    Encoding::OwnerAnswer answer = AskOnce(_at, _request);
    for (int attempt = 0; attempt < 200 && (answer.outcome == PCode::Outcome::Busy || answer.outcome == PCode::Outcome::Unreachable ||
                                            answer.outcome == PCode::Outcome::TimedOut);
         ++attempt)
    {
      Wait(SECOND / 4);
      answer = AskOnce(_at, _request);
    }
    return answer;
  }
  [[nodiscard]] Encoding::OwnerAnswer AskDesk(At _at, Encoding::OwnerDesk _desk, const Bytes& _body)
  {
    Encoding::OwnerAnswer answer = AskDeskOnce(_at, _desk, _body);
    for (int attempt = 0; attempt < 200 && (answer.outcome == PCode::Outcome::Busy || answer.outcome == PCode::Outcome::Unreachable ||
                                            answer.outcome == PCode::Outcome::TimedOut);
         ++attempt)
    {
      Wait(SECOND / 4);
      answer = AskDeskOnce(_at, _desk, _body);
    }
    return answer;
  }
  template <class Result> [[nodiscard]] Result Done(At _at, const Encoding::BackupRequest& _request)
  {
    const Encoding::OwnerAnswer answer = Ask(_at, _request);
    if (answer.outcome != PCode::Outcome::Done)
    {
      Fail(
        std::format("a broker refused what the person asked: outcome {}, detail {}", static_cast<unsigned>(answer.outcome), answer.detail));
    }
    const auto result = Encoding::ReadBackupResult(answer.body);
    if (!result || !std::holds_alternative<Result>(*result))
    {
      Fail("a broker answered the person with another result");
    }
    return std::get<Result>(*result);
  }

  /// What the person asks about the devices, with a root key in hand (ADR-076).
  template <class Result> [[nodiscard]] Result DoneAtIdentityDesk(At _at, const Encoding::IdentityRequest& _request)
  {
    Encoding::OwnerAnswer answer = AskDesk(_at, Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(_request));
    for (int attempt = 0; attempt < 200 && answer.outcome != PCode::Outcome::Done; ++attempt)
    {
      Wait(SECOND / 4); // its view of the log is not fresh until it has read a node's to the end
      answer = AskDesk(_at, Encoding::OwnerDesk::Identity, *Encoding::WriteIdentityRequest(_request));
    }
    if (answer.outcome != PCode::Outcome::Done)
    {
      Fail(std::format("a broker refused what the person asked about the devices: outcome {}, detail {}",
                       static_cast<unsigned>(answer.outcome), answer.detail));
    }
    const auto result = Encoding::ReadIdentityResult(answer.body);
    if (!result || !std::holds_alternative<Result>(*result))
    {
      Fail("a broker answered the person with another result");
    }
    return std::get<Result>(*result);
  }

  // ── What their stores hold ──

  /// Every entry a machine's store holds, in the order it took them.
  [[nodiscard]] std::vector<Encoding::StoreEntry> EntriesAt(At _at) const
  {
    std::vector<Encoding::StoreEntry> entries;
    for (const Bytes& bytes : StoreRecordsOf(_at))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      if (commit != nullptr)
      {
        entries.insert(entries.end(), commit->entries.begin(), commit->entries.end());
      }
    }
    return entries;
  }

  /// What the fixture tool does with --joined, at a machine that is stopped.
  [[nodiscard]] bool JoinedStepAt(At _at, FixtureCore::JoinedStep _step)
  {
    const auto process = m_simulation.Launch(m_machines[Index(_at)], "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const Bytes installation(HOME.begin(), HOME.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    const DemonstratorComponents& components = Demonstrator();
    const auto done = FixtureCore::RunJoinedStep(port, _step, components.tally, components.caller, 30 * SECOND);
    m_simulation.Crash(process);
    return done.value_or(false);
  }

  /// What the fixture tool does with --identity, at a machine that is stopped. False also where the tool can't.
  [[nodiscard]] bool IdentityStepAt(At _at, FixtureCore::IdentityStep _step)
  {
    bool isDone = false;
    OnStoppedStore(_at, [&isDone, _step](Platform::Port& _port)
                   { isDone = FixtureCore::RunIdentityStep(_port, _step, FIXTURE_SEED, 30 * SECOND).value_or(false); });
    return isDone;
  }

  /// Puts a record at the end of the store of a machine that is stopped.
  void AppendAt(At _at, const Bytes& _record)
  {
    OnStoppedStore(_at, [&_record](Platform::Port& _port)
                   { Assert::IsTrue(FixtureCore::AppendToStore(_port, {&_record, 1}, 30 * SECOND).has_value()); });
  }

  [[nodiscard]] std::vector<Bytes> StoreRecordsOf(At _at) const
  {
    return m_simulation.StoreRecords(m_machines[Index(_at)], HOME, Encoding::OBJECT_STORE_NAME);
  }
  /// The value the broker last had its store keep under that name.
  [[nodiscard]] std::optional<Bytes> KeptAt(At _at, const Hash256& _name) const
  {
    std::optional<Bytes> value;
    for (const Bytes& bytes : StoreRecordsOf(_at))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
      {
        const auto* kept = std::get_if<Encoding::KeptValueEntry>(&entry);
        if (kept != nullptr && kept->service == Encoding::KeepingService::Broker && kept->name == _name)
        {
          value = kept->value;
        }
      }
    }
    return value;
  }
  /// The names of every change a machine's store holds.
  [[nodiscard]] std::set<Hash256> ChangesAt(At _at) const
  {
    std::set<Hash256> changes;
    for (const Bytes& bytes : StoreRecordsOf(_at))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
      {
        if (const auto* held = std::get_if<Encoding::ChangeEntry>(&entry))
        {
          changes.insert(Crypto::HashOf(Crypto::HashKind::Change, held->change));
        }
      }
    }
    return changes;
  }
  /// Every key event and every credential a machine's store holds, as the bytes it holds them in.
  [[nodiscard]] std::set<Bytes> KeyEventsAt(At _at) const
  {
    std::set<Bytes> events;
    for (const Bytes& bytes : StoreRecordsOf(_at))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
      {
        if (const auto* held = std::get_if<Encoding::KeyEventEntry>(&entry))
        {
          events.insert(held->event);
        }
      }
    }
    return events;
  }
  [[nodiscard]] std::set<Bytes> CredentialsAt(At _at) const
  {
    std::set<Bytes> credentials;
    for (const Bytes& bytes : StoreRecordsOf(_at))
    {
      const auto record = Encoding::ReadStoreRecord(bytes);
      const auto* commit = record ? std::get_if<Encoding::StoreCommit>(&*record) : nullptr;
      for (const Encoding::StoreEntry& entry : commit != nullptr ? commit->entries : std::vector<Encoding::StoreEntry>{})
      {
        if (const auto* held = std::get_if<Encoding::CredentialEntry>(&entry))
        {
          credentials.insert(held->credential);
        }
      }
    }
    return credentials;
  }
  /// The lines a machine has said that hold this part.
  [[nodiscard]] std::vector<std::string> LinesOf(At _at, std::string_view _part) const
  {
    std::vector<std::string> lines;
    for (const SimulatedPlatform::ConsoleLine& line : m_simulation.ConsoleLines())
    {
      if (line.machine == m_machines[Index(_at)] && line.text.contains(_part))
      {
        lines.push_back(line.text);
      }
    }
    return lines;
  }
  /// The keys a machine that is no device yet is known by.
  [[nodiscard]] Encoding::KeyGroup MachineKeysOf(At _at) const
  {
    const auto kept = KeptAt(_at, Encoding::KEPT_MACHINE_KEYS);
    const auto keys = kept ? Encoding::ReadMachineKeys(*kept) : std::unexpected(Encoding::EncodingFault{});
    const auto signer = keys ? BrokerCore::MachineSigner::Open(*keys) : nullptr;
    if (signer == nullptr)
    {
      Fail("a machine has no keys of its own");
    }
    return signer->Group();
  }
  /// The keys a device was added with.
  [[nodiscard]] Encoding::KeyGroup DeviceKeysOf(At _at) const
  {
    const auto kept = KeptAt(_at, Encoding::KEPT_DEVICE_KEYS);
    const auto keys = kept ? Encoding::ReadDeviceKeys(*kept) : std::unexpected(Encoding::EncodingFault{});
    const auto signer = keys ? BrokerCore::MachineSigner::Open(
                                 {.sealing = keys->sealing, .signingKeys = keys->deviceKeys, .unwrappingKeys = keys->unwrappingKeys})
                             : nullptr;
    if (signer == nullptr)
    {
      Fail("a device has no keys");
    }
    return signer->Group();
  }

private:
  [[nodiscard]] static std::size_t Index(At _at)
  {
    return static_cast<std::size_t>(_at);
  }
  template <class Service> void Add(std::string_view _name)
  {
    m_simulation.AddProgram(_name, [](Platform::Port& _port) { return std::make_unique<Service>(_port); });
  }
  template <class Use> void OnStoppedStore(At _at, const Use& _use)
  {
    const auto process = m_simulation.Launch(m_machines[Index(_at)], "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const Bytes installation(HOME.begin(), HOME.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    _use(port);
    m_simulation.Crash(process);
  }
  void WriteFixture(At _at, const std::vector<Bytes>& _records)
  {
    const auto process = m_simulation.Launch(m_machines[Index(_at)], "Fixture", "");
    Platform::Port& port = m_simulation.PortOf(process);
    const Bytes installation(HOME.begin(), HOME.end());
    Assert::IsTrue(port.OpenInstallation(installation).has_value());
    Assert::IsTrue(FixtureCore::WriteStore(port, _records, 30 * SECOND).has_value(), L"the fixture must be written");
    m_simulation.Crash(process);
  }
  /// The desk of the machine that process runs on, if the stand-in for the screen is to run there.
  [[nodiscard]] Desk* DeskOf(const Platform::Port& _port, bool& _outIsStandIn)
  {
    for (std::size_t index = 0; index < MACHINE_COUNT; ++index)
    {
      for (const auto process : m_simulation.Running(m_machines[index], "RuntimeService"))
      {
        if (&m_simulation.PortOf(process) == &_port)
        {
          _outIsStandIn = m_hasStandIn[index];
          return m_hasScreen[index] ? &m_desks[index] : nullptr;
        }
      }
    }
    return nullptr;
  }

  const FixtureCore::FixtureState& m_fixture;
  SimulatedPlatform::SeededChoices m_choices;
  SimulatedPlatform::Simulation m_simulation;
  std::array<SimulatedPlatform::MachineNumber, MACHINE_COUNT> m_machines{};
  std::array<SimulatedPlatform::ProcessNumber, MACHINE_COUNT> m_launchers{};
  std::array<std::optional<At>, MACHINE_COUNT> m_peers{At::Edge, At::Center, std::nullopt, std::nullopt, std::nullopt};
  std::array<std::optional<std::uint16_t>, MACHINE_COUNT> m_ports{};
  std::array<bool, MACHINE_COUNT> m_hasScreen{};
  std::array<bool, MACHINE_COUNT> m_hasStandIn{};
  std::array<Desk, MACHINE_COUNT> m_desks;
};

// ── The holder of the root key ──

/// The signature record of the fixture's first root key over a name. THE KEY IS NO SECRET (Tools/FixtureCore/FixtureKeys.h).
[[nodiscard]] inline Bytes RootSignature(const Hash256& _subject)
{
  const Crypto::SigningKey key(FixtureCore::FixtureSecret(FIXTURE_SEED, "root key one"));
  const Crypto::PublicKeyView view = key.PublicKey();
  Encoding::KeyGroup group;
  group.keys.push_back(
    {.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = {view.bytes.begin(), view.bytes.end()}});
  Bytes signature(key.SignatureBytes());
  Assert::IsTrue(key.Sign(_subject, signature));
  Encoding::SignatureRecord record{.subject = _subject, .groups = {}};
  record.groups.push_back(
    {.keyGroup = *Encoding::NameOf(group),
     .signatures = {{.algorithm = static_cast<std::uint32_t>(Crypto::SignatureAlgorithm::Ed25519), .bytes = std::move(signature)}}});
  return *Encoding::WriteSignatureRecord(record);
}

} // namespace Neuron::SystemTests
