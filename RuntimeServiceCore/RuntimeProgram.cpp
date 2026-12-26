// RuntimeServiceCore/RuntimeProgram.cpp
#include "pch.h"

#include "RuntimeServiceCore/RuntimeProgram.h"

#include "Encoding/LauncherRecords.h"
#include "Ipc/Frame.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <variant>
#include <vector>

namespace Neuron::RuntimeServiceCore
{

namespace
{

/// R16: how often one turn looks again for what its own work brought. Each round takes what is there and no more.
constexpr std::uint32_t ROUNDS_MAX = 64;

/// Whether a process was started for the workspace, and not to serve a call of the core's.
[[nodiscard]] bool IsOfTheWorkspace(std::uint64_t _process) noexcept
{
  return _process <= Encoding::INSTANCE_NUMBER_MAX && (_process & WORKSPACE_INSTANCE) != 0;
}

/// For a result that changes nothing here whichever way it went.
template <class Result> void Disregard(const Result& /*result*/) noexcept {}

[[nodiscard]] std::optional<Neighbor> NeighborOf(Encoding::InstallationProcess _process) noexcept
{
  switch (_process)
  {
  case Encoding::InstallationProcess::Launcher:
    return Neighbor::Launcher;
  case Encoding::InstallationProcess::Broker:
    return Neighbor::Broker;
  case Encoding::InstallationProcess::ObjectStore:
    return Neighbor::Store;
  case Encoding::InstallationProcess::Placement:
    return Neighbor::Placement;
  case Encoding::InstallationProcess::Screen:
    return Neighbor::Screen;
  case Encoding::InstallationProcess::Gate:
  case Encoding::InstallationProcess::RuntimeService:
    break;
  }
  return std::nullopt;
}

[[nodiscard]] Ipc::Window WindowFor(Neighbor _neighbor) noexcept
{
  switch (_neighbor)
  {
  case Neighbor::Instance:
    return INSTANCE_WINDOW;
  case Neighbor::Broker:
    return BROKER_WINDOW;
  case Neighbor::Store:
  case Neighbor::Launcher:
    return NOTICE_WINDOW;
  case Neighbor::Screen:
    return SCREEN_WINDOW;
  case Neighbor::Placement:
    break;
  }
  return NO_CALLS;
}

[[nodiscard]] std::uint32_t AnswerRoomFor(Neighbor _neighbor) noexcept
{
  switch (_neighbor)
  {
  case Neighbor::Launcher:
    return static_cast<std::uint32_t>(Encoding::LAUNCHER_ANSWER_BYTES);
  case Neighbor::Placement:
    return PLACEMENT_ANSWER_BYTES;
  case Neighbor::Screen:
    return SCREEN_ANSWER_BYTES;
  case Neighbor::Broker:
  case Neighbor::Store:
  case Neighbor::Instance:
    break;
  }
  return RECORD_ANSWER_BYTES;
}

} // namespace

RuntimeProgram::RuntimeProgram(Platform::Port& _port, const RuntimeSettings& _settings, RootKeys* _rootKeys,
                               FallbackKeys* _fallbackKeys) noexcept
  : m_port(_port),
    m_core(_settings),
    m_workspace(_rootKeys, _fallbackKeys)
{
}

WorkspaceHost& RuntimeProgram::Workspace() noexcept
{
  return m_workspace;
}

const RuntimeCore& RuntimeProgram::Core() const noexcept
{
  return m_core;
}

Moment RuntimeProgram::Now() const noexcept
{
  return {.monotonicNanoseconds = m_port.MonotonicNanoseconds(), .wallNanoseconds = m_port.WallClockNanoseconds()};
}

void RuntimeProgram::TakeAnswer(std::uint64_t _tag, std::span<const std::uint8_t> _record) noexcept
{
  if ((_tag & WORKSPACE_TAG) != 0)
  {
    m_workspace.OnAnswer(_tag, _record, Now());
  }
  else
  {
    m_core.OnAnswer(_tag, _record, Now());
  }
}

void RuntimeProgram::TakeEnd(std::uint64_t _tag, Ipc::CallEnd _end) noexcept
{
  if ((_tag & WORKSPACE_TAG) != 0)
  {
    m_workspace.OnCallEnded(_tag, Now());
  }
  else
  {
    m_core.OnCallEnded(_tag, _end, Now());
  }
}

void RuntimeProgram::AddLink(const LinkKey& _key, Platform::ChannelId _channel) noexcept
{
  DropLink(_key);
  m_links[_key].link = std::make_unique<Ipc::ChannelLink>(m_port, _channel, WindowFor(_key.first));
}

void RuntimeProgram::DropLink(const LinkKey& _key) noexcept
{
  const auto found = m_links.find(_key);
  if (found == m_links.end())
  {
    return;
  }
  Link link = std::move(found->second);
  m_links.erase(found);
  // Closing it ends every call that is out, and the core hears of each, unless everything is about to be ended.
  link.link->Close();
  while (const auto event = link.link->Calls().NextEvent())
  {
    if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event); ended != nullptr && !m_isEnding)
    {
      if (const auto tag = link.tags.find(static_cast<std::uint64_t>(ended->call)); tag != link.tags.end())
      {
        TakeEnd(tag->second, ended->end);
      }
    }
  }
  for (const OutgoingCall& call : link.waiting)
  {
    if (!m_isEnding)
    {
      TakeEnd(call.tag, Ipc::CallEnd::NotSent);
    }
  }
  for (const auto& [own, number] : link.arrived)
  {
    m_arrived.erase(number);
  }
}

