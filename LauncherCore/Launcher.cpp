// LauncherCore/Launcher.cpp
#include "pch.h"
#include "LauncherCore/Launcher.h"
#include "Encoding/SecurityKeyRecords.h"

#include <algorithm>
#include <string>
#include <utility>
#include <variant>

namespace Neuron::LauncherCore
{

namespace
{

/// What the launcher takes from the runtime at once. It answers each call in the turn it arrives in, so this only
/// bounds what a runtime that has been taken over can make it hold.
constexpr std::uint32_t RUNTIME_CALL_COUNT_MAX = 64;
constexpr Ipc::Window RUNTIME_WINDOW{.callCountMax = RUNTIME_CALL_COUNT_MAX,
                                     .callBytesMax = RUNTIME_CALL_COUNT_MAX * Encoding::LAUNCHER_CALL_BYTES,
                                     .answerBytesMax = RUNTIME_CALL_COUNT_MAX * Encoding::LAUNCHER_ANSWER_BYTES};
/// The broker asks for one process at a time.
constexpr Ipc::Window BROKER_WINDOW{
  .callCountMax = 1, .callBytesMax = Encoding::LAUNCHER_CALL_BYTES, .answerBytesMax = Encoding::LAUNCHER_ANSWER_BYTES};
/// Nobody else may call the launcher.
constexpr Ipc::Window NO_CALLS{};

[[nodiscard]] Ipc::Window WindowFor(InstallationProcess _service) noexcept
{
  if (_service == InstallationProcess::RuntimeService)
  {
    return RUNTIME_WINDOW;
  }
  return _service == InstallationProcess::Broker ? BROKER_WINDOW : NO_CALLS;
}

/// Whose call this is to make: the broker's if it is about a security key, and otherwise the runtime's.
[[nodiscard]] InstallationProcess CallerOf(const Encoding::LauncherCall& _call) noexcept
{
  return std::holds_alternative<Encoding::AskSecurityKeyProcess>(_call) ? InstallationProcess::Broker : InstallationProcess::RuntimeService;
}

[[nodiscard]] std::string_view NameOf(Platform::PortFault _fault) noexcept
{
  switch (_fault)
  {
  case Platform::PortFault::Full:
    return "no room for now";
  case Platform::PortFault::Closed:
    return "the other end is gone";
  case Platform::PortFault::Invalid:
    return "there is no such thing, or it is not usable";
  case Platform::PortFault::Denied:
    return "it is not allowed";
  case Platform::PortFault::Exhausted:
    return "the machine has no more room for it";
  case Platform::PortFault::Damaged:
    return "what was stored is damaged";
  case Platform::PortFault::Failed:
    break;
  }
  return "the platform failed";
}

} // namespace

Launcher::Launcher(Platform::Port& _port, std::span<const std::uint8_t> _commandLine, const InstallationPlan& _plan) noexcept
  : m_port(_port),
    m_commandLine(_commandLine),
    m_plan(_plan)
{
}

Launcher::~Launcher() = default;

Platform::NextTurn Launcher::Start() noexcept
{
  auto options = ReadLauncherOptions({reinterpret_cast<const char*>(m_commandLine.data()), m_commandLine.size()});
  if (!options)
  {
    Say({options.error(), "."});
    return {.exitStatus = EXIT_NOT_UNDERSTOOD};
  }
  m_options = std::move(*options);

  const std::string& installation = m_options.installation;
  const auto opened = m_port.OpenInstallation({reinterpret_cast<const std::uint8_t*>(installation.data()), installation.size()});
  if (!opened)
  {
    Say({"the installation can't be opened: ", NameOf(opened.error()), "."});
    return {.exitStatus = EXIT_NOT_STARTED};
  }
  // The first time, someone is there to read what is wrong. What was started ends with the launcher.
  if (!StartAll())
  {
    return {.exitStatus = EXIT_NOT_STARTED};
  }
  Say({"the installation is running."});
  return EndTurn();
}

Platform::NextTurn Launcher::OnEvent(const Platform::Event& _event) noexcept
{
  for (Service& service : m_services)
  {
    if (service.link)
    {
      service.link->Handle(_event);
    }
  }
  if (const auto* ended = std::get_if<Platform::ProcessEnded>(&_event))
  {
    OnProcessEnded(*ended);
  }
  else if (std::holds_alternative<Platform::StopAsked>(_event))
  {
    BeginStop();
  }
  else if (std::holds_alternative<Platform::ConsoleWritable>(_event) && m_lostLineCount != 0)
  {
    const std::uint64_t lostLineCount = std::exchange(m_lostLineCount, 0);
    Say({std::to_string(lostLineCount), " lines were lost while the console was full."});
  }
  return EndTurn();
}

Platform::NextTurn Launcher::EndTurn() noexcept
{
  if (m_exitStatus)
  {
    return {.exitStatus = m_exitStatus};
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  if (m_phase == Phase::Restarting && NothingRuns() && m_restartAtNanoseconds <= now)
  {
    m_phase = Phase::Running;
    if (StartAll())
    {
      Say({"the installation is running again."});
    }
    else
    {
      RestartAll(m_allDelay.AfterRunning(0));
    }
  }
  for (std::size_t index = 0; index < SERVICE_COUNT; ++index)
  {
    if (m_phase == Phase::Running && m_services[index].replaceAtNanoseconds.value_or(Platform::WAIT_FOREVER) <= now)
    {
      ReplaceAlone(index);
    }
  }
  EndOverdue(now);
  do
  {
    ReportEndedInstances();
    if (m_phase == Phase::Stopping && !m_exitStatus)
    {
      GoOnStopping();
    }
  } while (TakeCallEvents());
  if (m_exitStatus)
  {
    return {.exitStatus = m_exitStatus};
  }

  Platform::NextTurn next;
  for (Service& service : m_services)
  {
    if (service.link)
    {
      service.link->SendWaiting();
      next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, service.link->Calls().NextDeadlineNanoseconds());
    }
    next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, service.replaceAtNanoseconds.value_or(Platform::WAIT_FOREVER));
  }
  for (const auto& [process, instance] : m_instances)
  {
    next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, instance.endAtNanoseconds);
  }
  if (m_phase == Phase::Restarting && NothingRuns())
  {
    next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, m_restartAtNanoseconds);
  }
  if (m_phase == Phase::Stopping)
  {
    next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, m_stopDeadlineNanoseconds);
  }
  return next;
}

