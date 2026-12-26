// Tools/SimulatedPlatform/Simulation.h
//
// Machines, installations and processes in one process, for tests (Design/Platform.md, "The platform contract"; ADR-045). Time here
// is simulated and moves from one thing that happens to the next, and what happens is a function of the choices and the
// test alone, so a run that fails is run again exactly as it was.
//
//   SeededChoices choices(seed);
//   Simulation simulation(choices);
//   simulation.AddProgram("Launcher", [](Platform::Port& _port) { return std::make_unique<Launcher>(_port); });
//   const MachineNumber machine = simulation.AddMachine({{Platform::Ipv4Address({10, 0, 0, 1}, 0)}});
//   simulation.AddInstallation(machine, "home");
//   simulation.Launch(machine, "Launcher", "home");
//   simulation.RunFor(1'000'000'000);
//
// Whatever a test asks that makes no sense, such as a machine that does not exist, ends the test's process at once
// (ADR-002): it is a defect in the test.
#pragma once

#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/PortFault.h"
#include "Platform/Program.h"
#include "Platform/UdpAddress.h"
#include "Tools/SimulatedPlatform/Choices.h"
#include "Tools/SimulatedPlatform/Schedule.h"
#include "Tools/SimulatedPlatform/SimulatedChannel.h"
#include "Tools/SimulatedPlatform/SimulatedClock.h"
#include "Tools/SimulatedPlatform/SimulatedNetwork.h"
#include "Tools/SimulatedPlatform/SimulatedPort.h"
#include "Tools/SimulatedPlatform/SimulatedSecurityKey.h"
#include "Tools/SimulatedPlatform/SimulatedStore.h"
#include "Tools/SimulatedPlatform/SimulatedWindow.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Neuron::SimulatedPlatform
{

/// Makes a process's code, as its main would, on the port it is given. One that is empty makes a process that the test
/// drives by hand, through PortOf.
using ProgramMaker = std::function<std::unique_ptr<Platform::Program>(Platform::Port&)>;

/// How long things take, and what a machine has. The defaults are in the range of real ones.
/// R8: a public aggregate, so plain fields.
struct SimulationSettings
{
  DelayRange turn{1'000, 100'000};              // a program's handling of one event; at least a nanosecond
  DelayRange channel{1'000, 50'000};            // a message, a closing, or a handed channel
  DelayRange processStart{500'000, 20'000'000}; // from StartProcess to the process's first turn
  DelayRange processEnd{10'000, 5'000'000};     // from a process's end to its launcher's ProcessEnded
  DelayRange socketSend{1'000, 50'000};         // a datagram, from the port to the platform
  DelayRange consoleLine{1'000, 50'000};
  LinkSettings link = {}; // between any two machines, unless SetLink says otherwise
  StoreSettings store = {};
  WindowSettings window = {};
  DelayRange securityKeyReply{1'000'000, 100'000'000};           // from what came of a question to the process's event
  DelayRange securityKeyGiveUp{1'000'000, 500'000'000};          // from GiveUpSecurityKey to the event
  std::uint64_t regionBytesMax = std::uint64_t{1} << 30u;        // for one process; beyond it the machine has no more
  std::int64_t wallClockNanoseconds = 1'800'000'000'000'000'000; // at the start, on every machine
};

/// What becomes of the lines written on a machine.
enum class ConsoleState : std::uint8_t
{
  Working,
  Stalled, // it takes nothing for now, as a Windows console does while text in it is selected
  Gone
};

/// R8: a public aggregate, so plain fields.
struct ConsoleLine
{
  std::uint64_t timeNanoseconds;
  MachineNumber machine;
  ProcessNumber process;
  std::string text;
};

/// One installation of a machine: the stores that outlive its processes.
/// R8: a public aggregate, so plain fields.
struct SimulatedInstallation
{
  std::map<std::string, SimulatedStoreContents> stores;
  std::weak_ptr<SimulatedChannel> door; // its first end is inside; the last one that was opened, whatever became of it
};

class Simulation
{
public:
  explicit Simulation(Choices& _choices, const SimulationSettings& _settings = {}) noexcept;
  ~Simulation();

  Simulation(const Simulation&) = delete;
  Simulation& operator=(const Simulation&) = delete;
  Simulation(Simulation&&) = delete;
  Simulation& operator=(Simulation&&) = delete;

  // ── What there is ──

  /// A program every machine has, under a name StartProcess takes.
  void AddProgram(std::string_view _name, ProgramMaker _maker) noexcept;

  /// A machine with these addresses, none of which another has. Their port numbers mean nothing.
  [[nodiscard]] MachineNumber AddMachine(std::span<const Platform::UdpAddress> _addresses) noexcept;

  /// An installation, by the bytes OpenInstallation is to be given for it, with no stores yet.
  void AddInstallation(MachineNumber _machine, std::string_view _installation) noexcept;

  // ── Processes ──

  /// Starts a program as a person does: confined to nothing, with these start-up bytes.
  ProcessNumber Launch(MachineNumber _machine, std::string_view _program, std::string_view _startupBytes) noexcept;

  /// The port of a process, which stays as long as the simulation. A process that has ended has one that does nothing.
  [[nodiscard]] Platform::Port& PortOf(ProcessNumber _process) noexcept;

  /// The processes of this program that run on a machine, in the order they were started.
  [[nodiscard]] std::vector<ProcessNumber> Running(MachineNumber _machine, std::string_view _program) const noexcept;

  /// The status a process ended with, or nothing while it runs.
  [[nodiscard]] std::optional<std::uint32_t> ExitStatus(ProcessNumber _process) const noexcept;

  /// The place a process was started in, or 0 (Platform/ProcessStart.h).
  [[nodiscard]] std::uint32_t PlaceOf(ProcessNumber _process) const noexcept;

  // ── What goes wrong ──

  /// Ends a process at once, as a fault in it does, and with it every process it started. Between turns only: a program
  /// ends itself by what it returns.
  void Crash(ProcessNumber _process, std::uint32_t _exitStatus = STOPPED_EXIT_STATUS) noexcept;

  /// Ends every process of a machine at once. Its stores stay, as far as they were durable and perhaps further.
  void CutPower(MachineNumber _machine) noexcept;

  /// Asks a process a person started to stop, as closing its console does.
  void AskToStop(ProcessNumber _process) noexcept;

  void SetLink(MachineNumber _from, MachineNumber _to, const LinkSettings& _link) noexcept;
  [[nodiscard]] LinkSettings Link(MachineNumber _from, MachineNumber _to) const noexcept;
  /// Which local network a machine is on, for Port::SendToLocalNetwork. All are on network 0 until told otherwise.
  void SetLocalNetwork(MachineNumber _machine, std::uint32_t _network) noexcept;

  /// Cuts or restores the link between two machines both ways, and leaves its other settings.
  void CutLink(MachineNumber _one, MachineNumber _other) noexcept;
  void RestoreLink(MachineNumber _one, MachineNumber _other) noexcept;

  /// A datagram from anywhere to a machine's address, whatever a port would refuse to send.
  void InjectDatagram(const Platform::UdpAddress& _from, const Platform::UdpAddress& _to, std::span<const std::uint8_t> _bytes) noexcept;

  void SetWallClock(MachineNumber _machine, std::int64_t _nanoseconds) noexcept;

  /// Makes a machine's clocks, both of them, run fast by this many parts in a million, or slow if it is negative.
  void SetClockRateError(MachineNumber _machine, std::int32_t _perMillion) noexcept;

  /// Makes the next write or flush of a store fail with this, or its opening if that comes first.
  void FailStore(MachineNumber _machine, std::string_view _installation, std::string_view _store, Platform::PortFault _fault) noexcept;

  void SetConsole(MachineNumber _machine, ConsoleState _state) noexcept;

  // ── The person at a window ──

  /// The window a process has open, or none. What a test does with it is what a person does there.
  [[nodiscard]] SimulatedWindow* WindowOf(ProcessNumber _process) noexcept;

  // ── The person at a security key ──

  /// What a process has asked a security key, or none. It is gone once the process has heard what came of it.
  [[nodiscard]] const AskedSecurityKey* SecurityKeyQuestionOf(ProcessNumber _process) noexcept;

  /// Ends the question a process has asked, unless something ended it already.
  void ReplySecurityKey(ProcessNumber _process, SecurityKeyReply _reply) noexcept;

  // ── Running ──

  /// The simulation's own time, which no process sees.
  [[nodiscard]] std::uint64_t NowNanoseconds() const noexcept;

  /// Does the one thing that happens next: something arrives somewhere, or a program has one turn. False, and nothing
  /// done, if nothing ever will. A crash between two steps is a crash at any point the simulation knows, so a test that
  /// crashes after each step in turn has tried them all for its seed.
  bool Step() noexcept;

  /// Runs for this long.
  void RunFor(std::uint64_t _nanoseconds) noexcept;

  /// Runs until the condition holds, which is asked before each step, or for this long. Says whether it held.
  [[nodiscard]] bool RunUntil(const std::function<bool()>& _condition, std::uint64_t _nanosecondsMax);

  // ── What happened ──

  /// A number that two runs share if every process had the same turns at the same times with the same events.
  [[nodiscard]] std::uint64_t Fingerprint() const noexcept;

  /// Every line written on any machine, in the order it was.
  [[nodiscard]] const std::vector<ConsoleLine>& ConsoleLines() const noexcept;

  /// Damages a record a store holds, by its number from 0, as a failing disk might. If it was durable the store does not
  /// open again; if it was not, it ends the store as a crash would. Read back, it is refused.
  void DamageRecord(MachineNumber _machine, std::string_view _installation, std::string_view _store, std::uint64_t _record) noexcept;

  /// The records a store holds now, durable or not.
  [[nodiscard]] std::vector<std::vector<std::uint8_t>> StoreRecords(MachineNumber _machine, std::string_view _installation,
                                                                    std::string_view _store) const noexcept;

private:
  // A process's port carries out its rows with what is here.
  friend class SimulatedPort;

  struct Machine
  {
    SimulatedClock clock;
    ConsoleState console = ConsoleState::Working;
    std::map<std::string, SimulatedInstallation> installations;
  };

  [[nodiscard]] Machine& MachineOf(MachineNumber _machine) noexcept;
  [[nodiscard]] SimulatedPort& ProcessOf(ProcessNumber _process) const noexcept;
  /// A process of this program, or none if there is no such program. Its first turn comes later.
  [[nodiscard]] SimulatedPort* Create(MachineNumber _machine, std::string_view _program) noexcept;
  void End(SimulatedPort& _process, std::uint32_t _exitStatus, bool _byItself) noexcept;
  [[nodiscard]] std::uint64_t NextNanoseconds() const noexcept;
  void TakeTurn(SimulatedPort& _process) noexcept;
  void Record(const SimulatedPort& _process, const std::optional<Platform::Event>& _event) noexcept;
  void Fold(std::uint64_t _value) noexcept;
  template <std::size_t... Kinds> void FoldEvent(const Platform::Event& _event, std::index_sequence<Kinds...> _kinds) noexcept;
  template <typename T> void FoldKind(const T* _said) noexcept;

  Choices& m_choices;
  SimulationSettings m_settings;
  Schedule m_schedule;
  SimulatedNetwork m_network;
  SeededNumbers m_starts; // what each process's clock and random bytes begin with
  std::map<std::string, ProgramMaker, std::less<>> m_programs;
  std::vector<std::unique_ptr<Machine>> m_machines;
  std::vector<std::unique_ptr<SimulatedPort>> m_processes;
  SimulatedPort* m_current = nullptr; // whose turn it is
  std::vector<ConsoleLine> m_consoleLines;
  std::uint64_t m_fingerprint = 0;
};

} // namespace Neuron::SimulatedPlatform