Platform::NextTurn RuntimeProgram::Start() noexcept
{
  const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
  const auto channels = m_port.StartupChannels();
  if (!start || start->service != Encoding::InstallationProcess::RuntimeService || start->channels.size() != channels.size())
  {
    return {.exitStatus = static_cast<std::uint32_t>(RuntimeExit::BadStart)};
  }
  for (std::size_t index = 0; index < channels.size(); ++index)
  {
    const auto neighbor = NeighborOf(start->channels[index]);
    if (!neighbor || m_links.contains({*neighbor, 0}))
    {
      return {.exitStatus = static_cast<std::uint32_t>(RuntimeExit::BadStart)};
    }
    AddLink({*neighbor, 0}, channels[index]);
  }
  // Without these three nothing can be served. Placement may come later: it is replaced alone (ADR-057).
  for (const Neighbor needed : {Neighbor::Launcher, Neighbor::Broker, Neighbor::Store})
  {
    if (!m_links.contains({needed, 0}))
    {
      return {.exitStatus = static_cast<std::uint32_t>(RuntimeExit::BadStart)};
    }
  }
  m_core.Start(Now());
  m_workspace.Start(Now());
  if (m_links.contains({Neighbor::Screen, 0}))
  {
    m_workspace.OnScreen(Now());
  }
  return EndTurn();
}

Platform::NextTurn RuntimeProgram::OnEvent(const Platform::Event& _event) noexcept
{
  if (std::holds_alternative<Platform::StopAsked>(_event))
  {
    return {.exitStatus = static_cast<std::uint32_t>(RuntimeExit::Stopped)};
  }
  if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&_event))
  {
    if (handed->label == Encoding::LabelOf(Encoding::InstallationProcess::Placement))
    {
      AddLink({Neighbor::Placement, 0}, handed->channel);
    }
    else if (handed->label == Encoding::LabelOf(Encoding::InstallationProcess::Screen))
    {
      AddLink({Neighbor::Screen, 0}, handed->channel);
      m_workspace.OnScreen(Now());
    }
    else if (IsOfTheWorkspace(handed->label) && !m_isEnding && m_workspace.WaitsFor(handed->label) != ProcessKind::None)
    {
      if (m_workspace.WaitsFor(handed->label) == ProcessKind::Intake)
      {
        m_intake = Intake{.process = handed->label, .channel = handed->channel}; // it speaks no calls (AppPackage/IntakeReport.h)
      }
      else
      {
        AddLink({Neighbor::Instance, handed->label}, handed->channel);
      }
      m_workspace.OnProcessChannel(handed->label, Now());
    }
    else if (handed->label != 0 && handed->label < WORKSPACE_INSTANCE && !m_isEnding && m_core.HasInstance(handed->label))
    {
      AddLink({Neighbor::Instance, handed->label}, handed->channel);
      m_core.OnInstanceChannel(handed->label, Now());
    }
    else
    {
      // An instance nobody waits for any more, or a label the runtime has no use for.
      m_port.CloseChannel(handed->channel);
    }
  }
  HandleIntake(_event);
  for (auto& [key, link] : m_links)
  {
    link.link->Handle(_event);
  }
  return EndTurn();
}