// ── Starting ──

std::expected<void, Platform::PortFault> Launcher::StartAll() noexcept
{
  // Every channel is made before any process, because a process gets its channels only as it starts.
  Channels made;
  std::array<Channels, SERVICE_COUNT> handed;
  std::array<Platform::ChannelId, SERVICE_COUNT> launcherEnds{};
  const auto makePair = [&]() noexcept -> std::expected<Platform::ChannelPair, Platform::PortFault>
  {
    const auto pair = m_port.CreateChannelPair();
    if (pair)
    {
      made.push_back(pair->first);
      made.push_back(pair->second);
    }
    else
    {
      Say({"a channel could not be made: ", NameOf(pair.error()), "."});
      CloseAll(made);
    }
    return pair;
  };
  for (std::size_t index = 0; index < SERVICE_COUNT; ++index)
  {
    if (!IsThere(m_plan.services[index].service))
    {
      continue;
    }
    const auto pair = makePair();
    if (!pair)
    {
      return std::unexpected(pair.error());
    }
    launcherEnds[index] = pair->first;
    handed[index].push_back(pair->second);
  }
  for (const PlannedChannel& channel : SERVICE_CHANNELS)
  {
    if (!IsThere(channel.first) || !IsThere(channel.second))
    {
      continue;
    }
    const auto pair = makePair();
    if (!pair)
    {
      return std::unexpected(pair.error());
    }
    handed[IndexOf(channel.first)].push_back(pair->first);
    handed[IndexOf(channel.second)].push_back(pair->second);
  }

  for (std::size_t index = 0; index < SERVICE_COUNT; ++index)
  {
    if (!IsThere(m_plan.services[index].service))
    {
      continue;
    }
    if (const auto started = StartService(index, launcherEnds[index], handed[index]); !started)
    {
      // Closing an end that a process was handed does nothing: it is that process's now.
      CloseAll(made);
      return started;
    }
  }
  m_allStartedNanoseconds = m_port.MonotonicNanoseconds();
  return {};
}

