// PlacementCore/PlacementService.cpp
#include "pch.h"
#include "PlacementCore/PlacementService.h"

#include "Encoding/LauncherRecords.h"
#include "Encoding/RuntimePlacementCalls.h"
#include "PCode/Outcome.h"
#include "PlacementCore/HostRanking.h"

#include <algorithm>
#include <utility>
#include <variant>

namespace Neuron::PlacementCore
{

namespace
{

/// What a closed connection ends the process with, if the process can't go on without it.
[[nodiscard]] std::uint32_t StatusOf(Ipc::CloseReason _reason) noexcept
{
  switch (_reason)
  {
  case Ipc::CloseReason::ClosedHere:
  case Ipc::CloseReason::OtherEndGone:
    return EXIT_ASKED;
  case Ipc::CloseReason::BrokenByOtherEnd:
    return EXIT_BROKEN_CONTRACT;
  case Ipc::CloseReason::ChannelFailed:
    break;
  }
  return EXIT_CHANNEL_FAILED;
}

} // namespace

PlacementService::PlacementService(Platform::Port& _port) noexcept
  : m_port(_port)
{
}

Platform::NextTurn PlacementService::Start() noexcept
{
  const auto channels = m_port.StartupChannels();
  const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
  if (!start || start->service != Encoding::InstallationProcess::Placement || start->channels.size() != channels.size())
  {
    return End(EXIT_BAD_START);
  }
  for (std::size_t index = 0; index < channels.size(); ++index)
  {
    if (start->channels[index] == Encoding::InstallationProcess::Launcher)
    {
      m_launcher.emplace(m_port, channels[index], LAUNCHER_WINDOW);
    }
    else if (start->channels[index] == Encoding::InstallationProcess::RuntimeService)
    {
      m_runtime.emplace(m_port, channels[index], RUNTIME_WINDOW);
    }
  }
  if (channels.size() != 2 || !m_launcher || !m_runtime)
  {
    return End(EXIT_BAD_START);
  }
  return Turn();
}

Platform::NextTurn PlacementService::OnEvent(const Platform::Event& _event) noexcept
{
  if (std::holds_alternative<Platform::StopAsked>(_event) || !m_launcher)
  {
    return End(EXIT_ASKED);
  }
  static_cast<void>(m_launcher->Handle(_event));
  if (m_runtime)
  {
    static_cast<void>(m_runtime->Handle(_event));
  }
  return Turn();
}

bool PlacementService::Rank(Ipc::Connection& _calls, const Ipc::CallArrived& _arrived) noexcept
{
  const auto request = Encoding::ReadRuntimeToPlacement(_arrived.record);
  if (!request)
  {
    return false;
  }
  const auto* rank = std::get_if<Encoding::RankHosts>(&*request);
  if (rank == nullptr)
  {
    return false;
  }
  Encoding::RuntimeToPlacementAnswer answer;
  Encoding::HostsRanked ranked = RankHosts(*rank);
  if (ranked.hosts.empty())
  {
    // Which machines were left out, and by what, goes with the refusal.
    answer.outcome = PCode::Outcome::Rejected;
    answer.detail = static_cast<std::uint32_t>(Encoding::ServiceDetail::NoMachineFits);
  }
  answer.results = std::move(ranked);
  auto record = Encoding::WriteRuntimeToPlacementAnswer(answer);
  if (!record || !_calls.Answer(_arrived.call, std::move(*record)))
  {
    // The caller left too little room for the answer. Nothing was done, which is what a refusal says.
    // The call is in hand and the connection open, so this cannot fail.
    [[maybe_unused]] const auto refused = _calls.Refuse(_arrived.call);
  }
  return true;
}

std::optional<std::uint32_t> PlacementService::ServeRuntime(Ipc::ChannelLink& _runtime) noexcept
{
  // A call is answered at once, so a cancel that follows one finds nothing to stop. No call is made from here, so no
  // answer and no end of a call ever arrives.
  while (auto event = _runtime.Calls().NextEvent())
  {
    if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
    {
      if (!Rank(_runtime.Calls(), *arrived))
      {
        return EXIT_BROKEN_CONTRACT;
      }
    }
    else if (const auto* closed = std::get_if<Ipc::ConnectionClosed>(&*event))
    {
      const std::uint32_t status = StatusOf(closed->reason);
      // Gone is not broken: the process goes on, and Turn lets the link go.
      return status != EXIT_ASKED ? std::optional(status) : std::nullopt;
    }
  }
  _runtime.SendWaiting();
  return std::nullopt;
}

std::optional<std::uint32_t> PlacementService::ServeLauncher(Ipc::ChannelLink& _launcher) noexcept
{
  while (auto event = _launcher.Calls().NextEvent())
  {
    if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
    {
      const auto call = Encoding::ReadServiceCall(arrived->record);
      // Only the runtime is told that an instance ended.
      if (!call || !std::holds_alternative<Encoding::StopService>(*call))
      {
        return EXIT_BROKEN_CONTRACT;
      }
      // Nothing has to be finished first. The answer may be lost with the process (ADR-045): the launcher goes by
      // the process's end.
      [[maybe_unused]] const auto answered = _launcher.Calls().Answer(arrived->call, {});
      _launcher.SendWaiting();
      return EXIT_ASKED;
    }
    if (const auto* closed = std::get_if<Ipc::ConnectionClosed>(&*event))
    {
      return StatusOf(closed->reason);
    }
  }
  _launcher.SendWaiting();
  return std::nullopt;
}

Platform::NextTurn PlacementService::Turn() noexcept
{
  if (!m_launcher)
  {
    return End(EXIT_ASKED);
  }
  std::uint64_t deadlineNanoseconds = Platform::WAIT_FOREVER;
  // The runtime's first, so that what it asked before the process was asked to stop is still answered.
  if (m_runtime)
  {
    if (const auto status = ServeRuntime(*m_runtime))
    {
      return End(*status);
    }
    if (m_runtime->Calls().IsClosed())
    {
      m_runtime.reset();
    }
    else
    {
      deadlineNanoseconds = m_runtime->Calls().NextDeadlineNanoseconds();
    }
  }
  if (const auto status = ServeLauncher(*m_launcher))
  {
    return End(*status);
  }
  deadlineNanoseconds = std::min(deadlineNanoseconds, m_launcher->Calls().NextDeadlineNanoseconds());
  return {.deadlineNanoseconds = deadlineNanoseconds, .exitStatus = std::nullopt};
}

Platform::NextTurn PlacementService::End(std::uint32_t _exitStatus) noexcept
{
  m_runtime.reset();
  m_launcher.reset();
  return {.deadlineNanoseconds = Platform::WAIT_FOREVER, .exitStatus = _exitStatus};
}

} // namespace Neuron::PlacementCore