void RuntimeProgram::HandleIntake(const Platform::Event& _event) noexcept
{
  if (!m_intake)
  {
    return;
  }
  const Intake intake = *m_intake;
  if (const auto* const message = std::get_if<Platform::MessageArrived>(&_event); message != nullptr && message->channel == intake.channel)
  {
    if (!m_isEnding)
    {
      m_workspace.OnIntakeMessage(intake.process, message->bytes, Now());
    }
  }
  else if (const auto* const closed = std::get_if<Platform::ChannelClosed>(&_event); closed != nullptr && closed->channel == intake.channel)
  {
    m_port.CloseChannel(intake.channel);
    m_intake.reset();
    if (!m_isEnding)
    {
      m_workspace.OnProcessGone(intake.process, Now());
    }
  }
}

bool RuntimeProgram::TakeEvents() noexcept
{
  bool wasAny = false;
  std::vector<LinkKey> closed;
  // First, because the calls a closed connection ends come before the word that it closed.
  for (const Neighbor neighbor : {Neighbor::Broker, Neighbor::Store})
  {
    const auto found = m_links.find({neighbor, 0});
    m_isEnding = m_isEnding || (found != m_links.end() && found->second.link->Calls().IsClosed());
  }
  for (auto& [key, link] : m_links)
  {
    Ipc::Connection& calls = link.link->Calls();
    while (auto event = calls.NextEvent())
    {
      wasAny = true;
      if (m_isEnding && key.first != Neighbor::Launcher)
      {
        if (std::holds_alternative<Ipc::ConnectionClosed>(*event))
        {
          closed.push_back(key);
        }
        continue;
      }
      if (auto* answered = std::get_if<Ipc::AnswerArrived>(&*event))
      {
        if (const auto tag = link.tags.find(static_cast<std::uint64_t>(answered->call)); tag != link.tags.end())
        {
          const std::uint64_t number = tag->second;
          link.tags.erase(tag);
          TakeAnswer(number, answered->record);
        }
      }
      else if (const auto* ended = std::get_if<Ipc::CallEnded>(&*event))
      {
        if (const auto tag = link.tags.find(static_cast<std::uint64_t>(ended->call)); tag != link.tags.end())
        {
          const std::uint64_t number = tag->second;
          link.tags.erase(tag);
          TakeEnd(number, ended->end);
        }
      }
      else if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
      {
        const std::uint64_t number = ++m_lastArrived;
        m_arrived[number] = {.key = key, .call = arrived->call};
        link.arrived[static_cast<std::uint64_t>(arrived->call)] = number;
        if (key.first == Neighbor::Screen)
        {
          m_workspace.OnScreenCall(number, arrived->record, Now());
          continue;
        }
        if (key.first == Neighbor::Store || key.first == Neighbor::Broker)
        {
          m_workspace.OnNotice(key.first, arrived->record, Now());
        }
        m_core.OnCall(key.first, key.second, number, arrived->deadlineNanoseconds, arrived->record, Now());
      }
      else if (std::holds_alternative<Ipc::RoomAgain>(*event))
      {
        TryWaiting(link);
      }
      else if (std::holds_alternative<Ipc::ConnectionClosed>(*event))
      {
        closed.push_back(key);
      }
      // A caller that asks to cancel is answered when the call's own deadline ends it: nothing here can be undone.
    }
  }
  for (const LinkKey& key : closed)
  {
    DropLink(key);
    if (key.first == Neighbor::Instance && !m_isEnding)
    {
      if (IsOfTheWorkspace(key.second))
      {
        m_workspace.OnProcessGone(key.second, Now());
      }
      else
      {
        m_core.OnInstanceGone(key.second, Now());
      }
    }
    if (key.first == Neighbor::Screen)
    {
      m_workspace.OnScreenGone();
    }
    m_isLauncherGone = m_isLauncherGone || key.first == Neighbor::Launcher;
  }
  return wasAny;
}