std::expected<void, Platform::PortFault> Launcher::StartService(std::size_t _index, Platform::ChannelId _launcherEnd,
                                                                std::span<const Platform::ChannelId> _handed) noexcept
{
  const ServicePlan& plan = m_plan.services[_index];
  Encoding::ServiceStart start{.service = plan.service, .channels = {InstallationProcess::Launcher}, .ownAddress = {}, .peerAddress = {}};
  for (const PlannedChannel& channel : SERVICE_CHANNELS)
  {
    if (const InstallationProcess other = OtherEnd(channel, plan.service); other != InstallationProcess::Launcher && IsThere(other))
    {
      start.channels.push_back(other);
    }
  }
  if (plan.service == InstallationProcess::Gate)
  {
    start.ownAddress = m_options.ownAddress;
  }
  if (plan.service == InstallationProcess::Broker)
  {
    start.peerAddress = m_options.peerAddress;
  }

  const auto bytes = Encoding::WriteServiceStart(start);
  const auto process =
    !bytes ? std::unexpected(Platform::PortFault::Invalid)
           : m_port.StartProcess({.program = plan.program, .channels = _handed, .startupBytes = *bytes, .grants = plan.grants});
  if (!process)
  {
    Say({plan.spokenName, " could not be started: ", NameOf(process.error()), "."});
    return std::unexpected(process.error());
  }
  Service& service = m_services[_index];
  service.process = *process;
  service.link = std::make_unique<Ipc::ChannelLink>(m_port, _launcherEnd, WindowFor(plan.service));
  service.startedNanoseconds = m_port.MonotonicNanoseconds();
  service.replaceAtNanoseconds.reset();
  return {};
}

void Launcher::ReplaceAlone(std::size_t _index) noexcept
{
  const ServicePlan& plan = m_plan.services[_index];
  Service& service = m_services[_index];
  service.replaceAtNanoseconds.reset();

  struct NewEnd
  {
    std::size_t neighbor;
    Platform::ChannelId channel;
  };
  std::vector<NewEnd> newEnds;
  Channels made;
  Channels handed;
  auto pair = m_port.CreateChannelPair();
  const Platform::ChannelId launcherEnd = pair ? pair->first : Platform::ChannelId{};
  if (pair)
  {
    made = {pair->first, pair->second};
    handed.push_back(pair->second);
  }
  for (const PlannedChannel& channel : SERVICE_CHANNELS)
  {
    const InstallationProcess other = OtherEnd(channel, plan.service);
    if (other == InstallationProcess::Launcher || !IsThere(other) || !pair)
    {
      continue;
    }
    pair = m_port.CreateChannelPair();
    if (pair)
    {
      made.insert(made.end(), {pair->first, pair->second});
      handed.push_back(pair->first);
      newEnds.push_back({.neighbor = IndexOf(other), .channel = pair->second});
    }
  }
  if (!pair || !StartService(_index, launcherEnd, handed))
  {
    CloseAll(made);
    service.replaceAtNanoseconds = m_port.MonotonicNanoseconds() + service.delay.AfterRunning(0);
    return;
  }
  for (const NewEnd& end : newEnds)
  {
    const auto neighbor = m_services[end.neighbor].process;
    if (!neighbor || !m_port.HandChannel(end.channel, *neighbor, Encoding::LabelOf(plan.service)))
    {
      // A neighbor that is ending takes everything with it when its end is heard of. Any other fault is the platform's,
      // and the service, without its channel, is of no use: it is tried again.
      m_port.CloseChannel(end.channel);
      EndServiceFor(_index, "could not be given its channel to another service");
      return;
    }
  }
  Say({plan.spokenName, " is running again."});
}

