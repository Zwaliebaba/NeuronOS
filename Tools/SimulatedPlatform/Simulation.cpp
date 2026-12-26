// Tools/SimulatedPlatform/Simulation.cpp
#include "pch.h"

#include "Tools/SimulatedPlatform/Simulation.h"

#include <algorithm>
#include <cstdlib>
#include <utility>
#include <variant>

namespace Neuron::SimulatedPlatform
{

namespace
{

/// Ends the test's process over a defect in the test, where it can be seen.
void Require(bool _condition) noexcept
{
  if (!_condition)
    std::abort();
}

/// What an event says about itself, as numbers for the fingerprint.
template <typename T> std::uint64_t NumberOf(T _value) noexcept
{
  return static_cast<std::uint64_t>(_value);
}

} // namespace

Simulation::Simulation(Choices& _choices, const SimulationSettings& _settings) noexcept
  : m_choices(_choices),
    m_settings(_settings),
    m_schedule(_choices),
    m_network(m_schedule, _settings.socketSend, _settings.link),
    m_starts(_choices.Seed())
{
}

Simulation::~Simulation()
{
  // Programs go first, while the ports they hold are there, and find them ended: the run is over, so nothing they do
  // on their way out happens, and no more is decided.
  for (const auto& process : m_processes)
    process->m_exitStatus = STOPPED_EXIT_STATUS;
  for (const auto& process : m_processes)
    process->m_program.reset();
}

// ── What there is ──

void Simulation::AddProgram(std::string_view _name, ProgramMaker _maker) noexcept
{
  m_programs.insert_or_assign(std::string(_name), std::move(_maker));
}

MachineNumber Simulation::AddMachine(std::span<const Platform::UdpAddress> _addresses) noexcept
{
  const MachineNumber machine{static_cast<std::uint32_t>(m_machines.size())};
  Require(m_network.AddMachine(machine, _addresses));
  m_machines.push_back(std::make_unique<Machine>(SimulatedClock(m_settings.wallClockNanoseconds)));
  return machine;
}

void Simulation::AddInstallation(MachineNumber _machine, std::string_view _installation) noexcept
{
  Require(!_installation.empty() && MachineOf(_machine).installations.try_emplace(std::string(_installation)).second);
}

Simulation::Machine& Simulation::MachineOf(MachineNumber _machine) noexcept
{
  const auto index = static_cast<std::size_t>(_machine);
  Require(index < m_machines.size());
  return *m_machines[index];
}

SimulatedPort& Simulation::ProcessOf(ProcessNumber _process) const noexcept
{
  const auto index = static_cast<std::size_t>(_process);
  Require(index < m_processes.size());
  return *m_processes[index];
}

// ── Processes ──

SimulatedPort* Simulation::Create(MachineNumber _machine, std::string_view _program) noexcept
{
  const auto program = m_programs.find(_program);
  if (program == m_programs.end())
    return nullptr;
  const ProcessNumber number{static_cast<std::uint32_t>(m_processes.size())};
  SimulatedPort& process = *m_processes.emplace_back(std::make_unique<SimulatedPort>(*this, number, _machine, _program));
  process.m_byHand = !program->second;
  process.m_readyNanoseconds = m_schedule.Later(m_settings.processStart);
  return &process;
}

ProcessNumber Simulation::Launch(MachineNumber _machine, std::string_view _program, std::string_view _startupBytes) noexcept
{
  Require(static_cast<std::size_t>(_machine) < m_machines.size() && _startupBytes.size() <= Platform::STARTUP_BYTES_MAX);
  SimulatedPort* const process = Create(_machine, _program);
  Require(process != nullptr);
  process->m_startupBytes.assign(_startupBytes.begin(), _startupBytes.end());
  return process->m_number;
}

Platform::Port& Simulation::PortOf(ProcessNumber _process) noexcept
{
  return ProcessOf(_process);
}

std::vector<ProcessNumber> Simulation::Running(MachineNumber _machine, std::string_view _program) const noexcept
{
  std::vector<ProcessNumber> running;
  for (const auto& process : m_processes)
    if (process->m_machine == _machine && process->m_programName == _program && !process->m_exitStatus)
      running.push_back(process->m_number);
  return running;
}

std::uint32_t Simulation::PlaceOf(ProcessNumber _process) const noexcept
{
  return ProcessOf(_process).m_place;
}

std::optional<std::uint32_t> Simulation::ExitStatus(ProcessNumber _process) const noexcept
{
  return ProcessOf(_process).m_exitStatus;
}

void Simulation::End(SimulatedPort& _process, std::uint32_t _exitStatus, bool _byItself) noexcept
{
  if (_process.m_exitStatus)
    return;
  _process.m_exitStatus = _exitStatus;
  // A process a launcher started ends with it, and no one is left to be told.
  for (const auto& [number, child] : _process.m_children)
    End(*child, STOPPED_EXIT_STATUS, false);
  _process.LetGo(_byItself);

  SimulatedPort* const launcher = _process.m_launcher;
  if (launcher == nullptr || launcher->m_exitStatus)
    return;
  m_schedule.At(m_schedule.Later(m_settings.processEnd),
                [launcher, id = _process.m_idAtLauncher, _exitStatus]() noexcept
                {
                  launcher->Arrive(
                    [launcher, id, _exitStatus]() noexcept -> std::optional<Platform::Event>
                    {
                      launcher->m_children.erase(static_cast<std::uint32_t>(id));
                      return Platform::ProcessEnded{id, _exitStatus};
                    });
                });
}

// ── What goes wrong ──

void Simulation::Crash(ProcessNumber _process, std::uint32_t _exitStatus) noexcept
{
  Require(m_current == nullptr);
  End(ProcessOf(_process), _exitStatus, false);
}

void Simulation::CutPower(MachineNumber _machine) noexcept
{
  Require(m_current == nullptr);
  // A launcher was made before what it started, and takes that with it, so none of them is told of another's end.
  for (const auto& process : m_processes)
    if (process->m_machine == _machine)
      End(*process, STOPPED_EXIT_STATUS, false);
}

void Simulation::AskToStop(ProcessNumber _process) noexcept
{
  SimulatedPort& process = ProcessOf(_process);
  Require(!process.m_confined);
  process.Arrive([]() noexcept -> std::optional<Platform::Event> { return Platform::StopAsked{}; });
}

void Simulation::SetLink(MachineNumber _from, MachineNumber _to, const LinkSettings& _link) noexcept
{
  m_network.SetLink(_from, _to, _link);
}

void Simulation::SetLocalNetwork(MachineNumber _machine, std::uint32_t _network) noexcept
{
  m_network.SetLocalNetwork(_machine, _network);
}

LinkSettings Simulation::Link(MachineNumber _from, MachineNumber _to) const noexcept
{
  return m_network.Link(_from, _to);
}

void Simulation::CutLink(MachineNumber _one, MachineNumber _other) noexcept
{
  for (const auto& [from, to] : {std::pair{_one, _other}, std::pair{_other, _one}})
  {
    LinkSettings link = Link(from, to);
    link.cut = true;
    SetLink(from, to, link);
  }
}

void Simulation::RestoreLink(MachineNumber _one, MachineNumber _other) noexcept
{
  for (const auto& [from, to] : {std::pair{_one, _other}, std::pair{_other, _one}})
  {
    LinkSettings link = Link(from, to);
    link.cut = false;
    SetLink(from, to, link);
  }
}

void Simulation::InjectDatagram(const Platform::UdpAddress& _from, const Platform::UdpAddress& _to,
                                std::span<const std::uint8_t> _bytes) noexcept
{
  m_network.Inject(_from, _to, _bytes);
}

void Simulation::SetWallClock(MachineNumber _machine, std::int64_t _nanoseconds) noexcept
{
  MachineOf(_machine).clock.SetWallClock(NowNanoseconds(), _nanoseconds);
}

void Simulation::SetClockRateError(MachineNumber _machine, std::int32_t _perMillion) noexcept
{
  MachineOf(_machine).clock.SetRateError(NowNanoseconds(), _perMillion);
}

void Simulation::FailStore(MachineNumber _machine, std::string_view _installation, std::string_view _store,
                           Platform::PortFault _fault) noexcept
{
  auto& installations = MachineOf(_machine).installations;
  const auto installation = installations.find(std::string(_installation));
  Require(installation != installations.end());
  installation->second.stores[std::string(_store)].nextFault = _fault;
}

SimulatedWindow* Simulation::WindowOf(ProcessNumber _process) noexcept
{
  return ProcessOf(_process).m_window.get();
}

const AskedSecurityKey* Simulation::SecurityKeyQuestionOf(ProcessNumber _process) noexcept
{
  const auto& asked = ProcessOf(_process).m_securityKey;
  return asked ? &*asked : nullptr;
}

void Simulation::ReplySecurityKey(ProcessNumber _process, SecurityKeyReply _reply) noexcept
{
  SimulatedPort& process = ProcessOf(_process);
  Require(process.m_securityKey.has_value());
  process.ReplySecurityKey(std::move(_reply), m_settings.securityKeyReply);
}

void Simulation::DamageRecord(MachineNumber _machine, std::string_view _installation, std::string_view _store,
                              std::uint64_t _record) noexcept
{
  auto& installations = MachineOf(_machine).installations;
  const auto installation = installations.find(std::string(_installation));
  Require(installation != installations.end());
  const auto store = installation->second.stores.find(std::string(_store));
  Require(store != installation->second.stores.end() && _record < store->second.records.size());
  store->second.damaged.insert(_record);
}

void Simulation::SetConsole(MachineNumber _machine, ConsoleState _state) noexcept
{
  MachineOf(_machine).console = _state;
  for (const auto& process : m_processes)
  {
    if (process->m_machine != _machine || process->m_exitStatus)
      continue;
    if (_state == ConsoleState::Gone)
    {
      process->m_consoleLines.clear();
      process->m_consoleBytes = 0;
    }
    process->WriteNextLine();
  }
}

// ── Running ──

std::uint64_t Simulation::NowNanoseconds() const noexcept
{
  return m_schedule.NowNanoseconds();
}

std::uint64_t Simulation::NextNanoseconds() const noexcept
{
  std::uint64_t next = m_schedule.NextNanoseconds();
  for (const auto& process : m_processes)
    next = std::min(next, process->TurnNanoseconds());
  return next;
}

bool Simulation::Step() noexcept
{
  Require(m_current == nullptr);
  const std::uint64_t next = NextNanoseconds();
  if (next == NEVER)
    return false;
  // Everything that happens at the earliest time is a candidate, and which of it is first is a choice.
  const std::size_t dueCount = m_schedule.CountAt(next);
  std::vector<SimulatedPort*> ready;
  for (const auto& process : m_processes)
    if (process->TurnNanoseconds() == next)
      ready.push_back(process.get());
  m_schedule.AdvanceTo(next);
  const auto chosen = static_cast<std::size_t>(m_choices.Pick(dueCount + ready.size()));
  if (chosen < dueCount)
    m_schedule.Run(chosen);
  else
    TakeTurn(*ready[chosen - dueCount]);
  return true;
}

void Simulation::TakeTurn(SimulatedPort& _process) noexcept
{
  std::optional<Platform::Event> event;
  if (_process.m_byHand || _process.m_started)
  {
    event = _process.TakeEvent();
    if (!event)
      return; // all that had arrived was about something that is gone
  }
  Record(_process, event);
  if (_process.m_byHand)
  {
    _process.m_handEvent = *event;
    _process.m_waiting = false;
    return;
  }

  m_current = &_process;
  if (!_process.m_started)
  {
    _process.m_started = true;
    _process.m_program = m_programs.find(_process.m_programName)->second(_process);
    Require(_process.m_program != nullptr);
  }
  const Platform::NextTurn next = event ? _process.m_program->OnEvent(*event) : _process.m_program->Start();
  m_current = nullptr;
  if (next.exitStatus)
  {
    End(_process, *next.exitStatus, true);
    return;
  }
  _process.BeginWait(next.deadlineNanoseconds);
  _process.m_readyNanoseconds = m_schedule.Later(m_settings.turn, _process.m_readyNanoseconds);
}

void Simulation::RunFor(std::uint64_t _nanoseconds) noexcept
{
  const std::uint64_t end = NowNanoseconds() + _nanoseconds;
  while (NextNanoseconds() <= end)
    Step();
  m_schedule.AdvanceTo(end);
}

bool Simulation::RunUntil(const std::function<bool()>& _condition, std::uint64_t _nanosecondsMax)
{
  const std::uint64_t end = NowNanoseconds() + _nanosecondsMax;
  while (!_condition())
  {
    if (NextNanoseconds() > end)
    {
      m_schedule.AdvanceTo(end);
      return _condition();
    }
    Step();
  }
  return true;
}

// ── What happened ──

void Simulation::Fold(std::uint64_t _value) noexcept
{
  m_fingerprint = SeededNumbers(m_fingerprint ^ _value).Next();
}

void Simulation::Record(const SimulatedPort& _process, const std::optional<Platform::Event>& _event) noexcept
{
  Fold(NowNanoseconds());
  Fold(NumberOf(_process.m_number));
  if (!_event)
    return;
  Fold(_event->index());
  FoldEvent(*_event, std::make_index_sequence<std::variant_size_v<Platform::Event>>{});
}

template <std::size_t... Kinds> void Simulation::FoldEvent(const Platform::Event& _event, std::index_sequence<Kinds...> /*_kinds*/) noexcept
{
  (FoldKind(std::get_if<Kinds>(&_event)), ...);
}

template <typename T> void Simulation::FoldKind(const T* _said) noexcept
{
  if (_said == nullptr)
    return; // it is an event of another kind
  if constexpr (requires { _said->channel; })
    Fold(NumberOf(_said->channel));
  if constexpr (requires { _said->socket; })
    Fold(NumberOf(_said->socket));
  if constexpr (requires { _said->store; })
    Fold(NumberOf(_said->store));
  if constexpr (requires { _said->place; })
    Fold(NumberOf(_said->place));
  if constexpr (requires { _said->fault; })
    Fold(NumberOf(_said->fault));
  if constexpr (requires { _said->recordCount; })
    Fold(_said->recordCount);
  if constexpr (requires { _said->outcome; })
    Fold(NumberOf(_said->outcome));
  if constexpr (requires { _said->exitStatus; })
    Fold(_said->exitStatus);
  if constexpr (requires { _said->window; })
    Fold(NumberOf(_said->window));
  if constexpr (requires { _said->widthPixels; })
  {
    Fold(_said->widthPixels);
    Fold(_said->heightPixels);
  }
  if constexpr (requires { _said->key; })
  {
    Fold(NumberOf(_said->key));
    Fold(_said->isDown ? 1u : 0u);
  }
  if constexpr (requires { _said->character; })
    Fold(_said->character);
  if constexpr (requires { _said->action; })
    Fold(NumberOf(_said->action));
  if constexpr (requires { _said->x; })
  {
    Fold(static_cast<std::uint32_t>(_said->x));
    Fold(static_cast<std::uint32_t>(_said->y));
  }
  if constexpr (requires { _said->bytes; })
  {
    Fold(_said->bytes.size());
    for (const std::uint8_t byte : _said->bytes)
      Fold(byte);
  }
}

std::uint64_t Simulation::Fingerprint() const noexcept
{
  return m_fingerprint;
}

const std::vector<ConsoleLine>& Simulation::ConsoleLines() const noexcept
{
  return m_consoleLines;
}

std::vector<std::vector<std::uint8_t>> Simulation::StoreRecords(MachineNumber _machine, std::string_view _installation,
                                                                std::string_view _store) const noexcept
{
  const auto index = static_cast<std::size_t>(_machine);
  Require(index < m_machines.size());
  const auto& installations = m_machines[index]->installations;
  const auto installation = installations.find(std::string(_installation));
  Require(installation != installations.end());
  const auto store = installation->second.stores.find(std::string(_store));
  return store == installation->second.stores.end() ? std::vector<std::vector<std::uint8_t>>{} : store->second.records;
}

} // namespace Neuron::SimulatedPlatform