void RuntimeProgram::TryWaiting(Link& _link) noexcept
{
  while (!_link.waiting.empty())
  {
    OutgoingCall& next = _link.waiting.front();
    const std::uint64_t tag = next.tag;
    // The record is moved only where the call is taken: a call that finds no room keeps its own.
    auto called = _link.link->Calls().Call(next.record, AnswerRoomFor(next.to), next.deadlineNanoseconds);
    if (!called && called.error() == Ipc::CallFault::Full)
    {
      return;
    }
    _link.waiting.pop_front();
    if (called)
    {
      _link.tags[static_cast<std::uint64_t>(*called)] = tag;
    }
    else
    {
      // Too large for the other end, or the connection is closed: nothing was sent.
      TakeEnd(tag, Ipc::CallEnd::NotSent);
    }
  }
}

void RuntimeProgram::Call(OutgoingCall _call) noexcept
{
  const auto found = m_links.find({_call.to, _call.to == Neighbor::Instance ? _call.instance : 0});
  if (found == m_links.end())
  {
    TakeEnd(_call.tag, Ipc::CallEnd::NotSent);
    return;
  }
  if (found->second.waiting.size() >= WAITING_CALLS_MAX)
  {
    TakeEnd(_call.tag, Ipc::CallEnd::NotStarted);
    return;
  }
  found->second.waiting.push_back(std::move(_call));
  TryWaiting(found->second);
}

void RuntimeProgram::Answer(const OutgoingAnswer& _answer) noexcept
{
  const auto arrived = m_arrived.find(_answer.call);
  if (arrived == m_arrived.end())
  {
    return;
  }
  const Arrived call = arrived->second;
  m_arrived.erase(arrived);
  const auto found = m_links.find(call.key);
  if (found == m_links.end())
  {
    return;
  }
  found->second.arrived.erase(static_cast<std::uint64_t>(call.call));
  Ipc::Connection& calls = found->second.link->Calls();
  const auto answered = calls.Answer(call.call, _answer.record);
  if (answered || answered.error() != Ipc::CallFault::TooLarge)
  {
    return;
  }
  // The caller left less room than the answer takes. What was done stays done, so it is not told that nothing
  // happened: *needs checking*, and it reads the object (ADR-060).
  std::vector<std::uint8_t> small;
  if (_answer.to == Neighbor::Broker)
  {
    small = Encoding::WriteBrokerToRuntimeAnswer({.outcome = PCode::Outcome::NeedsChecking,
                                                  .detail = static_cast<std::uint32_t>(PCode::Detail::ResultTooLarge),
                                                  .results = std::nullopt})
              .value_or(std::vector<std::uint8_t>{});
  }
  else if (_answer.to == Neighbor::Instance)
  {
    small =
      Encoding::WriteInstanceToRuntimeAnswer(
        {.outcome = PCode::Outcome::Rejected, .detail = static_cast<std::uint32_t>(PCode::Detail::ResultTooLarge), .results = std::nullopt})
        .value_or(std::vector<std::uint8_t>{});
  }
  if (small.empty() || !calls.Answer(call.call, std::move(small)))
  {
    // A caller that is gone takes no refusal either.
    Disregard(calls.Refuse(call.call));
  }
}

bool RuntimeProgram::CarryOutViews() noexcept
{
  std::vector<ViewCommand> commands = m_workspace.TakeViewCommands();
  for (ViewCommand& command : commands)
  {
    if (const auto* open = std::get_if<OpenViewCommand>(&command))
    {
      m_core.OpenView(m_workspace.DescribeView(*open), Now());
    }
    else if (auto* event = std::get_if<ViewEvent>(&command))
    {
      m_core.OnViewEvent(std::move(*event), Now());
    }
    else
    {
      m_core.CloseView(Now());
    }
  }
  return !commands.empty();
}