void Launcher::CloseAll(const Channels& _channels) noexcept
{
  for (const Platform::ChannelId channel : _channels)
  {
    m_port.CloseChannel(channel);
  }
}

// ── Ending ──

void Launcher::OnProcessEnded(const Platform::ProcessEnded& _ended) noexcept
{
  for (std::size_t index = 0; index < SERVICE_COUNT; ++index)
  {
    if (m_services[index].process == _ended.process)
    {
      OnServiceEnded(index, _ended.exitStatus);
      return;
    }
  }
  if (m_securityKey == _ended.process)
  {
    m_securityKey.reset();
    m_securityKeyLimit.OnEnded(_ended.exitStatus == Encoding::STATUS_SECURITY_KEY_ANSWERED, m_port.MonotonicNanoseconds());
    return;
  }
  const auto found = m_instances.find(_ended.process);
  if (found != m_instances.end())
  {
    if (found->second.number)
    {
      m_endedInstances.push_back({.instance = *found->second.number, .exitStatus = _ended.exitStatus});
    }
    if (found->second.place == 0)
    {
      m_nextDoorNanoseconds = m_port.MonotonicNanoseconds() + BETWEEN_DOORS_NANOSECONDS;
    }
    m_instances.erase(found);
  }
}

void Launcher::OnServiceEnded(std::size_t _index, std::uint32_t _exitStatus) noexcept
{
  const ServicePlan& plan = m_plan.services[_index];
  Service& service = m_services[_index];
  service.process.reset();
  service.link.reset();
  if (plan.service == InstallationProcess::RuntimeService)
  {
    DropInstances();
  }
  if (plan.service == InstallationProcess::Screen)
  {
    EndSecurityKey();
  }
  if (m_phase == Phase::Stopping)
  {
    // One that ends well before it was asked had nothing left to do: placement, once the runtime is gone.
    if (_exitStatus != 0)
    {
      m_isStopRough = true;
      Say({plan.spokenName, " ended with status ", std::to_string(_exitStatus), " while stopping."});
    }
    return;
  }
  if (m_phase == Phase::Restarting)
  {
    return;
  }

  if (plan.service == InstallationProcess::ObjectStore &&
      (_exitStatus == Encoding::STATUS_STORE_DAMAGED || _exitStatus == Encoding::STATUS_STORE_UNREAD))
  {
    StopForStore(_exitStatus);
    return;
  }
  if (plan.service == InstallationProcess::Screen && _exitStatus == Encoding::STATUS_SCREEN_CLOSED)
  {
    BeginStop();
    return;
  }

  const std::uint64_t now = m_port.MonotonicNanoseconds();
  if (plan.isReplacedAlone)
  {
    const std::uint64_t delay = service.delay.AfterRunning(now - service.startedNanoseconds);
    service.replaceAtNanoseconds = now + delay;
    Say({plan.spokenName, " ended with status ", std::to_string(_exitStatus), " and is started again."});
    return;
  }
  if (plan.service == InstallationProcess::Broker && _exitStatus == Encoding::STATUS_DEVICE_LOCKS)
  {
    // Locking is stopping (ADR-144): whatever held a key, or what a key opened, ends, and starts again locked.
    Say({"This machine locks. Every service is started again, locked."});
  }
  else
  {
    Say({plan.spokenName, " ended with status ", std::to_string(_exitStatus), ". Every service is started again."});
  }
  RestartAll(m_allDelay.AfterRunning(now - m_allStartedNanoseconds));
}

void Launcher::EndServiceFor(std::size_t _index, std::string_view _reason) noexcept
{
  // What becomes of its place is decided when its end is heard of, as for one that ended by itself.
  if (const auto process = m_services[_index].process)
  {
    Say({m_plan.services[_index].spokenName, " ", _reason, ", and is ended."});
    m_port.StopProcess(*process);
  }
}

