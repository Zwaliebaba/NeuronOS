// Tests/LauncherProbe/StandInService.h
//
// A process that stands in for any service or for an instance, to test the launcher (ADR-056). It keeps the launcher's
// side of every service's contract and does no work: it reads what it was started with, tries what its row may and may
// not grant, calls each neighbor by name, and ends when it is asked. A stand-in for the runtime asks for one instance.
//
// It says what it finds on the console, a line for each thing, and that is what a test reads. The same lines come from
// a simulated installation and from a real one, whose processes write to the launcher's console.
#pragma once

#include "Encoding/LauncherRecords.h"
#include "Ipc/ChannelLink.h"
#include "Platform/Event.h"
#include "Platform/Port.h"
#include "Platform/Program.h"

#include <algorithm>
#include <cstdint>
#include <initializer_list>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Neuron::LauncherProbe
{

inline constexpr std::uint32_t MISUSED_STATUS = 99;
inline constexpr std::uint64_t PROBE_INSTANCE = 1;

[[nodiscard]] constexpr std::string_view NameOf(Encoding::InstallationProcess _process) noexcept
{
  switch (_process)
  {
  case Encoding::InstallationProcess::Launcher:
    return "Launcher";
  case Encoding::InstallationProcess::Gate:
    return "Gate";
  case Encoding::InstallationProcess::Broker:
    return "Broker";
  case Encoding::InstallationProcess::ObjectStore:
    return "ObjectStore";
  case Encoding::InstallationProcess::RuntimeService:
    return "RuntimeService";
  case Encoding::InstallationProcess::Screen:
    return "Screen";
  case Encoding::InstallationProcess::Placement:
    break;
  }
  return "Placement";
}

class StandInService final : public Platform::Program
{
public:
  explicit StandInService(Platform::Port& _port) noexcept
    : m_port(_port)
  {
  }

  [[nodiscard]] Platform::NextTurn Start() noexcept override
  {
    const auto channels = m_port.StartupChannels();
    std::string line;
    if (m_port.StartupBytes().empty())
    {
      m_name = "Instance";
      AddNeighbors(channels, std::vector<std::string>(channels.size(), "RuntimeService"));
      line = "Instance: started with " + std::to_string(channels.size()) + " channel";
    }
    else
    {
      const auto start = Encoding::ReadServiceStart(m_port.StartupBytes());
      if (!start || start->channels.size() != channels.size())
      {
        return {.exitStatus = MISUSED_STATUS};
      }
      m_name = NameOf(start->service);
      std::vector<std::string> names;
      line = m_name + ": started with";
      for (const Encoding::InstallationProcess other : start->channels)
      {
        names.emplace_back(NameOf(other));
        line += " " + names.back();
      }
      line += start->ownAddress ? ", address " + std::to_string(start->ownAddress->portNumber) : "";
      line += start->peerAddress ? ", peer " + std::to_string(start->peerAddress->portNumber) : "";
      AddNeighbors(channels, names);
    }
    // Any address of the machine and a number the platform chooses, so that no two installations are in each other's way.
    Say({line, ", network ", Granted(m_port.OpenUdp({})), ", storage ", Granted(m_port.OpenStore("probe"))});

    for (const auto& [name, neighbor] : m_neighbors)
    {
      if (name != "Launcher" && m_name != "Instance")
      {
        Greet(name);
      }
    }
    if (m_name == "RuntimeService")
    {
      Ask("Launcher", *Encoding::WriteLauncherCall(Encoding::LaunchInstance{PROBE_INSTANCE}));
    }
    return EndTurn();
  }

  [[nodiscard]] Platform::NextTurn OnEvent(const Platform::Event& _event) noexcept override
  {
    if (m_isStopping)
    {
      return {.exitStatus = 0};
    }
    if (const auto* handed = std::get_if<Platform::ChannelHandedIn>(&_event))
    {
      std::string name = "instance " + std::to_string(handed->label);
      for (const auto process : {Encoding::InstallationProcess::Gate, Encoding::InstallationProcess::Placement})
      {
        if (handed->label == Encoding::LabelOf(process))
        {
          name = NameOf(process);
        }
      }
      AddNeighbor(name, handed->channel);
      Greet(name);
    }
    for (const auto& [name, neighbor] : m_neighbors)
    {
      neighbor.link->Handle(_event);
    }
    return EndTurn();
  }

private:
  static constexpr Ipc::Window WINDOW{.callCountMax = 16, .callBytesMax = 4096, .answerBytesMax = 4096};
  static constexpr std::uint32_t ANSWER_BYTES_MAX = 64;
  static constexpr std::uint64_t ENDING_NANOSECONDS = 1'000'000;

  struct Neighbor
  {
    std::unique_ptr<Ipc::ChannelLink> link;
    std::vector<std::vector<std::uint8_t>> toAsk; // until there is room, which there is not before it has opened
  };

  template <class Result> [[nodiscard]] static std::string_view Granted(const Result& _result) noexcept
  {
    if (_result)
    {
      return "granted";
    }
    return _result.error() == Platform::PortFault::Denied ? "denied" : "failed";
  }

  void AddNeighbor(const std::string& _name, Platform::ChannelId _channel) noexcept
  {
    m_neighbors.insert_or_assign(_name, Neighbor{.link = std::make_unique<Ipc::ChannelLink>(m_port, _channel, WINDOW), .toAsk = {}});
  }

  void AddNeighbors(std::span<const Platform::ChannelId> _channels, const std::vector<std::string>& _names) noexcept
  {
    for (std::size_t index = 0; index < _channels.size(); ++index)
    {
      AddNeighbor(_names[index], _channels[index]);
    }
  }

  void Ask(const std::string& _name, std::vector<std::uint8_t> _record) noexcept
  {
    m_neighbors.at(_name).toAsk.push_back(std::move(_record));
  }

  void Greet(const std::string& _name) noexcept
  {
    Ask(_name, {m_name.begin(), m_name.end()});
  }

  void OnCall(const std::string& _name, Ipc::Connection& _calls, const Ipc::CallArrived& _arrived) noexcept
  {
    if (_name != "Launcher")
    {
      Say({m_name, ": called by ", std::string(_arrived.record.begin(), _arrived.record.end())});
      m_isAnswerLost = !_calls.Answer(_arrived.call, {m_name.begin(), m_name.end()}) || m_isAnswerLost;
      return;
    }
    const auto call = Encoding::ReadServiceCall(_arrived.record);
    if (!call)
    {
      m_isAnswerLost = true;
      return;
    }
    if (const auto* ended = std::get_if<Encoding::InstanceProcessEnded>(&*call))
    {
      Say({m_name, ": instance ", std::to_string(ended->instance), " ended with ", std::to_string(ended->exitStatus)});
    }
    else
    {
      Say({m_name, ": stopping"});
      m_isStopping = true;
    }
    m_isAnswerLost = !_calls.Answer(_arrived.call, {}) || m_isAnswerLost;
  }

  [[nodiscard]] Platform::NextTurn EndTurn() noexcept
  {
    Platform::NextTurn next;
    for (auto& [name, neighbor] : m_neighbors)
    {
      Ipc::Connection& calls = neighbor.link->Calls();
      while (!neighbor.toAsk.empty() && calls.Call(neighbor.toAsk.front(), ANSWER_BYTES_MAX, Ipc::NO_DEADLINE))
      {
        neighbor.toAsk.erase(neighbor.toAsk.begin());
      }
      while (const auto event = calls.NextEvent())
      {
        if (const auto* arrived = std::get_if<Ipc::CallArrived>(&*event))
        {
          OnCall(name, calls, *arrived);
        }
        else if (std::holds_alternative<Ipc::RoomAgain>(*event))
        {
          next.deadlineNanoseconds = 0; // one more turn, to ask what waits
        }
        else if (const auto* answered = std::get_if<Ipc::AnswerArrived>(&*event); answered != nullptr && name != "Launcher")
        {
          Say({m_name, ": answered by ", std::string(answered->record.begin(), answered->record.end())});
        }
        else if (std::holds_alternative<Ipc::ConnectionClosed>(*event) && m_name == "Instance")
        {
          return {.exitStatus = 0};
        }
      }
      neighbor.link->SendWaiting();
      next.deadlineNanoseconds = std::min(next.deadlineNanoseconds, calls.NextDeadlineNanoseconds());
    }
    if (m_isAnswerLost)
    {
      return {.exitStatus = MISUSED_STATUS};
    }
    if (m_isStopping)
    {
      // As a real one: its channels close as its port does, and the process ends a little later.
      m_neighbors.clear();
      next.deadlineNanoseconds = m_port.MonotonicNanoseconds() + ENDING_NANOSECONDS;
    }
    return next;
  }

  /// Says nothing more once a line was lost, because lines with a gap would tell a test what did not happen.
  void Say(std::initializer_list<std::string_view> _parts) noexcept
  {
    std::string line;
    for (const std::string_view part : _parts)
    {
      line += part;
    }
    m_isMute = m_isMute || !m_port.WriteLine(line);
  }

  Platform::Port& m_port;
  std::string m_name;
  std::map<std::string, Neighbor> m_neighbors;
  bool m_isStopping = false;
  bool m_isMute = false;
  bool m_isAnswerLost = false; // or a call from the launcher was none: this has no business going on
};

} // namespace Neuron::LauncherProbe