bool RuntimeProgram::CarryOutputs() noexcept
{
  bool wasAny = false;
  std::vector<Output> outputs = m_core.TakeOutputs();
  if (!m_isEnding)
  {
    for (const Crypto::Hash256& object : m_core.TakeWrittenObjects())
    {
      m_workspace.OnWrittenHere(object);
    }
    m_workspace.OnKeptIntents(m_core.KeptIntents());
    if (const auto latencies = m_core.TakeMeasuredLatencies(); !latencies.empty())
    {
      m_workspace.OnMeasuredLatencies(latencies, Now());
    }
    if (auto knowledge = m_workspace.TakePlacementKnowledge())
    {
      m_core.SetPlacementKnowledge(*std::move(knowledge));
    }
    m_workspace.OnPlacements([this](const Crypto::Hash256& _object) { return m_core.PlacementOf(_object); });
    std::ranges::move(m_workspace.TakeOutputs(), std::back_inserter(outputs));
    wasAny = CarryOutViews(); // the core does it in the next round
  }
  for (Output& output : outputs)
  {
    if (const auto* answer = std::get_if<OutgoingAnswer>(&output); answer != nullptr && (!m_isEnding || answer->to == Neighbor::Launcher))
    {
      Answer(*answer);
    }
    else if (m_isEnding)
    {
      continue; // only the launcher is answered now
    }
    else if (auto* call = std::get_if<OutgoingCall>(&output))
    {
      Call(std::move(*call));
    }
    else if (const auto* text = std::get_if<ConsoleText>(&output))
    {
      // A console that takes nothing for now loses the line. No call waits for a console (ADR-061).
      Disregard(m_port.WriteLine(std::string_view(text->text).substr(0, Platform::CONSOLE_LINE_BYTES_MAX)));
    }
    else if (const auto* dropped = std::get_if<InstanceDropped>(&output))
    {
      DropLink({Neighbor::Instance, dropped->instance});
      if (m_intake && m_intake->process == dropped->instance)
      {
        m_port.CloseChannel(m_intake->channel);
        m_intake.reset();
      }
    }
    else if (auto* shown = std::get_if<ViewShown>(&output))
    {
      m_workspace.OnViewShown(std::move(*shown));
    }
    else if (const auto* ended = std::get_if<ViewEnded>(&output))
    {
      m_workspace.OnViewEnded(*ended);
    }
  }
  return wasAny || !outputs.empty();
}

Platform::NextTurn RuntimeProgram::EndTurn() noexcept
{
  for (std::uint32_t round = 0; round < ROUNDS_MAX; ++round)
  {
    const bool hadEvents = TakeEvents();
    if (!m_isEnding && m_core.NextDeadlineNanoseconds() <= m_port.MonotonicNanoseconds())
    {
      m_core.OnTime(Now());
    }
    if (!m_isEnding && m_workspace.NextDeadlineNanoseconds() <= m_port.MonotonicNanoseconds())
    {
      m_workspace.OnTime(Now());
    }
    const bool hadOutputs = CarryOutputs();
    if (!hadEvents && !hadOutputs)
    {
      break;
    }
  }
  Platform::NextTurn next;
  next.deadlineNanoseconds =
    m_isEnding ? Ipc::NO_DEADLINE : std::min(m_core.NextDeadlineNanoseconds(), m_workspace.NextDeadlineNanoseconds());
  for (auto& [key, link] : m_links)
  {
    link.link->SendWaiting();
    next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, link.link->Calls().NextDeadlineNanoseconds());
  }
  if (m_core.IsStopping())
  {
    // The answer to the launcher has been handed to the channel (ADR-056).
    next.exitStatus = static_cast<std::uint32_t>(RuntimeExit::Stopped);
  }
  else if (m_isLauncherGone)
  {
    next.exitStatus = static_cast<std::uint32_t>(RuntimeExit::LauncherGone);
  }
  return next;
}

} // namespace Neuron::RuntimeServiceCore