void Launcher::RestartAll(std::uint64_t _delayNanoseconds) noexcept
{
  m_phase = Phase::Restarting;
  m_restartAtNanoseconds = m_port.MonotonicNanoseconds() + _delayNanoseconds;
  DropInstances();
  EndSecurityKey();
  for (Service& service : m_services)
  {
    service.replaceAtNanoseconds.reset();
    service.link.reset();
    if (service.process)
    {
      m_port.StopProcess(*service.process);
    }
  }
}

void Launcher::DropInstances() noexcept
{
  m_endedInstances.clear();
  for (auto& [process, instance] : m_instances)
  {
    instance.number.reset();
    m_port.StopProcess(process);
  }
}

void Launcher::EndSecurityKey() noexcept
{
  if (m_securityKey)
  {
    m_port.StopProcess(*m_securityKey);
  }
}

bool Launcher::NothingRuns() const noexcept
{
  return m_instances.empty() && !m_securityKey &&
         std::ranges::none_of(m_services, [](const Service& _service) { return _service.process.has_value(); });
}

// ── Calls ──

bool Launcher::TakeCallEvents() noexcept
{
  bool wasAny = false;
  for (std::size_t index = 0; index < SERVICE_COUNT; ++index)
  {
    // Nothing done for an event takes a link away: that waits until the end of its process is heard of.
    Ipc::ChannelLink* const link = m_services[index].link.get();
    while (link != nullptr)
    {
      const auto event = link->Calls().NextEvent();
      if (!event)
      {
        break;
      }
      wasAny = true;
      OnCallEvent(index, *event);
    }
  }
  return wasAny;
}

void Launcher::OnCallEvent(std::size_t _index, const Ipc::CallEvent& _event) noexcept
{
  if (const auto* arrived = std::get_if<Ipc::CallArrived>(&_event))
  {
    // Only the runtime and the broker have a window to call in.
    OnCall(_index, *arrived);
  }
  else if (const auto* ended = std::get_if<Ipc::CallEnded>(&_event))
  {
    // A report has no deadline, and the runtime does not refuse one. A service that refuses to stop is ended.
    if (ended->end == Ipc::CallEnd::NotStarted)
    {
      EndServiceFor(_index, "refused what the launcher asked");
    }
  }
  else if (const auto* answered = std::get_if<Ipc::AnswerArrived>(&_event))
  {
    if (!answered->record.empty())
    {
      EndServiceFor(_index, "gave an answer that is none");
    }
  }
  else if (const auto* closed = std::get_if<Ipc::ConnectionClosed>(&_event))
  {
    // A service that ends while it is stopping closes its channel first. At any other time one without its channel to
    // the launcher can't be asked anything, whether it is on its way out or not.
    const bool isStopping = m_phase == Phase::Stopping && m_isStopAsked && _index + 1 == m_stillToStop;
    if (closed->reason == Ipc::CloseReason::BrokenByOtherEnd || closed->reason == Ipc::CloseReason::ChannelFailed)
    {
      EndServiceFor(_index, "broke the rules of its channel to the launcher");
    }
    else if (const auto process = m_services[_index].process; process && closed->reason == Ipc::CloseReason::OtherEndGone && !isStopping)
    {
      m_port.StopProcess(*process);
    }
  }
}

void Launcher::OnCall(std::size_t _index, const Ipc::CallArrived& _arrived) noexcept
{
  const auto call = Encoding::ReadLauncherCall(_arrived.record);
  if (!call || CallerOf(*call) != m_plan.services[_index].service)
  {
    EndServiceFor(_index, "asked for something the launcher does not know");
    return;
  }
  Encoding::LauncherAnswer answer = Encoding::LauncherAnswer::NotStarted;
  if (const auto* const launch = std::get_if<Encoding::LaunchInstance>(&*call))
  {
    answer = Carry(*launch);
  }
  else if (const auto* const end = std::get_if<Encoding::EndInstance>(&*call))
  {
    answer = Carry(*end);
  }
  else if (const auto* const intake = std::get_if<Encoding::LaunchIntake>(&*call))
  {
    answer = Carry(*intake);
  }
  else if (const auto* const ask = std::get_if<Encoding::AskSecurityKeyProcess>(&*call))
  {
    answer = Carry(*ask);
  }
  const auto bytes = Encoding::WriteLauncherAnswer(answer);
  // A caller that left no room for an answer of three bytes has a defect, or has been taken over.
  if (!bytes || !m_services[_index].link->Calls().Answer(_arrived.call, *bytes))
  {
    EndServiceFor(_index, "left no room for the launcher's answer");
  }
}

Encoding::LauncherAnswer Launcher::Carry(const Encoding::LaunchInstance& _start) noexcept
{
  const Encoding::LauncherAnswer answer = MayStart(_start.instance);
  return answer != Encoding::LauncherAnswer::Done
           ? answer
           : StartNumbered(_start.instance, m_plan.instanceProgram, {}, {.number = {}, .place = FreePlace()});
}

Encoding::LauncherAnswer Launcher::Carry(const Encoding::LaunchIntake& _start) noexcept
{
  using Encoding::LauncherAnswer;
  if (!m_options.hasScreen)
  {
    return LauncherAnswer::NoDoor;
  }
  if (const LauncherAnswer answer = MayStart(_start.instance); answer != LauncherAnswer::Done)
  {
    return answer;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  if (now < m_nextDoorNanoseconds || std::ranges::any_of(m_instances, [](const auto& _entry) { return _entry.second.place == 0; }))
  {
    return LauncherAnswer::TooSoon;
  }
  const auto door = m_port.OpenDoor();
  if (!door)
  {
    return door.error() == Platform::PortFault::Denied ? LauncherAnswer::NameTaken : LauncherAnswer::NotStarted;
  }
  const LauncherAnswer answer =
    StartNumbered(_start.instance, m_plan.intakeProgram, {*door}, {.number = {}, .place = 0, .endAtNanoseconds = now + INTAKE_NANOSECONDS});
  if (answer != LauncherAnswer::Done)
  {
    m_port.CloseChannel(*door); // which does nothing where a process has it
    m_nextDoorNanoseconds = now + BETWEEN_DOORS_NANOSECONDS;
  }
  return answer;
}

Encoding::LauncherAnswer Launcher::MayStart(std::uint64_t _number) const noexcept
{
  using Encoding::LauncherAnswer;
  const auto isIt = [_number](const auto& _entry) { return _entry.second.number == _number; };
  const auto wasIt = [_number](const Encoding::InstanceProcessEnded& _ended) { return _ended.instance == _number; };
  if (std::ranges::any_of(m_instances, isIt) || std::ranges::any_of(m_endedInstances, wasIt))
  {
    return LauncherAnswer::NumberInUse;
  }
  if (m_instances.size() + m_endedInstances.size() >= INSTANCE_COUNT_MAX)
  {
    return LauncherAnswer::TooMany;
  }
  return m_phase == Phase::Running ? LauncherAnswer::Done : LauncherAnswer::NotStarted;
}

Encoding::LauncherAnswer Launcher::StartNumbered(std::uint64_t _number, std::string_view _program, Channels _handed,
                                                 const Instance& _instance) noexcept
{
  using Encoding::LauncherAnswer;
  const auto runtime = m_services[IndexOf(InstallationProcess::RuntimeService)].process;
  const auto pair = m_port.CreateChannelPair();
  if (!runtime || !pair)
  {
    if (pair)
    {
      CloseAll({pair->first, pair->second});
    }
    return LauncherAnswer::NotStarted;
  }
  _handed.push_back(pair->first);
  const auto process =
    m_port.StartProcess({.program = _program, .channels = _handed, .startupBytes = {}, .grants = {}, .place = _instance.place});
  if (!process)
  {
    CloseAll({pair->first, pair->second});
    return LauncherAnswer::NotStarted;
  }
  Instance& instance = m_instances[*process];
  instance = _instance;
  if (!m_port.HandChannel(pair->second, *runtime, _number))
  {
    m_port.CloseChannel(pair->second);
    m_port.StopProcess(*process);
    return LauncherAnswer::NotStarted;
  }
  instance.number = _number;
  return LauncherAnswer::Done;
}

void Launcher::EndOverdue(std::uint64_t _nowNanoseconds) noexcept
{
  for (auto& [process, instance] : m_instances)
  {
    if (instance.endAtNanoseconds <= _nowNanoseconds)
    {
      instance.endAtNanoseconds = Platform::WAIT_FOREVER; // its end is on its way
      m_port.StopProcess(process);
    }
  }
}

Encoding::LauncherAnswer Launcher::Carry(const Encoding::EndInstance& _stop) noexcept
{
  const auto found = std::ranges::find_if(m_instances, [&_stop](const auto& _entry) { return _entry.second.number == _stop.instance; });
  if (found == m_instances.end())
  {
    return Encoding::LauncherAnswer::NoSuchInstance;
  }
  m_port.StopProcess(found->first);
  return Encoding::LauncherAnswer::Done;
}

Encoding::LauncherAnswer Launcher::Carry(const Encoding::AskSecurityKeyProcess& _ask) noexcept
{
  using Encoding::LauncherAnswer;
  const auto screen = m_services[IndexOf(InstallationProcess::Screen)].process;
  const auto broker = m_services[IndexOf(InstallationProcess::Broker)].process;
  if (!screen)
  {
    return LauncherAnswer::NoScreen;
  }
  if (m_securityKey)
  {
    return LauncherAnswer::TooMany;
  }
  if (m_phase != Phase::Running || !broker)
  {
    return LauncherAnswer::NotStarted;
  }
  const std::uint64_t now = m_port.MonotonicNanoseconds();
  if (!m_securityKeyLimit.MayStart(now))
  {
    return LauncherAnswer::TooSoon;
  }
  const auto pair = m_port.CreateChannelPair();
  if (!pair)
  {
    return LauncherAnswer::NotStarted;
  }
  // One that can't be started counts too. Otherwise a broker could have it tried without end.
  m_securityKeyLimit.OnStarted(now);
  const auto process = m_port.StartProcess({.program = m_plan.securityKeyProgram,
                                            .channels = {&pair->first, 1},
                                            .startupBytes = {},
                                            .grants = {.securityKeys = true},
                                            .askingAt = screen});
  if (!process)
  {
    CloseAll({pair->first, pair->second});
    Say({"the program that asks a security key could not be started: ", NameOf(process.error()), "."});
    return LauncherAnswer::NotStarted;
  }
  m_securityKey = *process;
  if (!m_port.HandChannel(pair->second, *broker, _ask.question))
  {
    m_port.CloseChannel(pair->second);
    EndSecurityKey();
    return LauncherAnswer::NotStarted;
  }
  return LauncherAnswer::Done;
}

std::uint32_t Launcher::FreePlace() const noexcept
{
  std::array<bool, INSTANCE_COUNT_MAX> isTaken{};
  for (const auto& [process, instance] : m_instances)
  {
    if (instance.place != 0)
    {
      isTaken[instance.place - 1] = true;
    }
  }
  return static_cast<std::uint32_t>(std::ranges::find(isTaken, false) - isTaken.begin()) + 1;
}

void Launcher::ReportEndedInstances() noexcept
{
  const std::size_t index = IndexOf(InstallationProcess::RuntimeService);
  while (!m_endedInstances.empty() && m_services[index].link)
  {
    const auto bytes = Encoding::WriteServiceCall(m_endedInstances.front());
    const auto called =
      bytes ? m_services[index].link->Calls().Call(*bytes, 0, Ipc::NO_DEADLINE) : std::unexpected(Ipc::CallFault::TooLarge);
    if (!called)
    {
      if (called.error() == Ipc::CallFault::TooLarge)
      {
        // It asked for instances and takes no word of their end.
        EndServiceFor(index, "takes no calls from the launcher");
        m_endedInstances.clear();
      }
      return; // RoomAgain, or the runtime's end, comes later
    }
    m_endedInstances.pop_front();
  }
}

// ── Stopping ──

void Launcher::StopForStore(std::uint32_t _exitStatus) noexcept
{
  Say({_exitStatus == Encoding::STATUS_STORE_DAMAGED ? "what the object store keeps is damaged"
                                                     : "what the object store keeps was not written by this version",
       ", and nothing of it was changed. Starting again will not help: put back a copy of the store, or remove it and lose what only "
       "this device has."});
  m_isStoreRefused = true;
  BeginStop();
}

void Launcher::BeginStop() noexcept
{
  if (m_phase == Phase::Stopping)
  {
    return;
  }
  if (m_phase == Phase::Restarting)
  {
    m_exitStatus = EXIT_STOPPED; // everything has been ended already
    return;
  }
  Say({"the installation is stopping."});
  m_phase = Phase::Stopping;
  m_stopDeadlineNanoseconds = m_port.MonotonicNanoseconds() + STOP_NANOSECONDS;
  m_stillToStop = SERVICE_COUNT;
  EndSecurityKey();
  for (Service& service : m_services)
  {
    service.replaceAtNanoseconds.reset();
  }
}

void Launcher::GoOnStopping() noexcept
{
  while (m_stillToStop != 0 && !m_services[m_stillToStop - 1].process)
  {
    --m_stillToStop;
    m_isStopAsked = false;
  }
  if (m_stillToStop == 0)
  {
    Say({"the installation has stopped."});
    m_exitStatus = m_isStoreRefused ? EXIT_STORE_REFUSED : (m_isStopRough ? EXIT_STOPPED_ROUGHLY : EXIT_STOPPED);
    return;
  }
  const std::size_t index = m_stillToStop - 1;
  if (m_stopDeadlineNanoseconds <= m_port.MonotonicNanoseconds())
  {
    // What still runs ends with the launcher.
    Say({m_plan.services[index].spokenName, " did not stop in time."});
    m_exitStatus = m_isStoreRefused ? EXIT_STORE_REFUSED : EXIT_STOPPED_ROUGHLY;
    return;
  }
  if (m_isStopAsked)
  {
    return;
  }
  const auto bytes = Encoding::WriteServiceCall(Encoding::StopService{});
  const auto called =
    bytes ? m_services[index].link->Calls().Call(*bytes, 0, m_stopDeadlineNanoseconds) : std::unexpected(Ipc::CallFault::TooLarge);
  if (called)
  {
    m_isStopAsked = true;
  }
  else if (called.error() == Ipc::CallFault::TooLarge)
  {
    EndServiceFor(index, "can't be asked to stop");
    m_isStopAsked = true;
  }
  // Full: it has not said yet what it takes, or RoomAgain comes. Closed: it is ending, and is heard of.
}

void Launcher::Say(std::initializer_list<std::string_view> _parts) noexcept
{
  std::string line = "Launcher: ";
  for (const std::string_view part : _parts)
  {
    line += part;
  }
  // What the launcher does never waits for the console, or depends on there being one.
  if (const auto written = m_port.WriteLine(line); !written && written.error() == Platform::PortFault::Full)
  {
    ++m_lostLineCount;
  }
}

bool Launcher::IsThere(InstallationProcess _service) const noexcept
{
  return !m_plan.services[IndexOf(_service)].isForAPerson || m_options.hasScreen;
}

std::size_t Launcher::IndexOf(InstallationProcess _service) const noexcept
{
  // Every service is in every plan once, so it is found.
  std::size_t index = 0;
  while (index + 1 < SERVICE_COUNT && m_plan.services[index].service != _service)
  {
    ++index;
  }
  return index;
}

} // namespace Neuron::LauncherCore
